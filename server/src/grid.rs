use std::collections::HashMap;

use vimp_proto::Pose;

#[derive(Default)]
pub struct Grid {
    size: f64,
    cells: HashMap<(i32, i32, i32), Vec<u16>>,
}

impl Grid {
    pub fn fill(&mut self, size: f32, entities: impl Iterator<Item = (u16, i32, Pose)>) {
        self.size = f64::from(size);
        self.cells.retain(|_, v| {
            let used = !v.is_empty();
            v.clear();
            used
        });
        for (net, bucket, pose) in entities {
            let (x, y) = self.cell(&pose);
            self.cells.entry((bucket, x, y)).or_default().push(net);
        }
    }

    pub fn near(&self, bucket: i32, pose: &Pose, out: &mut Vec<u16>, most: usize) -> bool {
        out.clear();
        let (x, y) = self.cell(pose);
        for cx in x.saturating_sub(1)..=x.saturating_add(1) {
            for cy in y.saturating_sub(1)..=y.saturating_add(1) {
                if let Some(v) = self.cells.get(&(bucket, cx, cy)) {
                    out.extend_from_slice(v);
                }
            }
        }
        if out.len() > most {
            return false;
        }
        out.sort_unstable();
        true
    }

    pub fn cells(&self) -> usize {
        self.cells.len()
    }

