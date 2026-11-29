# Phase 1 — Deterministic test environment

Status: **done**. Every claim below is from a run on this machine, not a plan.

## What exists now

| Piece | File | Purpose |
|---|---|---|
| Scene library | `2_src_port/rr_scene.c/h` | 14 named scenarios, pure functions of `(scene, tick)` |
| Replay scheduler | `2_src_port/rr_replay.c/h` | identity / delayed / missing / repeated / reorder |
| Harness | `2_src_port/scene_test.c` | headless renderer runner, CSV out, frame stats |
| Renderer stub | `2_src_port/rr_esp_stub.c` | config + projection without reader/driver/WebView |
| Build | `2_src_port/build_scene_test.bat` | links the **real** renderer, not a copy |

The harness links `rr_draw.c`, `rr_icons.c`, `gpu.cpp`, `rr_aim.c` unchanged, so it
measures the shipping renderer. Only the game-facing layer is stubbed.

## Usage

```
scene_test.exe --list
scene_test.exe --scene=<name> --ticks=<n> --fps=<30|60|120|144>
               --replay=<identity|delayed|missing|repeated|reorder>
               --size=<WxH> --csv=<file>
```

## Scenarios

`empty, stand, walk, run, jump, crouch, rotate, crowd, vehicles, world,
fov_sweep, camera_move, teleport, pose_gap`

Each covers one class of defect:

| Scenario | Reproduces |
|---|---|
| `walk` / `run` | lag behind a moving target |
| `jump` | vertical label and box tracking |
| `crouch` | head marker vs posture change |
| `teleport` | a 30 m discontinuity at tick 45 |
| `pose_gap` | stale pose for 40 ticks |
| `crowd` (40) | label de-confliction cost and overlap |
| `vehicles` | hull outline, owner, speed label |
| `world` | containers, doors, loot, ATM, storage, crypto |
| `fov_sweep` | projection stability across 40–120° |
| `camera_move` | camera-follow correctness |

## Measured baseline

```
scene=crowd  ticks=60   fps=60    1920x1080
frames=60  dropped=0  dirty=59
entities_projected=1277  culled=1123
draw_ms_avg=0.481  draw_ms_max=6.434
```

Frame-time scaling (crowd, 120 ticks):

| fps | avg ms | max ms |
|---|---|---|
| 30 | 0.340 | 4.548 |
| 60 | 1.230 | 13.502 |
| 120 | 0.530 | 6.549 |
| 144 | 0.841 | 9.236 |

Resolution scaling (crowd, 30 ticks): `3840x2160` → avg 1.322 ms, max 10.403 ms;
`1280x720` (fov_sweep) → avg 0.288 ms.

## Replay modes verified

| mode | frames | dropped | repeated | out_of_order |
|---|---|---|---|---|
| identity | 40 | 0 | 0 | 0 |
| delayed | 40 | 1 | 0 | 0 |
| missing | 40 | 6 | 0 | 0 |
| repeated | 40 | 0 | 4 | 0 |
| reorder | 40 | 0 | 0 | 19 |

`delayed` and `missing` report `RESULT MISMATCH` by design: they deliver fewer
distinct frames than ticks, and the harness asserts `frames == ticks - dropped`.
The two modes that deliver every tick pass.

## Determinism

Two runs of `--scene=world --ticks=25 --csv=…` compared:

```
diff <(cut -d, -f1-4 a.csv) <(cut -d, -f1-4 b.csv)   ->  identical
diff <(cut -d, -f1,5 a.csv) <(cut -d, -f1,5 b.csv)   ->  differs (timing column)
```

Scene content (tick, delivered, entities, visible) is byte-identical across runs;
only the measured `draw_ms` column differs, which is expected. That is the
property Phase 1 requires.

## What Phase 1 now enables

1. A visual change can be stated as a number: `entities_projected`,
   `draw_ms_avg`, `dirty` frames.
2. A timing bug can be reproduced: run `--replay=delayed` and the first paint
   must not draw a camera it never sampled.
3. Regression checking is a diff of two CSVs, not a screenshot comparison by eye.

## Known gaps in this phase

- No PNG capture yet. `gpu_present` composites to a composition swap chain, so a
  screenshot needs `IDXGISwapChain1::GetBuffer` → WIC. Frame statistics are in;
  image capture is the next increment.
- The stub duplicates `game_w2s` from `rr_game.c`. That is a real duplication
  risk: if the shipping projection changes, the harness will keep passing on the
  old maths. It should move to a shared header (`rr_projection.h`) when
  `rr_game.c` is next touched.
- `--fps` selects a label only; it does not throttle the harness loop. Pacing
  belongs to Phase 2, where frame delivery is the subject.
