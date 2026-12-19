# Synctest visual review: private game observer

Use the [dedicated private fixture](STATUS-SUITE.md), not the server-data
`/synctest` command on Derby. The latter is a quick preview and does not emit the
paired run records. The Rust bot is a protocol actor; only a real observer game
can witness presentation. A Windows observer is the reference. If comparing
macOS, use a separate run ID and note its launcher, runtime and client build.

## Capture and separate the evidence

1. Keep a private loopback server, a single observer, and only the specified
   lane(s). Select the same lane list for the bot's `--lanes` and the server's
   `synctest_suite start RUN_ID OBSERVER_ID LANES SECONDS`. Confirm
   `--list-lanes` from the binary you use. Default mode is the legacy fifteen,
   not every selectable lane. Use a new run ID for each baseline or candidate.
2. Capture only the game window and its audio, not microphone, desktop or
   notifications. Start before the command; issue `synctest_suite mark clip_01`
   after the bots start and keep recording past its end. Confirm the visible RUN and
   clip cue in game. Hold camera, model, route, audio level and game build fixed
   for comparable reruns. Frame the entire path or the relevant vehicle part.
   For multi-angle captures, use new runs rather than cutting out unwitnessed phases.
3. Preserve the client's `vimp.log`, server stdout, bot stdout, and the clip from
   that same capture. Use fresh per-process logs when possible; use the real UTC
   start time and exact builds when running `pack_run.py` (see the suite guide).
   Keep artifacts private, inspect for identifying data before any sharing, and
   do not commit capture files or raw logs.
4. Optional preflight for a recorded actor run (requires `ffprobe` on PATH):

       python3 tools/status-suite/check_capture.py --matrix tools/status-suite/status-matrix.json --run evidence/C2-base-001/run.json --lanes shoot --min-seconds 10 --require-audio

   This checks file integrity, matching run markers and samples, expected
   roster, stream metadata and minimum video length. It rejects clips whose
   video timestamps are sparse or end while the audio continues (more than
   0.5 seconds of timing padding, a gap over 1 second, or fewer than four
   timed video packets per second on average). This is a bounded packet
   check, not a frame decode or a target gameplay FPS. It cannot verify the
   cue in the video, hear the audio, prove that the bot log belongs to this run, or score
   gameplay. Use the optional per-action C2 trace where available to confirm
   the actual bot/server/client chain. For other lanes only credit visible
   phases that can be aligned to verified stimuli.
5. Record a clip timestamp and expected/seen/heard result per cue. A **fail**
   needs a witnessed stimulus with a missing, wrong or extra observable result;
   missing markers, input, a compatible model, angle or audio make that cue
   **inconclusive**. Do not claim a case pass beyond the exercised criteria.
   Do not infer that health readbacks prove dents, smoke or fire.

## Selectable lanes in canonical order

Times below are capture budgets in seconds, not latency acceptance thresholds;
repeat if the full sequence is not visible. Budgets include lead-in and a
margin for an ordinary settle. Choose audio for `shoot`, `rifle`, `ambulance`
and for any engine, vehicle or fighting audio claim. Other rows are visual.
Do not infer official status coverage from this table.

