# PHASE 01 — reproducible user-mode build and offline demo

**Status:** 01-A and 01-B executed. Gate evidence below; one item (menu mode)
not exercised.

## 01-A — build reproducibility

| Step | Command | Exit | Evidence |
|---|---|---|---|
| Inspect build scripts | read `build_port.bat`, `build_loader.bat`, `build_scene_test.bat` | — | side effects below |
| Overlay build | `cmd /c 2_src_port\build_port.bat` | 0 | `TEST_RUNS/2026-11-30_build_port.log`, `BUILD_OK`, 3 warnings, 0 C4013 |
| Harness build | `cmd /c 2_src_port\build_scene_test.bat` | 0 | `BUILD_OK - scene_test.exe` |
| Loader build | `cmd /c 5_src_loader\build_loader.bat` | 0 | `TEST_RUNS/2026-11-30_build_loader.log` |

### Build side effects (inspected before running)

`build_port.bat`:
1. kills a running `RobRunPort.exe` with elevation (`Start-Process ... RunAs`),
2. compiles 20+ objects, links `RobRunPort.new.exe`, renames to `RobRunPort.exe`,
3. runs `stamp_hash.ps1` (writes a code-section hash into the binary),
4. copies to `..\1_run\RobRunPort.exe` and byte-compares,
5. runs the render-digest gate (`tools/verify_render.ps1`),
6. prints `BUILD_OK` or `BUILD_FAIL`.

Step 1 needs elevation for the kill; on a machine with no running overlay it is
a no-op. Step 3 means **the produced binary is not bit-reproducible** even from
identical sources — the stamp is written after linking. That is a deliberate
anti-tamper measure, not a defect, but it must be stated in any "reproducible
build" claim.

`build_loader.bat` embeds payloads from `..\1_run` at build time
(`overlay.enc`, `mapper.enc`, `driver.enc`, `wv2.enc`), so the loader is only
reproducible if `1_run` is in a known state (ISSUES I-013).

`build_scene_test.bat` compiles the harness, links `scene_test.exe`, deletes
`*_test.obj`.

## 01-B — offline harness and reference streams

The harness is the "dedicated offline test binary" the phase asks for: no game,
no driver, no network, no licence, deterministic scenes.

| Capability | Command | Result |
|---|---|---|
| 14 deterministic scenes | `--list` / `--scene=<name>` | `rr_scene.c`, pure function of tick |
| Delivery plans | `--replay=identity/delayed/missing/repeated/reorder` | `rr_replay.c` |
| Exact pacing | `--paced --fps=N` | measured 33.0 / 16.5 / 8.3 / 6.9 ms for 30/60/120/144 |
| Determinism across pacing | `--digest` at 30 and 144 fps | identical `0xb9840da34afae0fb`, 450 commands |
| CSV telemetry | `--csv=<file>` | `tick,delivered,entities,visible,draw_ms,fov,t_ms,interval_ms` |
| Reference streams | see `TEST_RUNS/ref_streams/README.md` | 9 files, 90 frames each |

### Frame-rate independence

Scene content depends on `tick`, not on wall time, so the same tick sequence
produces the same command stream at any pacing. Verified: `walk`, 90 ticks,
30 fps vs 144 fps → same digest and same 450 commands.

### Pacing defect found and fixed

First implementation used `Sleep(0)`; on an idle machine it yields a 15.6 ms
timeslice, so 120 fps ran at ~65 fps. Replaced with `Sleep(left-1.5)` +
`YieldProcessor()` spin. After: 8.28 ms mean at 120 fps, 6.88 ms at 144 fps.

## Not done in Phase 01

| Item | Why |
|---|---|
| `--menu` smoke run | Opens the WebView2 settings window; needs a visible session and could interact with the licence UI. Not run in this unit |
| Clean-machine loader test | Needs an empty `1_run` copy; belongs with the packaging phase (I-013) |
| Bit-reproducible overlay binary | Blocked by the post-link hash stamp by design |

## Gate

> A documented command deterministically builds and runs the safe demo,
> producing an artifact/report without commercial game access.

**Met**: `scene_test.exe` builds from source, runs 14 deterministic scenes with
pacing and replay plans, and produces CSV + digest artefacts. The overlay and
loader also build (`BUILD_OK`). The overlay binary is intentionally not
bit-reproducible because of the hash stamp.

## Phase 04 addition — motion continuity suite

`scene_test --motion-suite` (in the build gate) walks eight deterministic
scenes for 120 ticks and asserts: no NaN, body height between 0.5 and 2.5 m,
and no bone displacement over 1 m per tick except where a jump is intended.

| scene | max displacement/tick | jumps | verdict |
|---|---|---|---|
| stand | 0.0000 m | 0 | OK |
| walk | 0.0533 m | 0 | OK |
| run | 0.3600 m | 0 | OK |
| jump | 0.1205 m | 0 | OK |
| crouch | 0.4500 m | 0 | OK |
| rotate | 0.1667 m | 0 | OK |
| teleport | 30.0000 m | **1 (intended)** | OK |
| pose_gap | 3.9000 m | **1 (intended)** | OK |

Log: `TEST_RUNS/2026-11-30_motion_suite.log`. The ordering "continuous motion,
one intended discontinuity" is what the phase gate asks for: a jump is reported,
not smoothed away.
