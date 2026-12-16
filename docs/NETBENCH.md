# vimp-netbench: measuring the network

`tools/netbench` runs the real server (`vimp_server::Core`, no socket) and N protocol clients
(`vimp_proto::client::Client`) over a simulated network, and measures what players would see. Every option for the
network (transport, reliability, pose format, rates, playback) is decided with it: a change goes in behind a flag,
the bench runs it against today's behaviour on the same seeds, and the numbers decide.

```text
cargo run --release -p vimp-netbench -- --profile all --players 16 --secs 60
  --profile lan|good|normal|bad|awful|all   the network (below)
  --players N                               2..250
  --secs S                                  measured seconds (after everyone is in and 5 s to settle)
  --seed K                                  the same seed gives the same run
  --delay adaptive|<ms>                     playback delay: client/jitter.h's adaptive one, or fixed
  --tick HZ                                 the server's tick (vimp_tick_hz)
  --pose-hz HZ                              poses a second each client sends (setr vimp_pose_hz, 10..128)
  --fps LO-HI                               the games' frame rates (default 45-90)
  --relay instant|tick                      vimp_relay
  --csv                                     CSV instead of a Markdown table
  --spread M                                players start anywhere within M metres of the centre (a whole map)
  --cars N                                  each player drives N cars of its own (0..16) around it
  --full-scan                               every entity for every player, without the interest grid
```

## What it simulates

- **Players.** A quarter replay `testdata/rec-larp1.csv` (a real recording, mostly on foot), forward then back so it
  never jumps; a quarter run a 25 m circle at 6 m/s; a quarter drive a figure of eight in town (up to ~33 m/s); a
  quarter a wide one at highway speed (up to ~55 m/s). Each starts at its own point of its path, 5-65 m from the
  others' centre, so some leave and enter each other's 300 m range. With `--spread M` they start anywhere within
  M metres of it instead (evenly over the disc), as players spread over a map do.
- **Cars.** With `--cars N`, each player claims N cars (`ENTITY_VEHICLE`) and sends their poses with its own, each
  circling it 30, 55, 80... m away: the shared things a server has to place for everyone.
- **Games.** Each client runs frames at its own 45-90 fps with a little jitter, sends its pose every 50 ms on
  average (`--pose-hz`), at most one a frame (as `vimp.asi` does), sets its name, look, three 200-byte outfit parts, weapon and health
  nodes on joining, changes its weapon now and then, and a quarter of them send an event (a 12-byte JUMP) on 15 % of
  their poses.
- **Drawing.** Every client draws every remote it knows on each of its frames, through `vimp_proto::Timeline` played
  behind the shared clock with client/jitter.h's adaptive delay (lateness p90 of the last 60 poses + the sender's
  interval + 10 ms, 120..400 ms, moved at 0.15 ms/ms up and 0.03 down), or a fixed delay. A copy's first 500 ms are
  not measured (it is being made).
- **The network.** One link each way per client:

| Profile | One way | Jitter | Loss | Bursts (all lost) | Other |
| --- | --- | --- | --- | --- | --- |
| lan | 1 ms | 0 | 0 % | | |
| good | 30 ms | 0-5 ms | 0.5 % | | |
| normal | 60 ms | 0-20 ms | 2 % | | |
| bad | 120 ms | 0-50 ms | 5 % | 300 ms, every 20 s on average | |
| awful | 200 ms | 0-80 ms | 15 % | 500 ms, every 10 s on average | 1 % duplicates, 1 Mbit/s up, 4 Mbit/s down (a queue; over 500 ms waiting is dropped) |

Jitter reorders datagrams. Bandwidth counts 28 bytes of IP and UDP headers per datagram.

## What it measures

