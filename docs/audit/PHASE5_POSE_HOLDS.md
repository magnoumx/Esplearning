# Phase 5 — Pose hold windows and cache invalidation

Status: **done**. Measurements from runs on this machine.

## What this phase found

The pose path carried six time literals with no stated relationship to any clock:

| literal | sites | meaning |
|---|---|---|
| `100` | 4 | keep the last cham silhouette across a read gap |
| `150` | 3 | keep the last skeleton across a read gap |

Phase 4 derived the *reuse* window from the simulation tick. Phase 5 does the
same for the *hold* windows, and consolidates the three invalidation blocks that
had drifted apart.

## Derivation

| tick period | cham hold | skeleton hold |
|---|---|---|
| 0 (clock unavailable) | 100 ms | 150 ms |
| 16 ms (60 Hz) | 32 ms | 48 ms |
| 20 ms (50 Hz) | 40 ms | 60 ms |
| 50 ms (20 Hz) | **100 ms** | **150 ms** |
| 200 ms | 200 ms | 240 ms |

The 50 ms row is the point: at the tick this machine actually runs, the derived
values are *exactly* the literals they replace. The derivation therefore proves
itself against the tuned numbers - it changes behaviour only where the literals
were wrong, which is every other tick rate.

At 60 Hz the old code held a silhouette for 100 ms, six ticks of stale
animation. The derived window is two.

## Invalidation

Three blocks reset cached pose state and each remembered a different subset:

```c
/* before, block A */  mesh_valid=0; mesh_cham_valid=0; diag_quat_count=0;
                       diag_rotation_count=0; cham_hold_pending=0;
/* before, block B */  mesh_cham_valid=0; diag_quat_count=0;
                       diag_rotation_count=0; cham_hold_pending=0;
```

Block B left `mesh_valid` set, so a cham-root change could invalidate the
silhouette while the skeleton kept the old cache. Both now call
`pose_cache_invalidate()`, which is the only place in the reader that clears
these fields - verified: `mesh_valid = 0` appears exactly once, inside it.

## Acceptance test

```
window period=0   -> 4   want=4   OK      (clock unavailable keeps the old literal)
window period=1   -> 2   want=2   OK      (floor: never reuse under 2 ms)
window period=50  -> 50  want=50  OK      (30 Hz tick: one full tick)
window period=16  -> 16  want=16  OK      (60 Hz tick)
window period=200 -> 64  want=64  OK      (cap)
hold period=0   cham=100 mesh=150 want=100/150 OK
hold period=16  cham=32  mesh=48  want=32/48   OK   (60 Hz: 2 and 3 ticks)
hold period=50  cham=100 mesh=150 want=100/150 OK   (20 Hz: exactly the literals)
hold period=20  cham=40  mesh=60  want=40/60   OK   (50 Hz)
hold period=200 cham=200 mesh=240 want=200/240 OK   (cap)
poses fresh=90 want=90 reused=535 want=535 age_max=48 OK
redundant_reads_eliminated=85.6% want=80..90% OK
tick16_saving=49.9% want=50.0% | tick50_saving=85.6% want=85.7% OK
RESULT OK
```

Every hold row also asserts `cham <= mesh`, so the ordering the shipped code
relied on cannot invert silently.

## A bug in the test itself, worth recording

First run of the new block crashed with `0xC0000005` and printed nothing. Cause:
the comparison table was declared

```c
struct { uint32_t period, cham, mesh, why; } hw[] = { ... "reason" ... };
```

`why` was an integer field initialised from a string literal, then printed with
`%s`. The crash was in the test, not the code under test - which is why the
harness must be as untrusted as the overlay.

## Remaining

1. **The clock guard still has no test.** `!g_pose_clock_changed` is what makes
   every window safe. A `--clock=moving` mode that advances a simulated clock
   while frames arrive faster than it would exercise the guard directly.
2. **`poses_discontinuous` still has no consumer.** It counts rig changes; the
   invalidation is correct, but nothing asserts that a counted discontinuity
   always precedes a fresh read. That relation is one assertion.
3. **Hold windows are not compared with the staleness budget.** A 150 ms
   skeleton hold inside a 54 ms presentation interval means a held pose can be
   painted three times. That is intended for a read hiccup, but it deserves a
   counter so it is not mistaken for lag.
