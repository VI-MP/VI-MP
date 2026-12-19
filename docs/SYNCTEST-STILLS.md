# Partial actor evidence from stills

Stills can preserve the visible state at discrete instants when gameplay
recording is unavailable. They cannot establish motion between images,
timing at frame/audio resolution, correct sound, or a pass/fail. They never
feed the visual queue or status-suite score.

Use an unscored private `run.json` staged with `pack_run.py`, including the
server, client and bot logs. After all expected actors start, record a
`synctest_suite mark still_01` marker; note the elapsed milliseconds from the
client marker when each game-window PNG is taken. Keep the files and their
`stills.json` index together inside that run directory. Example index shape
(use the actual lowercase SHA-256 of every file, not the placeholders):

    {"schema":1,"run_id":"C2-Mac-001","marker":"still_01","frames":[
      {"file":"frame-01.png","offset_ms":520,"sha256":"<first SHA-256>"},
      {"file":"frame-02.png","offset_ms":1800,"sha256":"<second SHA-256>"}
    ]}

    python3 tools/status-suite/check_stills.py \
      --matrix tools/status-suite/status-matrix.json \
      --run evidence/C2-Mac-001/run.json \
      --index evidence/C2-Mac-001/stills/stills.json --lanes shoot

The check requires paired log samples, one matching marker per side, an
exact actor roster and a completed run. The submitted offsets must increase
strictly and fall before the end of both logged marker windows. This is a
log-bound check, not a clock synchronization or proof that a screenshot was
taken at the submitted time. Keep 2–60 PNGs at the same geometry, all with
unique file hashes. File integrity checks do not detect visually identical
images re-encoded into different bytes or establish which content is visible.
Keep evidence private and inspect it before sharing. Track individual
observations separately; use the normal MP4/WebM workflow for clip review.
