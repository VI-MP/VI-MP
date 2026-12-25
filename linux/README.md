# VI:MP Linux client for PengVIn

## Where it stands (12-20)

The real client (`client/vimp.cpp`, `scripts.cpp`, `cs.cpp`) is built into one PengVIn native mod, `vimp-mod`, and has
joined a local `vimp-server` 0.3.5 in the game: sync, combat, Lua and C# resources. Everything it still does less
than Windows is a numbered gap in [PARITY.md](PARITY.md), with what was searched and what was tested. The sections
below are the earlier stages and are kept as the record of how it got here.

Build and run (Linux, loopback server only):

1. `cd linux/vimp-mod && cargo build --release --offline --locked`. Needs a C++20 compiler and the Rust
   toolchain; the result is `target/release/libvimp_mod.so` with one export, `pengvin_mod_entry`.
2. Put `mod.toml`, `libvimp_mod.so` and the helper `vimp-linux-helper` (built from `core/helper_main.cpp`) in one
   folder under a throwaway PengVIn `mods` directory. Do not use your installed mods directory.
3. Start `vimp-server --bind 127.0.0.1:<port>`, then run the game with `VIMP_SERVER=127.0.0.1:<port>`,
   `VIMP_NAME=<name>` and `--set title.mods=<that mods directory>`. `VIMP_CS=1` lets the client run C#.

Not built or run here: Windows, MSVC, real Windows clients. See PARITY.md for the full list.

Known issue, joining: about 1 join in 4 on a local server the game freezes for good a few seconds after the world
loads (audio goes on, the picture stops). The mod's log shows `crash: ... that fault was handled` and then
`hang: our pass has not run`. The game's own call that ends the story's prologue script (`TERMINATE_THREAD`) reads a
half-initialised slot in the game's thread registry, and the recovered fault leaves the game's script lock held.
Nothing in the mod can release that lock. Close the game and join again; it is not tied to the server or to which
resources run. Two shared fixes that lower the odds (the clock and weather wait, and the wait before ending a game
script) are not in this pull request: they change Windows too and go in their own. Measured with both: 6 clean
joins of 8 on 12-21; both freezes were at `freeroam: end script`.

Known issue, outfits: on a live roleplay server (12-21) the server's character creator changes our model and then
calls `SetPlayerOutfit`, and the body ends up missing parts: no head, no arms or legs, or a see-through body with
floating clothes. It also happens on a local server with a small resource that makes the same two calls, about 3 runs
in 4. The first apply swaps some of the ped's own items for others. The game's item body lookup returns nothing for the
items tried. The same run on Windows is not known and the report is upstream issue 511. `outfit_sync=0` shows the head,
and then the server's outfit is not applied to us or to other players' copies.

Gated native Linux port of the VI:MP client. Stage 0 proved a PengVIn ABI v1.4 mod can
load and call one game native. Stage 1 adds a Linux build and a POSIX UDP protocol 2
handshake against the real Rust `vimp-server`. Stage 2 adds a reusable headless protocol
session (REL/ACK, snapshot decode, shared clock, entity/node state) proven by two Linux
clients against the real server. No game hook or game process is involved yet.

## Stage 0 proof

Proves:

1. A C++17 Linux shared library (`libvimp.so`) loads as a PengVIn native mod on ABI v1.4.
2. `pengvin_shim.hpp` invokes `MISC::GET_GAME_TIMER` through `host->natives`.
3. The custom overlay callback receives a `pengvin_overlay_t` surface and draws a status panel.
4. Both the script start and the first overlay frame are recorded in the mod log.

Build from the worktree root:

```sh
mkdir -p linux/libvimp/build
g++ -std=c++17 -O2 -fPIC -shared \
  -fvisibility=hidden -fvisibility-inlines-hidden -fno-gnu-unique \
  -Wl,-z,defs,-Wl,-z,now,-Wl,-z,relro \
  -I "$HOME/Projects/PengVIn/mods/sdk/include" \
  -I "$HOME/Projects/PengVIn/crates/pengvin-mod/include" \
  -I linux/libvimp/src \
  linux/libvimp/src/main.cpp \
  -o linux/libvimp/build/libvimp.so
```

Run: stage `libvimp.so` beside `mod.toml` in a throwaway mods directory and pass
`--set title.mods=<dir>` to `pengvin run`. This uses temporary files only and leaves the
installed PengVIn config and mods folder untouched.

Stage 0 result (2026-12-19), installed PengVIn (build of 12-19), mods folder
`/tmp/vimp-spike-mods`:

