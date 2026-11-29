# Reference streams — Phase 01

Produced by `scene_test.exe` with `--paced`, which sleeps/spins to an exact
frame boundary. Scene content is a pure function of the tick, so pacing changes
*when* a frame arrives, never *what* it contains: the digest for `walk` at
30 fps and 144 fps is identical (`0xb9840da34afae0fb`, 450 commands).

| File | Scene | Plan | Frames | Mean interval | Target |
|---|---|---|---|---|---|
| `walk_identity_30fps.csv` | walk | identity | 90 | 33.0 ms | 33.3 |
| `walk_identity_60fps.csv` | walk | identity | 90 | 16.5 ms | 16.7 |
| `walk_identity_120fps.csv` | walk | identity | 90 | 8.3 ms | 8.3 |
| `walk_identity_144fps.csv` | walk | identity | 90 | 6.9 ms | 6.9 |
| `walk_delayed_*fps.csv` | walk | delayed | 90 | as above | one late frame |
| `walk_missing_60fps.csv` | walk | missing | 90 | 16.5 ms | every 5th frame dropped |

Columns: `tick,delivered,entities,visible,draw_ms,fov,t_ms,interval_ms`.

`delivered=89 of 90` in the delayed plan is expected: the plan holds one frame
back, so the last published frame is not delivered within the 90-tick window.

## Pacing bug found while producing these

The first implementation used `Sleep(0)` for sub-millisecond waits. On an idle
machine `Sleep(0)` yields a full 15.6 ms timeslice, so the 120 fps stream ran at
~65 fps and 144 fps at ~51 fps. Fixed with `Sleep(left - 1.5)` plus a
`YieldProcessor()` spin. Measured after the fix: 8.28 ms at 120 fps, 6.88 ms at
144 fps.
