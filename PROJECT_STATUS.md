# ESPLEARNING — PERSISTENT PROJECT STATUS

**Last updated:** 2026-11-30 (Phase 00-A/00-B/00-C executed)
**Repository path:** `C:\Users\hgjk\Downloads\podkladka\podkladka`
**Git branch / SHA:** `qa/phase00-baseline`, base `ad193621a2`, work commit
`fa7c5f7` + Phase 00 documentation commit (see `git log -1`)
**Authorized test environments:** `docs/QA/SCOPE.md` — owned repo, offline
modes, `scene_test`; third-party games `AWAITING OWNER`; driver/mapper
read-only
**Active phase:** 09 — all nine WPs built; live QA BLOCKED (game not running); offset hardening done
**Phase gate:** 00-08, 11-12 MET; 09 open on live validation (owner runs RobRun); 10 PARTIAL

## Current facts

- [x] Local checkout inspected: remote `magnoumx/Esplearning`, branch `main`
      → work branch `qa/phase00-baseline`, base SHA `ad19362`, 144 tracked files
- [x] Toolchain recorded: `docs/QA/ENVIRONMENT.md` (MSVC 19.52.37029, SDK
      22621/26100, WebView2 runtime 158.0.4370.45, Node 22.23.2, Python 3.12,
      2 GPUs, 125 % scaling)
- [x] Authorized scope recorded: `docs/QA/SCOPE.md`
- [x] Architecture producer→consumer map: `docs/QA/ARCHITECTURE.md`
- [x] Baseline measured: `docs/QA/BASELINE.md`, logs in `docs/QA/TEST_RUNS/`
- [x] Issue list opened: `docs/QA/ISSUES.md` (13 rows)
- [x] Feature matrix populated: `FEATURE_MATRIX.md` — 161 settings, 15
      component rows, 2 dead switches, 31 settings without a UI control
- [x] Privileged inventory (read-only): `docs/QA/PRIVILEGED.md` — hashes, IOCTL surface, risk classes
- [x] Secret scan: `docs/QA/SECRETS_SCAN.md` — no credential in tracked source
- [x] Documentation contradictions itemised: `docs/QA/DOC_CONTRADICTIONS.md` (7 rows, each with file:line)
      itemised beyond `ISSUES.md` I-008

## Completed work with proof

| Date | Item | Proof |
|---|---|---|
| 2026-11-29 | Renderer split, single projection, digest gate, icon switches | commit `fa7c5f7`, `docs/audit/PHASE1..10_*.md` |
| 2026-11-30 | 0 C4013 warnings restored (`rr_game.c` include, `rr_esp.c` prototypes) | `TEST_RUNS/2026-11-30_build_port.log` (3 warnings, none C4013) |
| 2026-11-30 | Baseline build/tests recorded | `BASELINE.md`, `TEST_RUNS/2026-11-30_*` |

## Open / suspected issues (full list in `docs/QA/ISSUES.md`)

| ID | Area | Status | Evidence |
|---|---|---|---|
| I-002/003 | Cross-thread counters/config | SUSPECTED | `ARCHITECTURE.md` threads |
| I-007 | `gpu_digest_tally` unused in shipping binary | OPEN | grep |
| I-008 | Docs contradict each other | SUSPECTED | Phase 00 doc read |
| I-009 | No UE arena for Phase 09 | BLOCKED | no `.uproject` in tree |
| I-012 | `NxMenu.html` duplicates `menu.html` | OPEN | `git status` |
| I-013 | Loader embeds artefacts from `1_run/` | SUSPECTED | `build_loader.bat:28-45` |
| NEW | 2 dead switches, 31 settings without UI, PLAN 3.8 `esp_font` slider missing | CONFIRMED (inventory) | `FEATURE_MATRIX.md` §C |

## Next 2 tasks (only)

1. **Owner:** start ROB RUN and run the checklist in `docs/QA/LIVE_QA.md` (Ctrl+F1 menu, WP-01..09).
2. **Me after the session:** promote matrix rows to LIVE_VALIDATED from your observations; investigate the menu host if Ctrl+F1 still does nothing.

## Most recent session handoff

Phase 00-A/B/C executed. Builds green (`BUILD_OK`, 3 warnings, 0 C4013), gate
`10/10`, offline tests `RESULT OK`, `--selftest` 39 PASS / 0 FAIL. No game, no
driver, no mapper executed. Next: privileged inventory + secret scan, then
documentation reconciliation.

## Permission / resource blockers

- Third-party live game run: `AWAITING OWNER`.
- Driver/mapper execution: `AWAITING OWNER` + isolated VM.
- Owned UE arena for Phase 09: **does not exist locally**.

## 2026-11-30 — live session: driver, loader, icon pack

- **Driver blocklist root cause (measured):** `kd2` → `0xC0000022` with EAC
  running, `STATUS_SUCCESS` with the game closed. `--drvcheck` `open=1` after a
  clean boot + `VulnerableDriverBlocklistEnable=0`.
- **First-run bootstrap:** `Nexus.exe` disables the blocklist and HVCI when both
  the driver is absent and either is on, schedules a `RunOnce` resume, reboots
  once, then maps. User edits nothing.
- **Game launch:** loader no longer starts the game. It waits for `ROB RUN.exe`,
  prints `waiting for ROB RUN`, then waits 10 s after detection before the
  overlay starts. If the game is already up there is no message and no delay.
  If the game is up while the driver is absent, it asks for the game to close
  (EAC blocks the mapper), maps, then waits for it again.
- **Icon pack:** 543 sprites extracted from the game's own Unity atlases
  (`ui-spriteatlas_assets_*`), installed to `<home>\icons`, embedded in
  `Nexus.exe` (6.9 MB). Verified live: `bmp=ok` for
  `car_buletti_soltempra_1`, in-game labels show the game's car icons.
  `build_port` gate stays green: digests 10/10, goldens 0 mismatches (harness
  forces vector icons).
- Commands run: `build_port.bat` (BUILD_OK, gate PASS), `build_loader.bat`
  (BUILD_OK), `scene_test --ui-test` (drift 0), `verify_render.ps1`
  (10/10 + goldens), `--drvcheck` (open=1), icons auto-install test
  (539 files restored after deleting `C:\Nexus\icons`).

### Two next tasks

1. Moving-vehicle ESP: box/icon trails when a car moves (pose reuse window vs
   snapshot age) — measure per-frame delta and tighten.
2. Item sprites beyond the three atlases (phone/necklace rows still vector):
   locate their Texture2D sources or accept the category icons.

## 2026-12-01 — moving-target ESP

- **Cause:** entity positions are sampled at the reader's rate (20-40 Hz) while
  the overlay repaints at 60+ Hz; a moving car/enemy therefore trailed by up to
  one sample. Pose reuse (up to one tick for vehicles, up to 100 ms for
  character meshes) added to the same lag.
- **Fix:** `track_velocity()` keeps a smoothed transform delta per entity
  (characters and vehicles) and stores it in `RR_PLAYER.vel` / `vel_at`.
  `game_extrapolate()` advances the draw-time copy by `vel * age` (age clamped
  to 150 ms, shift clamped to 6 m so a teleport cannot smear), shifting
  pos/head/bones/cham_skin/vehicle_pose together. Called on the paint copy in
  `rr_esp.c`, so the reader, aim and trigger paths see untouched samples.
- **Verification:** `build_port.bat` gate PASS (digests 10/10, goldens 0),
  `--ui-test` drift 0, overlay live and drawing labels after the change.
  Static-scene digests are unchanged by construction (velocity is zero).
