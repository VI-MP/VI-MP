//! A session has at most one timer. A write wakes it once, including writes
//! made by resources outside the datagram handler and ACKs changing the RTO.
use super::{Core, Player};
use std::{collections::BTreeSet, ops::Deref, sync::mpsc, time::Instant};
use vimp_proto::{blob, Item, RelSend};

type Session = (u16, u64);

pub(super) struct Schedule {
    wake: mpsc::Sender<Session>,
    pub(super) inbox: mpsc::Receiver<Session>,
    timers: BTreeSet<(u64, Session)>,
    ready: Vec<Session>,
}
impl Default for Schedule {
    fn default() -> Self {
        let (wake, inbox) = mpsc::channel();
        Self {
            wake,
            inbox,
            timers: BTreeSet::new(),
            ready: Vec::new(),
        }
    }
}

pub(super) struct Lane {
    inner: RelSend,
    session: Session,
    wake: mpsc::Sender<Session>,
    dirty: bool,
    deadline: Option<u64>,
}
impl Deref for Lane {
    type Target = RelSend;
    fn deref(&self) -> &RelSend {
        &self.inner
    }
}

impl Lane {
    pub(super) fn new(inner: RelSend, id: u16, generation: u64, schedule: &Schedule) -> Self {
        Self {
            inner,
            session: (id, generation),
            wake: schedule.wake.clone(),
            dirty: false,
            deadline: None,
        }
    }
    fn mark(&mut self) {
        if !self.dirty {
            self.dirty = true;
            self.wake
                .send(self.session)
                .expect("Core owns the receiver");
        }
    }
    pub(super) fn push(&mut self, item: Item) -> u32 {
        self.mark();
        self.inner.push(item)
    }
    pub(super) fn push_ahead(&mut self, item: Item) {
        self.mark();
        self.inner.push_ahead(item)
    }
    pub(super) fn void_blobs(&mut self, kind: u8) {
        self.mark();
        self.inner.void_blobs(kind)
    }
    pub(super) fn push_bulk(&mut self, items: Vec<Item>) {
        self.mark();
        self.inner.push_bulk(items)
    }
    pub(super) fn on_ack_at(&mut self, upto: u32, mask: u32, now: u64) {
        self.inner.on_ack_at(upto, mask, now);
        if self.deadline.is_some() || self.inner.pending() != 0 {
            self.mark();
        }
    }
    pub(super) fn schedule(&mut self, s: &mut Schedule, at: Option<u64>) {
        if at == self.deadline {
            return;
        }
        if let Some(old) = self.deadline {
            s.timers.remove(&(old, self.session));
        }
        self.deadline = at;
        if let Some(next) = at {
            s.timers.insert((next, self.session));
        }
    }
}
#[cfg(test)]
impl std::ops::DerefMut for Lane {
    fn deref_mut(&mut self) -> &mut RelSend {
        &mut self.inner
    }
}

impl Player {
    pub(super) fn reliable_packets(
        &mut self,
        now: u64,
        cap: usize,
        s: &mut Schedule,
        out: &mut Vec<Vec<u8>>,
    ) {
        let tx = &mut self.tx;
        tx.dirty = false;
        if tx.has_work(now) {
            let messages = if self.net_caps & blob::NET_BATCH != 0 {
                let (upto, mask) = self.rx.ack_pair();
                let batch = tx.inner.due_batches(now, 64, cap, upto, mask);
                if !batch.is_empty() {
                    self.rx.clear_ack_due();
                }
                batch
            } else {
                tx.inner.due(now, 64)
            };
            out.extend(messages.into_iter().map(|m| m.encode()));
        }
        tx.inner.arm_tail_probe();
        tx.schedule(s, tx.next_wake(now));
        if let Some(ack) = self.rx.take_ack() {
            out.push(ack.encode());
        }
    }
}

