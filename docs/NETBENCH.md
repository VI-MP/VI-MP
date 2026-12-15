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
```

## What it simulates

- **Players.** A quarter replay `testdata/rec-larp1.csv` (a real recording, mostly on foot), forward then back so it
  never jumps; a quarter run a 25 m circle at 6 m/s; a quarter drive a figure of eight in town (up to ~33 m/s); a
  quarter a wide one at highway speed (up to ~55 m/s). Each starts at its own point of its path, 5-65 m from the
  others' centre, so some leave and enter each other's 300 m range.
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

## Pose fill and predict

`--pose-fill` is `vimp_pose_fill`, `--predict-ms 60` is `vimp_predict 1`. The senders' speeds are now measured between
two of their poses, as the game client does, not taken from the path: a guess is no better than it would be in a game.

16 players, `--secs 30 --tick 60 --pose-hz 60 --fps 17-60 --delay-min 60 --hermite`, mean of seeds 1 to 3:

| profile | | drawn behind (ms) | err p95 (m) | jumps a minute | events p99 (ms) | up (kbit/s) |
|---|---|---|---|---|---|---|
| good | before | 162 | 0.054 | 0.00 | 246 | 31 |
| good | both, and `--rto --fast-retransmit --net-batch` | 115 | 0.053 | 0.00 | 147 | 54 |
| normal | before | 239 | 0.190 | 0.05 | 375 | 30 |
| normal | the same | 192 | 0.161 | 0.03 | 358 | 54 |
| bad | before | 388 | 0.513 | 3.48 | 757 | 34 |
| bad | the same | 357 | 0.426 | 4.94 | 737 | 57 |

On the bad line predict costs some jumps; `--pose-fill` alone there: err p95 0.363, 3.20 jumps. This is the timeline a
copy is given. How a ped or a car follows it is the game's, and is not in these numbers.
