# RELEASE REPORT — Phase 12

**Branch:** `qa/phase00-baseline` **Base:** `ad19362` **Head at write:** `5a50bcd`
**Date:** 2026-11-30 **Machine:** i7-11800H, RTX 3060 + Intel UHD, 144 Hz, 125 % scaling
**Verification classes used:** BUILD / OFFLINE / INTEGRATION. **No LIVE test exists.**

## What is verified

| Area | Evidence | Class | Status |
|---|---|---|---|
| Overlay builds | `build_port.bat` exit 0, `BUILD_OK`, 3 pre-existing warnings, 0 C4013 | BUILD | VERIFIED |
| Loader builds | `build_loader.bat` exit 0, `Nexus.exe` byte-identical copy | BUILD | VERIFIED |
| Projection | `--proj-suite`: 32 pose/size cases, worst 0.0003 px, 0.0002 px P95 | OFFLINE | VERIFIED_OFFLINE |
| Frame contract | `--frame-test`: 6 exact assertions (mixed, repeat, gap, reorder, skew, no-skew) | OFFLINE | VERIFIED_OFFLINE |
| Time windows | `--pose-test`: closed-form match (85.6 % vs 85.7 %), clock guard 5 cases, 125 Hz model | OFFLINE | VERIFIED_OFFLINE |
| Motion continuity | `--motion-suite`: 8 scenes, 0 NaN, only intended jumps (30 m, 3.9 m) | OFFLINE | VERIFIED_OFFLINE |
| Renderer stream | 10 digests, identical in harness and shipped binary | OFFLINE + INTEGRATION | VERIFIED_OFFLINE |
| Rasterised output | 10 golden PNGs, deterministic, hash-checked in the gate | OFFLINE | VERIFIED_OFFLINE |
| Config contract | 161 keys, 483 assertions, 6/6 master propagation, 0 drift in 2000 writes | OFFLINE | VERIFIED_OFFLINE |
| Config round-trip | `--selftest` (39 checks) incl. save/load | INTEGRATION | VERIFIED_INTEGRATION |
| Lifecycle | 20/20 `--selftest` runs exit 0 | INTEGRATION | PARTIAL (no soak) |
| Pacing | 33.0 / 16.5 / 8.3 / 6.9 ms at 30/60/120/144 fps | OFFLINE | VERIFIED_OFFLINE |
| Offsets consistency | 49/49 JSON values match header; 4 macros without provenance allowlisted | OFFLINE | PARTIAL (I-020) |
| Secrets | none in tracked source | STATIC | VERIFIED (pattern scan) |

## What is NOT verified (and cannot be claimed)

| Item | Status | Why |
|---|---|---|
| Live game behaviour (any feature) | NOT_TESTED | no game run in this work; third-party |
| Owned Unreal arena | BLOCKED | no `.uproject` in the checkout |
| WebView2 transport (`ack`, `state!`, reload, dedupe) | NOT_TESTED | needs an interactive window |
| Device lost / resize / multi-monitor | NOT_TESTED | harness renders offscreen |
| Driver and mapper runtime | NOT_TESTED | never executed (by design) |
| GPU present interval, memory growth, 100-cycle soak | NOT_TESTED | not measured |
| `esp_font` slider | MISSING | claimed in PLAN 3.8, absent from both HTML pages (I-015) |
| 4 offset macros | PARTIAL | no JSON provenance (I-020) |

## Regressions avoided / found

1. **Projection duplicated** in the harness (different order + no cull) — fixed;
   harness and overlay now produce identical digests.
2. **Empty golden images** (D2D batch not flushed) and **WIC without COM** —
   both found by the golden test itself.
3. **Implicit declarations** (3 × C4013) reintroduced during a refactor — fixed;
   the build is back to 0 C4013.
4. **Stack overflow** twice (`RR_PLAYER[RR_MAX_PLAYERS]` on the stack) — fixed
   by static buffers in both the self-test and the motion suite.
5. **Sleep(0) pacing** made 120 Hz run at 65 Hz — fixed with a bounded sleep +
   spin.
6. **Config table untestable** — extracted; two extraction bugs caught by the
   linker and by `cfg_save_at`.

## Known issues (full list: `docs/QA/ISSUES.md`)

P1: I-020 (unprovenanced offsets). P2: I-013 (stale payload content), I-015
(missing UI controls), I-002/003 (cross-thread state, SUSPECTED), I-016. P3:
I-007, I-012, I-017, I-018, I-019.

## How to reproduce the whole gate

```powershell
cd 2_src_port; .\build_scene_test.bat
cd ..; powershell -ExecutionPolicy Bypass -File tools\verify_render.ps1
cd 2_src_port; .\build_port.bat          # includes the same gate
```

## Rollback

Everything is on `qa/phase00-baseline`; `main` is untouched at `ad19362`.
`git revert <commit>` per phase, or `git switch main` to abandon the branch.