| Lane | Budget | Witness in the observer clip |
| --- | ---: | --- |
| walk | 50 | Full outbound/return cycle over the default 25 m lane; walk gait, endpoint pause/turn and no foot sliding. |
| run | 30 | Full outbound/return cycle; run rather than walk/sprint, and no endpoint overshoot. |
| sprint | 25 | Full outbound/return cycle; sprint transitions and no snap or endpoint overshoot. |
| jump | 15 | Multiple stationary jumps: rise and land once per cue at the same spot; note a visible pose without jump animation separately. |
| runjump | 35 | Jumps while running in both directions; no landing snap or unexpected stop. |
| crouch | 60 | Crouched locomotion on both legs; no standing gait or sliding. |
| aim | 50 | Weapon and aim while moving; muzzle/ped orientation tracks the observer spot, without a firing claim. |
| shoot | 15–20 | Three complete bursts with pistol; for each emitted slot separately count visible firing animation, muzzle flash and audible sound (one each). No shots in the gaps. |
| melee | 20 | Select `melee,shoot` together; focus the melee bot striking its partner and stopping between fight windows. Do not score the partner's pistol on this run. |
| rifle | 25 | Holstered/visible carried weapon, draw, aim, two grouped bursts, lower and reholster; note missing groups and duplicated presentation separately. |
| reload | 15 | Repeated pistol reload without a fire/equip cue; distinguish a native submission from real animation. |
| teleport | 20 | Moves abruptly between endpoints; no interpolated journey or rubber band in between. |
| turn | 15 | Facing changes on the same spot; no translation or gait change. |
| gait | 20 | Walk → run → sprint → idle on each leg; no foot sliding at endpoints. |
| stopturn | 22 | Run, stop, turn 180° in place, return, strafe out/back, idle; no snap. |
| injured | 16 | Healthy outbound gait and visible limp on return; repeats without a persistent limp on healthy legs. |
| car | 40 | Enter, drive out, pause, reverse to the start; stable occupant and no positional snaps. |
| carride | 45 | Seat, drive, and return; leaving begins before the bot is fully out, with no reseat after exit. |
| steer | 20 | Observe front wheels on a compatible parked vehicle: centered, full left, full right, centered. |
| hazards | 28 | Left-only, off, right-only, off, both, off. View both lamps; distinguish both from one hidden lamp. |
| ambulance | 30 | Siren lights-only then lights + siren audio; siren stops, three separate horn presses, hazards, high beams. View in dim light and record audio. |
| engine | 26 | On → off → on with no car replacement; use supported sound/visible cues, mark engine ambiguous if not observable. |
| doors | 60 | On a supported model, each of six panel slots opens individually and then shuts; capture at least 48 s after seating. |
| lights | 25 | In a dark scene confirm off → low → high → off without a replacement vehicle. |
| vehhealth | 40 | Witness full → body-only loss → engine loss while body holds → restore via paired readbacks. Score visual changes separately and only where visible. |
| detach | 25 | Slot 0 detaches and returns on the supported fixture; not a bumper or dent test. |
| tyrewindow | 40 | Slot 0 tyre bursts first, then window slot 0 goes; both return on repair. Use a fixture with both parts. |
| dirt | 28 | Dirt 0 → 7 → 15 → 0; use fixed lighting and paint/model so grime is distinguishable. |
| park | 45 | Watch at least the full 20 s unoccupied, tilted test pose: no rocking or creep; corroborate <0.3 m pose error and near-zero rotation writes in the observer log. |

For late join, first confirm several shots in a **continuous** observer, stop
that isolated stimulus interval, join a separate real observer, and check the
current weapon appears without historical flash/sound. Resume the stimulus as
a positive control. Use a separate record; this is not established by a
single-observer C2 report, an offline protocol simulation, or the preflight.

## Track the manual lane review

Build the checklist from the exact observer run's bot binary. This command does
not launch bots or a server. Keep the files in a private evidence directory:

```sh
vimp-bot --list-lanes > evidence/lanes.txt
python3 tools/status-suite/visual_queue.py --lane-list evidence/lanes.txt
```

With no review records, all lanes are pending. Add `--reviews evidence/reviews.json`
to combine completed **manual** judgments with the checklist. Example format:

```json
[
  {
    "lane": "shoot",
    "verdict": "pass",
    "observation": "All three groups: one visible flash and audible sound per cue.",
    "bundle": "c2-base-001/run.json",
    "marker": "clip_01",
    "cue_seconds": [2.1, 7.3, 12.2]
  }
]
```

For a pass or fail the tool rechecks the bundle, clip length, actor roster, cue
time and audio where required. It never examines gameplay itself. An
`inconclusive` entry needs only a lane, verdict and observation. The percentage
is manually verified acting lanes divided by selectable lanes. It does not
update or claim coverage of the separate VI:MP status matrix.