| Column | Meaning |
| --- | --- |
| err_p50_m, err_p95_m, err_max_m | Distance between where a copy is drawn and where that player really was at the moment drawn (the path's fidelity) |
| foot_p95_m, car_p95_m | err p95 for players on foot and in cars |
| lag_p50_m | Distance between the drawn copy and where the player is now (what the delay costs) |
| delay_ms | Mean playback delay |
| past_newest_% | Frames drawn past the newest pose held (carried forward by velocity, then pulled back) |
| jumps_min | Visible jumps per copy per minute: a frame where the copy moved 0.5 m more or less than the player did |
| event_p50_ms, event_p99_ms | Reliable event, sent to delivered |
| join_ms | A late joiner, until it holds the name, look and three outfit parts of everyone within 250 m |
| up_kbps, down_kbps, down_kbps_max | Per client, with headers; max = the busiest client |
| up_dgram_s, down_dgram_s | Datagrams per second per client |
| server_ms_s | Server CPU (datagrams, poll, ticks) per simulated second |

## Baseline (develop at 0.3.0-beta.6, 2026-12-14)

16 players, 60 s, seed 1, adaptive delay, tick 20 Hz, relay instant (seeds 2 and 3 agree within ~25 %):

| profile | err_p95_m | car_p95_m | err_max_m | delay_ms | past_newest_% | jumps_min | event_p50_ms | event_p99_ms | join_ms | down_kbps | down_dgram_s |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| lan | 0.007 | 0.008 | 0.04 | 120 | 0.0 | 0.00 | 9 | 20 | 45 | 137 | 133 |
| good | 0.048 | 0.065 | 0.14 | 152 | 0.5 | 0.00 | 72 | 241 | 109 | 137 | 133 |
| normal | 0.191 | 0.252 | 0.56 | 232 | 1.9 | 0.00 | 148 | 363 | 393 | 138 | 133 |
| bad | 0.504 | 0.754 | 23.23 | 390 | 6.7 | 5.20 | 306 | 701 | 2320 | 148 | 148 |
| awful | 1.944 | 6.196 | 73.62 | 394 | 100.0 | 125.18 | 651 | 1484 | 2570 | 152 | 161 |

Scale, `normal`, 30 s:

| players | down_kbps | down_dgram_s | up_kbps | join_ms | server_ms_s |
| --- | --- | --- | --- | --- | --- |
| 4 | 42 | 75 | 13 | 167 | 0.1 |
| 8 | 79 | 113 | 13 | 350 | 0.4 |
| 16 | 138 | 133 | 15 | 393 | 2.1 |
| 32 | 249 | 149 | 18 | 398 | 9.4 |
| 64 | 466 | 178 | 23 | 760 | 73.3 |

What the baseline says:
- **The adaptive delay is right.** A fixed 120 ms is as good only on a LAN: on `normal` every frame is past the
  newest pose, on `bad` 137 jumps a minute instead of 5.
- **A lost reliable item costs too much.** At 0.5 % loss (`good`) events take 72 ms at p50 but 241 at p99: the
  resend waits for its timer. Options N1 (items and acks in every datagram) and N2 (resend on a gap in the acks).
- **Bursts of loss show as jumps** (`bad`: 7 % of frames past the newest pose, err max 23 m, joining takes 2.3 s).
  Options N7 and N8.
- **400 ms is not enough on a 400 ms round trip** (`awful`: the delay sits at its 400 ms ceiling, every frame is
  past the newest pose, 125 jumps a minute). Option N9 (the ceiling and how the delay follows).
- **Instant relay buys ~70 ms for 4x the datagrams** (`--relay tick`: 35 datagrams a second down instead of 133,
  delay 224 instead of 152 on `good`, and 4x the jumps on `bad`). Option N1/N6: keep the latency, batch the
  datagrams.
- **The server's cost grows with the square of the players in range**: 73 ms of CPU a second at 64 players all in
  range of each other (7 % of a core). Fine today; to watch once people and traffic are shared.
- **Bandwidth is not the limit for players** (138 kbps down for 16, 466 for 64). It will be once people and traffic
  are shared (S13, S14): option N5 (rates by distance under a budget) is measured with them.

## The interest grid

Each tick the server decides, for every player, which entities it sees. Without the grid it looks at every entity
for every player (players x entities). With the grid it first puts every entity with a pose into
square cells on x/y as wide as the leaving range plus a metre (351 m by default), by routing bucket, and each
player only looks at its own cell and the 8 around it. What comes out is the same: the same entities, the same
range and hysteresis, the same buckets, in the same order (ascending net id); a player with no pose yet still sees
everyone. When half of all entities or more are around the player anyway, it looks at all of them as before, so
a crowd costs no more than without the grid. `server/src/grid.rs` checks it: random worlds (cell edges, buckets,
huge and broken coordinates) against the full scan, and two servers side by side, with and without the grid, that
must agree on what every player sees at every tick while ten players and their cars move in and out of each
other's range and change buckets.

The full scan (`--full-scan`) against the grid, `good`, 20 s, every player drives 16 cars of its own (`--cars 16`),
develop at 0.3.3-beta.10, 2026-12-16:

| players | where | server_ms_s full scan | server_ms_s grid | err_p95_m, jumps_min, join_ms |
| --- | --- | --- | --- | --- |
| 64 | `--spread 3000` | 53.9 | 44.0 (-18 %) | the same |
| 128 | `--spread 3000` | 215.7 | 170.9 (-21 %) | the same |
| 250 | `--spread 3000` | 866.4 | 680.3 (-21 %) | the same |
| 64 | together | 464.5 | 465.8 | the same |
| 128 | together | 2615.5 | 2612.5 | the same |
| 64, no cars | `--spread 3000` | 3.2 | 3.1 | the same |

It helps when players are spread over the map and share many entities, the roleplay case. With everyone
together, everyone still has to receive everyone: that part stays the square of the players. Other per-player
work still looks at every player (a pose relayed at once, `relay_instant`, and voice proximity); the grid could
serve there later.
