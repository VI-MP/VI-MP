//! Preserve interleaved arrival order while evicting only an entity's oldest
//! sample. Entity ID zero marks a tombstone (network IDs start at one).
use super::FRESH_KEPT;
use std::collections::HashMap;
use vimp_proto::Moved;
const KEEP: usize = FRESH_KEPT + 1;

#[derive(Default)]
pub(super) struct Batch {
    pub last: Option<u64>,
    pub due: Option<u64>,
    pub since: u64,
    entries: Vec<Moved>,
    slots: HashMap<u16, [usize; KEEP]>,
    removed: usize,
}
impl Batch {
    pub fn push(&mut self, m: Moved) -> usize {
        debug_assert_ne!(m.net, 0);
        let row = self.slots.entry(m.net).or_insert([usize::MAX; KEEP]);
        if row[0] != usize::MAX {
            self.entries[row[0]].net = 0;
            self.removed += 1;
        }
        row.rotate_left(1);
        row[KEEP - 1] = self.entries.len();
        self.entries.push(m);
        // Bound memory even if one source floods a long batch.
        if self.removed > 16 && self.removed * 2 > self.entries.len() {
            self.entries.retain(|m| m.net != 0);
            self.slots.clear();
            for (i, m) in self.entries.iter().enumerate() {
                let row = self.slots.entry(m.net).or_insert([usize::MAX; KEEP]);
                row.rotate_left(1);
                row[KEEP - 1] = i;
            }
            self.removed = 0;
        }
        self.entries.len() - self.removed
    }
    pub fn forget(&mut self, net: u16) {
        if let Some(row) = self.slots.remove(&net) {
            for i in row.into_iter().filter(|&i| i != usize::MAX) {
                self.entries[i].net = 0;
                self.removed += 1;
            }
        }
    }
    pub fn take(&mut self, now: u64, visible: impl Fn(u16) -> bool) -> Vec<Moved> {
        self.last = Some(now);
        self.due = None;
        self.slots.clear();
        self.removed = 0;
        self.entries.retain(|m| m.net != 0 && visible(m.net));
        std::mem::take(&mut self.entries)
    }
    pub fn recycle(&mut self, mut entries: Vec<Moved>) {
        entries.clear();
        self.entries = entries;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn interleaving_matches_reference_through_compaction_and_reuse() {
        let mut q = Batch::default();
        let mut expected: Vec<Moved> = Vec::new();
        for t in 0..1000 {
            let net = 1 + (t % 7) as u16;
            let m = Moved {
                net,
                t,
                pose: Default::default(),
            };
            if expected.iter().filter(|m| m.net == net).count() == KEEP {
                expected.remove(expected.iter().position(|m| m.net == net).unwrap());
            }
            expected.push(m);
            assert_eq!(q.push(m), expected.len());
            if t == 990 {
                q.forget(4);
                expected.retain(|m| m.net != 4);
            }
        }
        expected.retain(|m| m.net != 3);
        let batch = q.take(1000, |net| net != 3);
        assert_eq!(batch, expected);
        q.recycle(batch);
        assert_eq!(q.push(expected[0]), 1);
        assert_eq!(q.take(1100, |_| true), [expected[0]]);
    }
}

#[cfg(test)]
#[test]
fn cached_entries_match_wire_bytes_across_ack_boundaries() {
    use vimp_proto::{Msg, QuantCache};
    let mut cache = QuantCache::default();
    let mut moves: Vec<_> = (1..=48)
        .map(|net| Moved {
            net,
            t: 5,
            pose: Default::default(),
        })
        .collect();
    for ack in [None, Some((7, 9)), Some((0, 0))] {
        moves[0].pose.pos[1] += 1.0;
        moves[2].pose.spin = Some([0.1; 3]);
        assert_eq!(
            Msg::encode_snapshot_quant(17, &moves, ack, 512),
            Msg::encode_snapshot_quant_cached(17, &moves, ack, 512, Some(&mut cache))
        );
    }
}
