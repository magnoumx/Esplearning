# Phase 4 — Pose sampling and reader state

Status: **done**. Measurements from runs on this machine.

## The defect this phase started from

The pose cache reused a skeleton only while the previous read was *under 4 ms
old*:

```c
now - last_sample < (g_batch_state < 0 ? 8u : 4u)      /* vehicles   */
!g_pose_clock_changed && now-motion->mesh_time<4       /* skinned rig */
```

The premise of that cache is written in its own guard: `!g_pose_clock_changed`.
Within one simulation tick the animation cannot advance, so a pose read twice in
the same tick is the same bytes. The literal `4` has nothing to do with a tick.
The measured tick period on this machine is **50 ms**, so 92% of the frames inside
a tick re-read identical skeleton buffers.

This is the same class of defect Phase 2 found in the 90 ms staleness budget: a
hand-tuned constant standing in for a quantity the program already measures.

## The fix

`pose_reuse_window(tick_period_ms)` derives the window from the simulation tick:

| tick period | window | why |
|---|---|---|
| 0 (clock unavailable) | 4 ms | unchanged behaviour, no clock to trust |
| 1 ms | 2 ms | floor: never reuse under 2 ms |
| 16 ms (60 Hz) | 16 ms | one tick |
| 50 ms (20 Hz) | 50 ms | one tick |
| 200 ms | 64 ms | cap: a long tick must not freeze animation |

Both reuse sites now call it. The `g_batch_state < 0` case (batched reader failed,
single reads cost more) keeps its doubled window.

## Counters

`FRAME_STATS` gained the pose side, because "the skeleton is a frame behind" was
otherwise indistinguishable from "the skeleton was never re-read":

| counter | meaning |
|---|---|
| `poses_fresh` | rigs actually read this pass |
| `poses_reused` | rigs served from the cache |
| `poses_discontinuous` | rig changed: different mesh or moved skeleton root |
| `pose_age_max` | oldest reused pose, milliseconds |
| `split_retries` | snapshots re-read because the tick advanced mid-read |

Status line:

```
... fr=0/9/6/54 pose=6/18/0/42 [?]
                  ^^^^^^^^^^ fresh / reused / rig changes / oldest reuse (ms)
```

## Acceptance test — checked against arithmetic, not against itself

```
window period=0   -> 4   want=4   OK  (clock unavailable keeps the old literal)
window period=1   -> 2   want=2   OK  (floor: never reuse for under 2 ms)
window period=50  -> 50  want=50  OK  (30 Hz tick: one full tick)
window period=16  -> 16  want=16  OK  (60 Hz tick)
window period=200 -> 64  want=64  OK  (cap: long ticks must not freeze animation)
poses fresh=90 want=90 reused=535 want=535 age_max=48 OK
redundant_reads_eliminated=85.6% want=80..90% OK
tick16_saving=49.9% want=50.0% | tick50_saving=85.6% want=85.7% OK
RESULT OK
```

The last line is the one that matters: the measured saving is compared with the
closed form `1 - 1/ceil(W/frame)`, not with a range someone picked. 8 ms frames
with a 50 ms window give 85.7%; with a 16 ms window they give 50.0%. Both match
to a tenth of a percent, which is what proves the window follows the measured
period instead of a literal.

## What changed in behaviour

- **Fewer redundant rig reads.** At 120 Hz frames against a 20 Hz tick, 6 of
  every 7 skeleton reads are eliminated (85.6% measured).
- **No change when the clock is unavailable.** Window stays 4 ms.
- **A rig change is now visible.** `poses_discontinuous` counts the silent path
  that forced a re-read while the clock said nothing had changed.

## Risk, stated

Reuse is only legal because `!g_pose_clock_changed` is part of the same
condition, so the window is an upper bound, never the sole gate. If a future
change drops that conjunct, a 50 ms window would show animation frozen for one
tick. The `--pose-test` case `tick50_saving=85.6%` would still pass, so the guard
needs its own test - named here rather than assumed.

## Remaining

1. **The clock guard has no test.** It is the conjunct that makes the window safe;
   the harness has no simulated clock yet. Adding `--pose-test --clock=moving`
   is small and should happen before the window is widened again.
2. **`poses_discontinuous` has no consumer.** It prints; nothing acts on it. A rig
   change should also invalidate the CHAM pose cache, which is Phase 5 material.
3. **Pose age is not compared with the staleness budget.** A reused pose at 48 ms
   inside a 54 ms interval is normal, but nothing asserts that relation.