```text
[INFO] entry OK: abi=1 header_minor=4 size=1216 mod=vimp-spike title_base=0x140000000 timestamp=1794606036
[INFO] overlay callback OK: surface 946x1032
[INFO] native invoke OK: MISC::GET_GAME_TIMER() -> 10290 (out[0]=0x2832)
```

Run log: `~/.local/state/PengVIn/runs/20261219-120539-62195.log`. The title exited
with status 143 when the run was stopped after the proof markers.

## Stage 1: Linux core slice

Files:

- `CMakeLists.txt`: Linux C++17 build, version taken from `cli/Cargo.toml`.
- `core/handshake.hpp`, `core/handshake.cpp`: POSIX UDP socket and handshake state machine.
  Reuses the upstream `client/wire.h` protocol types unchanged.
- `core/handshake_main.cpp`: `vimp-linux-handshake` headless probe.
- `tests/handshake_integration.sh`: starts real local `vimp-server` instances and tests
  WELCOME + session echo + PING/PONG, old-version REFUSE, password join and wrong-password REFUSE.

The handshake sends HELLO exactly as `client/vimp.cpp` does: protocol 2, name, install key,
password, nonzero session number, client version (`0.3.4` from `cli/Cargo.toml`), then an
optional per-server key. It accepts WELCOME only when the echoed session matches, and accepts
a PONG only when its timestamp matches a PING it sent. It sends BYE before closing after a
successful handshake.

Build:

```sh
cmake -S linux -B linux/build \
  -DVIMP_SERVER_BIN=/path/to/vimp-server
cmake --build linux/build -j
```

`VIMP_SERVER_BIN` enables the CTest integration test. Build the Rust server on Linux with
`cargo build -p vimp-server` (debug binary:
`target/debug/vimp-server`). Run the test without CTest with:

```sh
linux/tests/handshake_integration.sh \
  linux/build/vimp-linux-handshake /path/to/vimp-server
```

Manual run:

```sh
vimp-server --bind 127.0.0.1:7788
linux/build/vimp-linux-handshake 127.0.0.1:7788 --name LinuxProbe
```

Stage 1 result (2026-12-19) against server `vimp-server 0.3.4`:

```text
ok: normal handshake: handshake OK: id=1 tick_hz=20 session=4886718345 session_echo=1 server_ms=2 rtt_ms=0 offset_ms=-8351159 hellos=1 pings=1 pongs=1 bytes_out=46 bytes_in=42 datagrams_in=2
ok: old client version: refused: Update VI:MP to 0.3.4+
refused detail: This server runs VI:MP 0.3.4 and lets in that version or newer; your game has 0.3.3. Update with the launcher.
ok: password handshake: handshake OK: id=1 tick_hz=20 session=13968974220149583824 session_echo=1 server_ms=1 rtt_ms=1 offset_ms=-8351169 hellos=1 pings=1 pongs=1 bytes_out=50 bytes_in=42 datagrams_in=2
ok: wrong password: refused: wrong password
ALL HANDSHAKE TESTS PASSED
```

The server log for the manual run showed:

```text
join: LinuxProbe (id 1) from 127.0.0.1:52978
leave: LinuxProbe (id 1): left
```

## Stage 2: headless protocol core

Files:

- `core/udp_socket.hpp`: connected POSIX UDP socket helper, shared by Stage 1 and Stage 2.
- `core/wire_include.hpp`: includes the upstream `client/wire.h` with its non-inline
  `wire::tdiff` made `inline`, so the unchanged header can be used from multiple core sources.
- `core/session.hpp`, `core/session.cpp`: reusable headless `Session` for protocol 2:
  - HELLO/WELCOME/REFUSE and CONNECTING text (session echo checked);
  - PING/PONG and upstream `wire::ClockSync` shared clock;
  - reliable lane built on upstream `wire::RelSend`/`RelRecv`: sequenced REL, ACK,
    retransmission, `REL_BATCH`, and piggybacked `SNAP_ACK`;
  - plain `SNAPSHOT` decode, including optional spin and ACK tails; invalid spin indices
    reject the whole snapshot;
  - `SNAPSHOT_QUANT` decode through upstream `wire::QuantDecoder` (base/delta poses and spins);
  - entity/node/event/blob state, versioned node replacement (`newer16`), CLAIM ownership,
    and GONE handling; snapshot entries only update live known entities, nodes do not revive
    gone entities, and each remote's pose timeline stays sorted by shared time with duplicate
    timestamps ignored;
  - blob splitting on send and bounded reassembly on receive (4 MiB max blob, 256 retained
    blobs / 8 MiB, `blobs_evicted` counter and `takeBlobs()` drain API);
  - optional `KIND_HELLO_NET` capability negotiation for `NET_BATCH`, `NET_QUANT`, `NET_DELTA`,
    `NET_TOKEN`, with 4-byte token wrap/unwrap and snapshot-tick consumption.
