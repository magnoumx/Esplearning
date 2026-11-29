# ESPLEARNING — PERSISTENT PROJECT STATUS

**Last updated:** 2026-11-30 (Phase 00-A/00-B/00-C executed)
**Repository path:** `C:\Users\hgjk\Downloads\podkladka\podkladka`
**Git branch / SHA:** `qa/phase00-baseline`, base `ad193621a2`, work commit
`fa7c5f7` + Phase 00 documentation commit (see `git log -1`)
**Authorized test environments:** `docs/QA/SCOPE.md` — owned repo, offline
modes, `scene_test`; third-party games `AWAITING OWNER`; driver/mapper
read-only
**Active phase:** 09 (live RobRun only) — plan written; triggerbot + 8-way outline built; I-020 resolved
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

1. **Owner live check:** run RobRun, enable Triggerbot (keybind default V, adjust in Aim page), confirm it fires only on visible targets and respects delay/FOV/hit chance; then 8-way outline readability.
2. **WP-02/WP-04:** implement no camera/optics shake and the friend whitelist (settings + logic + menu), then live check.

## Most recent session handoff

Phase 00-A/B/C executed. Builds green (`BUILD_OK`, 3 warnings, 0 C4013), gate
`10/10`, offline tests `RESULT OK`, `--selftest` 39 PASS / 0 FAIL. No game, no
driver, no mapper executed. Next: privileged inventory + secret scan, then
documentation reconciliation.

## Permission / resource blockers

- Third-party live game run: `AWAITING OWNER`.
- Driver/mapper execution: `AWAITING OWNER` + isolated VM.
- Owned UE arena for Phase 09: **does not exist locally**.
