# Phase 9 — One command verifies everything

Status: **done**. Every line of output below is from a run on this machine.

## What was still open

Three reports in a row ended with the same sentence: *the clock guard has no
test*. Phase 4 derived the reuse window, Phase 5 derived the hold windows, and
both leaned on `!g_pose_clock_changed` - the conjunct that makes a 50 ms window
safe. It had never been exercised, and the digest suite could not exercise it
because the digest covers geometry, not time.

Phase 8 also left two verification paths: the build gate (digest) and the
arithmetic tests (`--proj-test`, `--pose-test`) as separate commands.

## 1. The guard moved into a tested function

The decision now lives in one place, and both reuse sites call it:

```c
int pose_reuse_allowed(uint32_t elapsed_ms, uint32_t window_ms, int clock_changed) {
    if (clock_changed) return 0;
    return elapsed_ms < window_ms;
}
```

Before, each site spelled out `!g_pose_clock_changed && elapsed < window`. Two
copies meant the guard could be dropped from one of them without any test
noticing - which is exactly what the reports kept warning about.

## 2. The guard is now exercised

```
clock_guard cases=5 failed=0 OK
moving_clock reused=0 fresh=100 want=0/100 OK
```

Five boundary cases: reuse inside the window with a still clock, denied with an
advanced clock, allowed at `window - 1`, denied at exactly `window`, denied with
both conditions. Then a modelled 125 Hz frame rate against a 125 Hz tick - every
frame sees an advanced clock, so reuse must be zero and every pose a fresh read.
It is.

## 3. The shipped binary verifies the derivations

`RobRunPort.exe --selftest` now carries the same arithmetic, so a user with no
harness gets the check:

```
SELFTEST OK (0 failures)
  [PASS] pose reuse window follows the tick, with floor and cap
  [PASS] cham hold window is two ticks, clamped
  [PASS] skeleton hold window is three ticks, clamped
  [PASS] hold ordering: silhouette never outlives the skeleton
  [PASS] clock change overrides the reuse window
  [PASS] default staleness budget is three 16 ms intervals
```

These are the numbers Phases 2, 4 and 5 replaced with formulas. If a later edit
changes a window or drops the guard, the user's own `--selftest` fails, not just
a developer's harness.

## 4. One gate, three suites

`verify_render.ps1` now runs the digest table *and* the two arithmetic suites:

```
vehicles  vehicles  PASS  480f839af16bbc3d cmds=160
suite     proj-test PASS
suite     pose-test PASS

render digest: 10/10 cases match
GATE_PASS
```

`build_port.bat` step 10 runs all of it. A regression in geometry, in projection
equivalence, or in the time windows fails the same step with the same message.

## State

```
build_port     BUILD_OK   0 errors   3 pre-existing warnings
build_loader   BUILD_OK
1_run\RobRunPort.exe == 2_src_port   (21:01, 3 959 296 B)
1_run\Nexus.exe == 5_src_loader == dist\release   (21:03, 4 716 544 B)
selftest       SELFTEST OK (0 failures), 6 new time checks PASS
render gate    GATE_PASS: 10/10 digests + proj-test + pose-test
```

## Remaining

1. **`--selftest` still does not run the digest.** It would need a hidden window
   and a D2D device inside the test path; the arithmetic half is now there, the
   render half is not.
2. **The digest table has no per-tick-rate cases.** Geometry does not depend on
   the tick, but `--pose-test` now covers the windows that do, so the two suites
   together cover both classes.
3. **`frame_stale_budget` is asserted only at the default.** 48 ms for a null
   stats pointer is checked; the interpolation between 40 and 200 is covered by
   the pose suite but not by `--selftest`.
