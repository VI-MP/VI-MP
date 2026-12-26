//! Per-loop counters and bounded histograms. No player identifiers leave the Core.
use super::Core;
use std::cell::RefCell;
use std::fmt::Write;
use std::time::{Duration, Instant};
use vimp_proto::Moved;

#[derive(Clone, Copy, Debug, Default)]
pub struct Histogram {
    bins: [u64; 32],
}
impl Histogram {
    pub fn record(&mut self, us: u64) {
        let bin = (64 - us.leading_zeros() as usize).min(31);
        self.bins[bin] += 1;
    }
    pub fn elapsed(&mut self, start: Instant) {
        self.record(start.elapsed().as_micros() as u64);
    }
    pub fn duration(&mut self, d: Duration) {
        self.record(d.as_micros() as u64);
    }
    fn percentile(&self, n: u64, pct: u64) -> u64 {
        let mut rank = (n * pct).div_ceil(100);
        for (i, count) in self.bins.iter().enumerate() {
            if rank <= *count {
                return (1u64 << i) - 1;
            }
            rank -= count;
        }
        0
    }
    fn append(&self, out: &mut String, name: &str) {
        let n = self.bins.iter().sum();
        write!(
            out,
            r#","{name}":{{"n":{n},"p50":{},"p95":{},"p99":{}}}"#,
            self.percentile(n, 50),
            self.percentile(n, 95),
            self.percentile(n, 99)
        )
        .unwrap();
    }
}

// SQLite and the script host execute on the loop thread.
thread_local! { static DB:RefCell<Histogram>=RefCell::default(); }
pub(crate) struct DbTimer(Instant);
impl DbTimer {
    pub fn start() -> Self {
        Self(Instant::now())
    }
}
impl Drop for DbTimer {
    fn drop(&mut self) {
        DB.with_borrow_mut(|h| h.elapsed(self.0));
    }
}

#[derive(Debug, Clone, Copy, Default)]
pub struct Network {
    pub rx: u64,
    pub tx: u64,
    pub rx_errors: u64,
    pub tx_errors: u64,
    pub blocked: u64,
    pub dropped: Option<u32>,
    pub truncated: u64,
    pub missed_ticks: u64,
    pub reliable_visits: u64,
    pub reliable_depth: usize,
    pub relay_peak: usize,
    pub out_peak: usize,
    pub fresh: u64,
    pub repeated: u64,
    pub wait_us: Histogram,
    pub rx_us: Histogram,
    pub decode_us: Histogram,
    pub relay_us: Histogram,
    pub reliable_us: Histogram,
    pub scope_us: Histogram,
    pub script_us: Histogram,
    pub db_us: Histogram,
    pub tx_us: Histogram,
    pub out_age_us: Histogram,
    pub pass_us: Histogram,
    pub tick_us: Histogram,
    pub relay_age_us: Histogram,
    pub latest_age_us: Histogram,
    pub unacked_age_us: Histogram,
}
impl Network {
    pub(crate) fn json(&self) -> String {
        let mut s = format!(
            r#"{{"socket_drops":{}"#,
            self.dropped.map_or("null".into(), |d| d.to_string())
        );
        macro_rules! counters {($($field:ident),*)=>{$(write!(s,",\"{}\":{}",stringify!($field),self.$field).unwrap();)*}}
        counters!(
            rx,
            tx,
            rx_errors,
            tx_errors,
            blocked,
            truncated,
            missed_ticks,
            reliable_visits,
            reliable_depth,
            relay_peak,
            out_peak,
            fresh,
            repeated
        );
        macro_rules! hist {($($field:ident),*)=>{$(self.$field.append(&mut s,stringify!($field));)*}}
        hist!(
            wait_us,
            rx_us,
            decode_us,
            relay_us,
            reliable_us,
            scope_us,
            script_us,
            db_us,
            tx_us,
            out_age_us,
            pass_us,
            tick_us,
            relay_age_us,
            latest_age_us,
            unacked_age_us
        );
        s.push('}');
        s
    }
}
impl Core {
    pub fn network_sample(&mut self, now: u64) -> Network {
        let mut sample = std::mem::take(&mut self.network);
        sample.db_us = DB.with_borrow_mut(std::mem::take);
        for p in self.players.values() {
            sample.reliable_depth += p.tx.pending();
            if let Some(t) = p.tx.oldest_in_flight() {
                sample.unacked_age_us.record(now.saturating_sub(t) * 1000);
            }
        }
        for e in self.entities.values() {
            if let Some(t) = e.last_pose_at {
                sample.latest_age_us.record(now.saturating_sub(t) * 1000);
            }
        }
        sample
    }
}

pub(super) fn observe(
    stats: &mut Network,
    last: &mut std::collections::HashMap<u16, u32>,
    entries: &[Moved],
) {
    for m in entries {
        if last
            .get(&m.net)
            .is_none_or(|&t| m.t.wrapping_sub(t) as i32 > 0)
        {
            last.insert(m.net, m.t);
            stats.fresh += 1;
        } else {
            stats.repeated += 1;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn percentiles_include_zero_and_the_slow_tail() {
        let mut h = Histogram::default();
        for i in 0..100 {
            h.record(if i < 94 {
                0
            } else if i < 98 {
                16
            } else {
                1200
            });
        }
        assert_eq!(
            (
                h.percentile(100, 50),
                h.percentile(100, 95),
                h.percentile(100, 99)
            ),
            (0, 31, 2047)
        );
    }
}