    fn cell(&self, pose: &Pose) -> (i32, i32) {
        ((f64::from(pose.pos[0]) / self.size).floor() as i32, (f64::from(pose.pos[1]) / self.size).floor() as i32)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::HashSet;
    use vimp_proto::sim::Rng;

    fn at(x: f32, y: f32, z: f32) -> Pose {
        Pose { pos: [x, y, z], ..Pose::default() }
    }

    fn kept(list: impl Iterator<Item = u16>, all: &[(u16, i32, Pose)], bucket: i32, me: &Pose, seen: &HashSet<u16>, rin: f32, rout: f32) -> Vec<u16> {
        let by_net: HashMap<u16, (i32, Pose)> = all.iter().map(|&(n, b, p)| (n, (b, p))).collect();
        let (rin, rout) = (rin * rin, rout * rout);
        list.filter(|net| {
            let (b, p) = by_net[net];
            b == bucket && me.dist2(&p) <= if seen.contains(net) { rout } else { rin }
        })
        .collect()
    }

    fn world(rng: &mut Rng, n: usize, spread: f64, rin: f32) -> Vec<(u16, i32, Pose)> {
        let mut all = Vec::new();
        for i in 0..n {
            let r = rng.next_u64() % 10;
            let (x, y) = if r < 2 {
                let k = (rng.next_u64() % 21) as f64 - 10.0;
                let edge = (k * f64::from(rin + 51.0)) as f32;
                (edge + [-0.001, 0.0, 0.001][(rng.next_u64() % 3) as usize], ((rng.f() - 0.5) * spread) as f32)
            } else {
                (((rng.f() - 0.5) * spread) as f32, ((rng.f() - 0.5) * spread) as f32)
            };
            let z = ((rng.f() - 0.5) * 400.0) as f32;
            all.push((i as u16 * 3 + 1, (rng.next_u64() % 3) as i32, at(x, y, z)));
        }
        all
    }

    #[test]
    fn the_grid_keeps_exactly_what_the_full_scan_keeps_in_the_same_order() {
        let mut rng = Rng::new(146);
        let mut g = Grid::default();
        let mut near = Vec::new();
        for round in 0..300 {
            let rin = [50.0f32, 300.0, 1000.0][round % 3];
            let rout = rin + 50.0;
            let spread = [500.0, 5_000.0, 40_000.0][(round / 3) % 3];
            let all = world(&mut rng, 400, spread, rin);
            g.fill(rin.max(rout) + 1.0, all.iter().copied());
            for k in 0..20 {
                let (_, bucket, me) = all[(rng.next_u64() as usize) % all.len()];
                let me = if k % 4 == 0 { at(me.pos[0] + 30.0, me.pos[1] - 30.0, 0.0) } else { me };
                let seen: HashSet<u16> = all.iter().filter(|_| rng.chance(0.3)).map(|e| e.0).collect();
                assert!(g.near(bucket, &me, &mut near, usize::MAX));
                let by_grid = kept(near.iter().copied(), &all, bucket, &me, &seen, rin, rout);
                let by_scan = kept(all.iter().map(|e| e.0), &all, bucket, &me, &seen, rin, rout);
                assert_eq!(by_grid, by_scan, "round {round}");
                assert!(near.windows(2).all(|w| w[0] < w[1]));
            }
        }
    }

    #[test]
    fn far_huge_and_broken_places_change_nothing() {
        let mut g = Grid::default();
        let all = vec![
            (1, 0, at(f32::MAX, f32::MAX, 0.0)),
            (2, 0, at(f32::MAX, f32::MAX, 0.0)),
            (3, 0, at(-f32::MAX, 0.0, 0.0)),
            (4, 0, at(f32::NAN, 0.0, 0.0)),
            (5, 0, at(f32::INFINITY, f32::NEG_INFINITY, 0.0)),
            (6, 0, at(0.0, 0.0, f32::NAN)),
            (7, 0, at(1.0e12, 1.0e12, 0.0)),
            (8, 0, at(1.0e12 + 300_000.0, 1.0e12, 0.0)),
            (9, 0, at(0.0, 0.0, 0.0)),
            (10, 0, at(-351.0, 351.0, 0.0)),
        ];
        g.fill(351.0, all.iter().copied());
        let mut near = Vec::new();
        for (_, bucket, me) in &all {
            assert!(g.near(*bucket, me, &mut near, usize::MAX));
            let mut d = near.clone();
            d.dedup();
            assert_eq!(d, near);
            let seen: HashSet<u16> = all.iter().map(|e| e.0).collect();
            assert_eq!(
                kept(near.iter().copied(), &all, *bucket, me, &seen, 300.0, 350.0),
                kept(all.iter().map(|e| e.0), &all, *bucket, me, &seen, 300.0, 350.0)
            );
        }
    }

    #[test]
    fn too_many_near_is_said_and_the_rest_comes_sorted() {
        let mut g = Grid::default();
        g.fill(351.0, (0..10u16).rev().map(|i| (i, 0, at(f32::from(i) * 50.0, 0.0, 0.0))));
        let mut near = Vec::new();
        assert!(!g.near(0, &at(0.0, 0.0, 0.0), &mut near, 9));
        assert!(g.near(0, &at(0.0, 0.0, 0.0), &mut near, 10));
        assert_eq!(near, (0..10).collect::<Vec<u16>>());
    }

    #[test]
    fn cells_left_empty_go_away() {
        let mut g = Grid::default();
        g.fill(351.0, (0..50u16).map(|i| (i, 0, at(f32::from(i) * 1000.0, 0.0, 0.0))));
        assert_eq!(g.cells(), 50);
        g.fill(351.0, std::iter::once((1, 0, at(0.0, 0.0, 0.0))));
        assert_eq!(g.cells(), 50);
        g.fill(351.0, std::iter::once((1, 0, at(0.0, 0.0, 0.0))));
        assert_eq!(g.cells(), 1);
    }

    struct Run {
        core: crate::Core,
        cl: Vec<vimp_proto::client::Client>,
        now: u64,
    }

    fn addr(i: usize) -> std::net::SocketAddr {
        std::net::SocketAddr::from(([127, 0, 0, 1], 20_000 + i as u16))
    }

    fn place(i: usize, t: u64) -> Pose {
        let a = t as f64 / 1000.0 * (0.2 + i as f64 * 0.03) + i as f64;
        let (cx, cy) = (i as f64 * 230.0 - 1000.0, (i % 3) as f64 * 300.0);
        at((cx + 260.0 * a.cos()) as f32, (cy + 260.0 * a.sin()) as f32, 0.0)
    }

    impl Run {
        fn new(grid: bool, n: usize) -> Run {
            let cfg = crate::Config { interest_grid: grid, ..crate::Config::default() };
            Run { core: crate::Core::new(cfg), cl: (0..n).map(|i| vimp_proto::client::Client::new(&format!("P{i}"))).collect(), now: 0 }
        }

        fn frame(&mut self) {
            let now = self.now;
            let n = self.cl.len();
            for i in 0..n {
                let l = now + 1_000_000 * (i as u64 + 1);
                if let Some(id) = self.cl[i].id {
                    if now.is_multiple_of(50) && i != n - 1 {
                        self.cl[i].send_move(id, place(i, now), l);
                        for k in 0..2u16 {
                            if let Some(&car) = self.cl[i].mine.get(&k) {
                                let mut p = place(i, now);
                                p.pos[0] += if k == 0 { 40.0 } else { -330.0 };
                                self.cl[i].send_move(car, p, l);
                            }
                        }
                    }
                    if now == 3000 {
                        self.cl[i].claim(0, vimp_proto::ENTITY_VEHICLE);
                        self.cl[i].claim(1, vimp_proto::ENTITY_VEHICLE);
                    }
                }
                for b in self.cl[i].tick(l) {
                    self.core.on_datagram(addr(i), &b, now);
                }
            }
            self.core.poll(now);
            if now.is_multiple_of(50) {
                self.core.step(now);
            }
            for (a, b) in self.core.take_out() {
                let i = (a.port() - 20_000) as usize;
                self.cl[i].on_datagram(&b, now + 1_000_000 * (i as u64 + 1));
            }
            self.now += 10;
        }

        fn sees(&self) -> std::collections::BTreeMap<u16, Vec<u16>> {
            self.core
                .players
                .iter()
                .map(|(&id, p)| {
                    let mut v: Vec<u16> = p.sees.iter().copied().collect();
                    v.sort_unstable();
                    (id, v)
                })
                .collect()
        }
    }

    #[test]
    fn a_server_with_the_grid_lets_each_player_see_exactly_what_it_saw_without() {
        let (mut off, mut on) = (Run::new(false, 10), Run::new(true, 10));
        let (mut changes, mut last) = (0usize, off.sees());
        while off.now < 40_000 {
            if off.now == 20_000 {
                for id in off.core.players.keys().copied().take(4).collect::<Vec<_>>() {
                    off.core.set_player_routing_bucket(id, 1);
                    on.core.set_player_routing_bucket(id, 1);
                }
            }
            off.frame();
            on.frame();
            let s = off.sees();
            assert_eq!(s, on.sees(), "at {} ms", off.now);
            changes += s.iter().map(|(id, v)| last.get(id).map_or(v.len(), |w| v.iter().filter(|n| !w.contains(n)).count() + w.iter().filter(|n| !v.contains(n)).count())).sum::<usize>();
            last = s;
        }
        assert_eq!(off.core.players.len(), 10);
        assert!(off.core.entities.len() >= 28, "{} entities", off.core.entities.len());
        assert!(changes > 200, "only {changes} comings and goings");
        assert!(on.core.grid.cells() > 4);
    }
}