- `core/session_main.cpp`: `vimp-linux-probe` two-client integration probe.
- `tests/session_integration.sh`: starts real local `vimp-server` instances and runs the
  probe in plain and `--net` modes.
- `tests/session_unit.cpp`: fake peer regression tests for auto-session echo rejection and
  reopen reset, entity lifecycle and stale-node rejection, invalid spin snapshot rejection,
  outbound blob splitting, blob eviction/drain, oversized inbound blob skip/recovery, and
  `NET_DELTA` snapshot-tick ACK consumption.

The probe connects clients `LinuxProbeA` and `LinuxProbeB`, checks WELCOME/session echo and
PING/PONG clock sync, exchanges versioned appearance nodes (version 1, version 2, then a
stale version 1 that must be ignored), claims a vehicle and sends its appearance/pose,
exchanges 3 ordered JUMP events with exact shared-clock timestamps, verifies each side's
remote entity/nodes/poses and pose lag against its shared clock (plus RTT and per-client
offset agreement), then has B leave and checks that A receives GONE for B. With `--net`, it
requests all four capability bits (`15`); this server agrees to `NET_BATCH | NET_QUANT |
NET_TOKEN` (`11`), so REL_BATCH/ACK piggyback, quantized snapshots and token-wrapped
datagrams are exercised. `NET_DELTA` is requested but not supported by this server and is
masked off; its tick consumption is covered by `session_unit`.

Build (same as Stage 1; `VIMP_SERVER_BIN` enables the two real-server CTest integration tests;
`session_unit` always builds):

```sh
cmake -S linux -B linux/build \
  -DVIMP_SERVER_BIN=/path/to/vimp-server
cmake --build linux/build -j
cd linux/build && ctest --output-on-failure
```

Stage 2 result (2026-12-19) against server `vimp-server 0.3.4`:

```text
probe OK: mode=plain net_want=0 net_caps=0 token_set=0 ids=1,2 gone=1
clock: a_rtt_ms=2 a_offset_ms=-10743705 b_rtt_ms=2 b_offset_ms=-10743705 pose_lag_a_ms=33 pose_lag_b_ms=33
traffic: a(hellos=1 pongs=2 rel_rx=5 rel_batches_rx=0 plain=12 quant=0 entries=7 acks_tx=3 acks_piggy=0 acks_rx=8 tokens=0) b(hellos=1 pongs=2 rel_rx=9 rel_batches_rx=0 plain=17 quant=0 entries=13 acks_tx=6 acks_piggy=0 acks_rx=1 tokens=0)
probe OK: mode=net net_want=15 net_caps=11 token_set=1 ids=4,5 gone=1
clock: a_rtt_ms=2 a_offset_ms=-10743704 b_rtt_ms=2 b_offset_ms=-10743704 pose_lag_a_ms=32 pose_lag_b_ms=32
traffic: a(hellos=1 pongs=2 rel_rx=6 rel_batches_rx=4 plain=0 quant=13 entries=7 acks_tx=2 acks_piggy=1 acks_rx=10 tokens=23) b(hellos=1 pongs=2 rel_rx=10 rel_batches_rx=8 plain=0 quant=18 entries=15 acks_tx=7 acks_piggy=1 acks_rx=9 tokens=27)
```

CTest: 3/3 passed (`session_unit`, `handshake_integration`, `session_integration`). Run logs:
`/tmp/vimp-stage2-run/{plain.out,net.out,server.log}`. Server log confirmed joins and
leaves for A/B in both modes; the integration script checks all four lines per mode. No game
was launched; the PengVIn config hash and empty mods folder were unchanged.

## Gate

Stage 0 and Stage 1 passed and were reviewed. Stage 2 review approved with Minor follow-ups;
the follow-up fixes and new `session_unit` regression coverage are in the worktree and tests
were rerun, pending final check. Stop after this headless protocol core: no game spawn, PengVIn
game hooks, UI/audio replacement, or full client port yet. Do not commit or advance further
without review.
