# BASELINE — first measured build, offline tests and frame cost

**Captured:** 2026-11-30 00:12–00:18, branch `qa/phase00-baseline`
(base `ad19362`, working tree at `fa7c5f7` + the two-section include fix).
**Machine:** see `ENVIRONMENT.md` (i7-11800H, RTX 3060 + Intel UHD, 144 Hz,
125 % scaling).

Every number below came from a command whose log is archived under
`docs/QA/TEST_RUNS/`. Nothing here is estimated.

## Builds

| Command | Exit | Result | Warnings | Log |
|---|---|---|---|---|
| `cmd /c 2_src_port\build_port.bat` | 0 | `BUILD_OK -> RobRunPort.exe` | 3 | `TEST_RUNS/2026-11-30_build_port.log` |
| `cmd /c 5_src_loader\build_loader.bat` | 0 | `BUILD_OK -> Nexus.exe` | 0 in tail | `TEST_RUNS/2026-11-30_build_loader.log` |

Warnings in the overlay build, all pre-existing except where noted:

| Warning | Count | Location |
|---|---|---|
| C4267 `size_t` → `ULONG` | 2 | `rr_mem.c:443`, `rr_mem.c:464` |
| C4005 `_CRT_SECURE_NO_WARNINGS` redefinition | 1 | `gpu.cpp:8` |
| C4013 implicit declaration | **0** (was 3 before the 00-A fix) | — |

Gate inside the build: `render digest: 10/10 cases match`.

## Artefacts

| File | Bytes | SHA-256 (first 16) |
|---|---|---|
| `2_src_port/RobRunPort.exe` | 3 966 976 | `f3379ccc21262144` |
| `2_src_port/scene_test.exe` | 616 448 | `75b795a8c03e6785` |
| `1_run/Nexus.exe` | 4 724 224 | `60e5bdfa908d0284` |

`1_run/Nexus.exe` is byte-identical to `5_src_loader/Nexus.exe` after the
loader build (`cmp` silent).

## Offline tests (`scene_test.exe`, no game, no driver)

Log: `TEST_RUNS/2026-11-30_offline_harness.log`.

| Test | Command | Result |
|---|---|---|
| Projection equivalence | `--proj-test` | 4000 points, 0 disagree, worst 0.000000 px, `RESULT OK` |
| Time windows + clock guard | `--pose-test` | `clock_guard cases=5 failed=0`, `redundant_reads_eliminated=85.6%`, `RESULT OK` |
| Render digests, 10 cases | `--scene=… --ticks=10 --only=… --digest` | all match `2_src_port/render_digests.txt` |

## Integration test (shipped binary, user mode)

`RobRunPort.exe --selftest --nohide --no-pause`, exit 0:
`39 [PASS]`, `0 [FAIL]`, `SELFTEST OK (0 failures)` —
`TEST_RUNS/2026-11-30_selftest.log`.
This exercises config round-trip, projection constants, time-window arithmetic
and the ten render digests inside the shipping executable. It needs no game and
no driver, but it does create a window and a D3D11 device.

## Frame cost (offline harness, synthetic crowd)

40 ticks, 1920x1080, 835 projected / 765 culled entities:

| Layer | avg ms | max ms |
|---|---|---|
| all | 2.788 | 9.798 |
| labels | 1.983 | 7.752 |
| boxes | 0.564 | 3.292 |

These are CPU-side draw submission numbers, not GPU frame time. They are a
baseline for relative comparisons in Phase 10, not a performance claim.

## What is NOT baselined

- GPU present interval, composition time, device-lost behaviour (Phase 05).
- Real game frame rate (needs an authorised live run, Phase 09).
- Memory/allocation growth (Phase 10 soak).
- UI acknowledgement latency (Phase 06).