impl Core {
    pub(super) fn flush_reliable(&mut self, now: u64, from: Option<u16>) {
        self.hurt_queued = false;
        let start = self.sample_network.then(Instant::now);
        let s = &mut self.reliable;
        // Collect only the lanes with work. Keep the original player order even
        // if different retry deadlines expired in the same socket pass.
        let mut ready = std::mem::take(&mut s.ready);
        while let Ok(key) = s.inbox.try_recv() {
            ready.push(key);
        }
        if let Some(p) = from.and_then(|id| self.players.get(&id)) {
            if p.rx.is_ack_due() {
                ready.push(p.tx.session);
            }
        }
        while let Some(&(at, key)) = s.timers.first() {
            if at > now {
                break;
            }
            s.timers.pop_first();
            ready.push(key);
        }
        ready.sort_unstable();
        ready.dedup();
        let cap = self
            .cfg
            .max_dgram_bytes
            .clamp(512, vimp_proto::SNAPSHOT_MAX_BYTES);
        let mut out = Vec::new();
        for key in ready.drain(..) {
            let Some(p) = self.players.get_mut(&key.0) else {
                continue;
            };
            if p.tx.session != key {
                continue;
            }
            if p.tx.deadline.is_some_and(|at| at <= now) {
                p.tx.deadline = None;
            }
            self.network.reliable_visits += 1;
            p.reliable_packets(now, cap, &mut self.reliable, &mut out);
            let (addr, tok) = (p.addr, p.session_token);
            for d in out.drain(..) {
                self.send_player_raw(addr, tok, d);
            }
        }
        self.reliable.ready = ready;
        if let Some(start) = start {
            self.network.reliable_us.elapsed(start);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use vimp_proto::{Msg, Pose, VERSION};
    fn joined(n: u16) -> Core {
        let mut c = Core::new(crate::Config {
            max: n as usize,
            relay_instant: true,
            ..Default::default()
        });
        for i in 1..=n {
            c.on_datagram(
                ([127, 0, 0, 1], i).into(),
                &Msg::Hello {
                    version: VERSION,
                    name: format!("p{i}"),
                }
                .encode(),
                0,
            );
        }
        assert_eq!(c.player_count(), n as usize);
        c.take_out();
        c
    }
    #[test]
    fn idle_move_does_not_visit_other_lanes() {
        let mut c = joined(256);
        c.network.reliable_visits = 0;
        c.on_datagram(
            ([127, 0, 0, 1], 1).into(),
            &Msg::Move {
                net: 1,
                seq: 1,
                t: 10,
                pose: Pose::default(),
            }
            .encode(),
            10,
        );
        assert!(c.entities[&1].pose.is_some());
        assert_eq!(c.network.reliable_visits, 0);
    }
    #[test]
    fn no_input_retry_ack_and_reused_id() {
        let mut c = joined(1);
        let p = c.players.get_mut(&1).unwrap();
        p.tx.push(Item::Gone { net: 7 });
        let wait = p.tx.resend_after();
        c.poll(1);
        assert_eq!(c.take_out().len(), 1);
        c.poll(wait);
        assert!(c.take_out().is_empty());
        c.poll(wait + 1);
        assert_eq!(c.take_out().len(), 1);
        c.on_datagram(
            ([127, 0, 0, 1], 1).into(),
            &Msg::Ack { upto: 1, mask: 0 }.encode(),
            wait + 2,
        );
        assert!(c.reliable.timers.is_empty());
        c.players
            .get_mut(&1)
            .unwrap()
            .tx
            .push(Item::Gone { net: 8 });
        c.drop_player(1, "test");
        c.next_id = 0;
        c.on_datagram(
            ([127, 0, 0, 1], 2).into(),
            &Msg::Hello {
                version: VERSION,
                name: "replacement".into(),
            }
            .encode(),
            wait + 3 + super::super::ID_RESTS_MS,
        );
        assert_eq!(c.player_ids(), vec![1]);
        c.take_out();
        c.poll(1000 + super::super::ID_RESTS_MS);
        assert!(c.take_out().is_empty());
    }
}
