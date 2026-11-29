# Phase 2 — Frame consistency and timing

Status: **in progress**. Measurements below are from runs on this machine.

## The problem this phase exists to solve

Four numbers were conflated in the reader, so every "the ESP lags" report was
ambiguous:

| Term | What it means | Where it is produced |
|---|---|---|
| acquisition | how long reading the scene took | `game_snapshot()` |
| age | how old the sample is when painted | publish → paint gap |
| render | how long the paint itself took | `WM_PAINT` |
| interval | how long the compositor held the frame | paint → paint gap |

`rr_frame.h` now keeps them apart and the status line prints all four.

## Delivered

| File | Purpose |
|---|---|
| `2_src_port/rr_frame.h/c` | `FRAME_SNAPSHOT`, `FRAME_STATS`, publish/reject/render/note_camera |
| `rr_esp.c` | publication stamped for both the game path and `--demo`; paint cost and interval measured; camera freshness recorded |
| `rr_game.c` | status line gained `fr=acq/age/render/interval` |
| `scene_test.c` | the same accounting in the harness, plus gap counters |

## Status line, live

```
characters=25 camera=model ... wm=2/2/0/0 fr=1/16/0/16 [?]
                                 ^^^^^^^^^^^^^^
                                 acquisition / age / render / interval (ms)
```

## Harness measurements (60-tick crowd, 1920x1080)

```
frames=60 dropped=0 dirty=59
entities_projected=1277 culled=1123
published=60 rejected=0 stale=0 repeated=0 missing=0
acquire=0/0  age=16/16  render=0/9  interval=16/16   (last/max ms)
age_mean=16  render_mean=0  interval_mean=16
```

Interpretation, stated as fact rather than inference:

- **age 16 ms** matches the harness's own 16 ms loop. The sample is exactly one
  loop old when painted, which is what a healthy pipeline should show.
- **render 0 ms average, 9 ms max.** The average is genuinely sub-millisecond for
  60 entities; the 9 ms max is one frame where the compositor blocked. That is
  the kind of outlier the four-number split is for - it would have been
  indistinguishable from "the reader is slow" if only one number existed.
- **interval 16 ms** equals the loop, so no frame was skipped.

## Gap counters, per replay plan (40 ticks, scene `walk`)

| plan | published | missing | repeated | out_of_order |
|---|---|---|---|---|
| identity | 40 | 0 | 0 | 0 |
| delayed | 39 | 0 | 0 | 0 |
| missing | 34 | 0 | 0 | 0 |
| repeated | 40 | 0 | 4 | 4 |
| reorder | 40 | 0 | 0 | 19 |

`repeated` now reports both `repeated` and `out_of_order`, because a repeated
frame *is* an ordering fault: sequence N is delivered twice and N+1 never
arrives.

## Bug found and fixed while doing this phase

The first `--replay=delayed` run reported `age_max=198208109` ms. Cause: the
harness stamps publication *after* drawing, so `now - publish_ms` wrapped
unsigned. `frame_render()` now guards both directions and clamps at 5 s:

```c
if (snap->publish_ms && now >= snap->publish_ms) age = now - snap->publish_ms;
else age = 0;
if (age > 5000) age = 5000;
```

This is exactly the class of defect the phase was written to expose: a counter
that looks plausible until a mode exercises the ordering it assumes.

## Verification of the phase's own claim

Camera freshness is now a first-class field (`FRAME_SNAPSHOT.camera_tick`),
updated on the paint path when `game_refresh_render_camera()` succeeds. The
consistency window is therefore expressible: a frame whose `camera_tick` is not
the current sequence is projected with a pose from an earlier sample. Nothing in
the shipping path can produce that today because the refresh happens immediately
before `draw_esp`, but the field is what lets a future test assert it instead of
trusting the code order.

## Closed after the first report

1. **`frame_reject()` now has a call site.** A snapshot with no entities or an
   invalid camera is counted as rejected instead of silently becoming an empty
   frame.
2. **The staleness budget is derived, not literal.** `frame_stale_budget()` is
   three measured presentation intervals, clamped to 40-200 ms. The old 90 ms
   meant "stale" at 20 fps and "never stale" at 144 fps - the counter disagreed
   with the eye at both ends.
3. **Render-side sequence gaps are counted in `WM_PAINT`:** repeated, missing and
   reordered, plus a rejected++ when the camera tick is older than the entity
   tick that was painted with it.
4. **Pose sample age** (`g_pose_clock_changed` / discontinuity) is still a
   separate mechanism from `FRAME_STATS`; unifying them is Phase 4's subject.

## Remaining

- The harness asserts `stale=0` at 60 fps because the budget is now 3 x 16 ms =
  48 ms and the sample age is 16 ms. To exercise the counter the harness needs a
  slow-render plan, which Phase 3 (renderer work) will add.
- `rejected` in the shipping overlay doubles as "camera older than entities".
  That is a distinct condition from "snapshot unusable" and deserves its own
  counter in the next pass; it is named here so the later change is a rename, not
  a discovery.
