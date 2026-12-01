# ISSUES — findings with severity and evidence

**Status:** Phase 00 opening list. Nothing here is fixed unless the row says so.
Severity: P0 blocking, P1 major, P2 isolated, P3 cosmetic.

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-001 | P1 | Projection duplicated in harness | **FIXED** `fa7c5f7` | Two `game_w2s` implementations; command streams differed by one ulp and one culled contact. `docs/audit/PHASE10_SELFTEST_RENDER.md` | Regression: `scene_test --proj-test`, digests |
| I-002 | P2 | Frame-stat counters written by reader, read by painter without atomics | SUSPECTED | `docs/QA/ARCHITECTURE.md` "Threads" | TSAN-equivalent or a stress run in Phase 07 |
| I-003 | P2 | `BR_Config` read/written across threads | SUSPECTED | same | Phase 06/07 |
| I-004 | P1 | Hardcoded timing literals (4/90/100/150 ms) | **FIXED** in `rr_frame.c` | Phase 2/4/5 reports | Covered by `--pose-test`, `--selftest` |
| I-005 | P2 | Vehicle/loot glyphs gated by label cycle | **FIXED** `fa7c5f7` | `docs/audit/PHASE10_SELFTEST_RENDER.md` addendum; proof crops | Visual check in game (LIVE, not done) |
| I-006 | P2 | `rr_draw.c` had no test seam | **FIXED** | Renderer split + digest gate | — |
| I-007 | P3 | `gpu_digest_tally` compiled into the overlay, unused there | OPEN | grep: used by `scene_test.c` only | Decide keep/remove in Phase 05 |
| I-008 | P1 | Docs contradict each other (`README` vs `BUILD` vs `PLAN` vs `SINGLE_BUILD`) | SUSPECTED | Phase 00 read of all four; `SINGLE_BUILD.md` references files not in tree | Phase 11 reconciliation |
| I-009 | P1 | No UE arena exists locally; Phase 09 has no environment | BLOCKED | Directory listing: no `.uproject` | Owner must supply a UE project |
| I-010 | P2 | Driver/mapper never executed — no runtime facts | NOT_TESTED (by design) | `docs/QA/SCOPE.md` | Owner approval + isolated VM |
| I-011 | P2 | WebView2 `state!`/`ack` contract has no automated test | NOT_TESTED | Code read only | Phase 06 |
| I-012 | P3 | `2_src_port/NxMenu.html` (1 712 lines, untracked) duplicates part of `menu.html` | OPEN | `git status` | Owner decides which is canonical |
| I-013 | P2 | `5_src_loader` embeds payloads from `1_run/`; stale artefacts silently ship | SUSPECTED | `build_loader.bat:28-45` | Phase 11 packaging test with an empty `1_run` |

## Rules for this file

- A row is `FIXED` only with a commit and a test that fails before / passes
  after.
- `SUSPECTED` means source reading suggests a defect that was **not** reproduced.
- Never downgrade a status to make a phase gate pass.

## Phase 00-D/E additions

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-014 | P2 | Two dead switches (`hk_silent`, `show_fps_warn`) | CONFIRMED | header-only references | remove or wire in Phase 06 |
| I-015 | P1 | 31 settings have no `menu.html` control; PLAN 3.8 claims an `esp_font` slider that is absent | CONFIRMED | `FEATURE_MATRIX.md` §C, `DOC_CONTRADICTIONS.md` D-1 | Phase 06 UI pass |
| I-016 | P2 | `SINGLE_BUILD.md` states wrong driver name/size and a combined mapper+overlay exe | CONFIRMED | D-2, D-3 | Phase 11 rewrite |
| I-017 | P2 | Three identical `driver.sys` copies under different names in `1_run`/`3_src_driver` | CONFIRMED | `PRIVILEGED.md` hashes | Phase 11 packaging |
| I-018 | P3 | 40+ mapper build artefacts (`.obj`, `.tlog`, `.ipdb`) checked in | CONFIRMED | `4_src_mapper/.../build/**` | Phase 11 cleanup |
| I-019 | P2 | `vanta/` 5.7 GB ignored tree inside the repo folder | CONFIRMED | `.gitignore`, `du` | never package |

## Phase 08 addition

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-020 | P1 | Four `RR_OFF_*` macros in the "generated" header have no JSON provenance; one is used by live code | CONFIRMED | `tools/check_offsets.py`, `offsets/allowlist.txt` | obtain the dump or remove the readers; allowlist keeps it visible |

## Phase 09 — I-020 resolved

`RR_OFF_WORLD_VEHICLES` (0x60), `RR_OFF_VWORLD_PARTIES` (0x28),
`RR_OFF_PARTIES_BY_ENTITY` (0x18) and `RR_OFF_PARTY_ENTITIES` (0x10) were
resolved from the VantaLab dump (`fields.csv`, metadata 39) and added to
`FIELD_SPEC` and `offsets/robrun_offsets.json` with a provenance note.
`offsets/allowlist.txt` is empty; `check_offsets.py` reports 53/53.

## Phase 09 — build stall

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-021 | P1 | `build_port.bat` always tried an **elevated** `taskkill`; with no overlay running it queues an invisible UAC prompt and stalls scripted builds (observed: builds taking 8–13 min, 113 stuck `cmd.exe`) | FIXED | commit for WP-02/04; plain kill first, elevate only on failure | none |

## Phase 09 — stale offset in the SDK header

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-022 | P1 | `RR_OFF_WEM_PLOTS` was 0xE8 in `robrun_sdk_offsets.h` but the metadata-39 dump says `_plots` is 0x150; the nearest-plot reader therefore walked the wrong dictionary (and the function was never called) | FIXED | dump `fields.csv` row 11120; `tools/check_offsets.py` extended scope would catch this class | add WEM entries to check_offsets.py |

## Phase 09 — offset hardening findings

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-023 | P1 | `RR_OFF_GAME_MODEL` was 0xD0 (BuiltInModel) while the dump puts GameModel at 0xD8; the chain reader used a literal 0xD0 as its fallback | FIXED | dump `Game.<GameModel>` 0xD8; `rr_game.c` now uses the macro | live check of game attach |
| I-024 | P1 | `RR_OFF_CAR_ENGINE` was 0x38, the *VehicleModel* engine offset; `CarModel.Engine` is 0xF8 | FIXED | dump `CarModel.<Engine>` 0xF8 | live check of car engine state |
| I-025 | P2 | Offset checker only compared the generated header to JSON; the SDK header was never checked | FIXED | `tools/check_offsets.py` now compares both headers against the dump by class+field | run in CI |
| I-026 | P2 | Menu host did not come up in the 2026-11-30 session (no new `embedded menu ready`) without the game attached | SUSPECTED | `LIVE_QA.md` | confirm with game attached |

## 2026-12-01/02 — fresh-VM findings

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-014 | P1 | Loader read/wrote the blocklist under `CI\Policy`; Win11 26100 enforces `CI\Config` | **FIXED** `8ce0c45` | Fresh VM: `Policy=0` → kd2 `0xC0000603`; loader with `Config=0` + reboot → kd2 exit 0, `--drvcheck open=1` | Covered by VM run below |
| I-015 | P1 | Loader staged the mapped driver as a random `dXXXXXX.sys`, but kd2 always maps `kernel-mode.sys` | **FIXED** (this commit) | VM: loader console "mapping the transport" → `finishing installation - rebooting`; kd2 from the same temp dir: `kernel-mode.sys is missing`, exit 1; renaming the blob to `kernel-mode.sys` → exit 0, `DriverEntry STATUS_SUCCESS` | After fix: clean boot, loader maps, `transport loaded`, overlay attached |
| I-016 | P2 | Dashboard says a key is `READY (UNUSED)` but `client-verify` still returns `hwid_mismatch` | OPEN | `NXR-TESTK-000010` reset twice (panel toast "Key can now bind to a new PC"; table `READY (UNUSED)`), yet `POST /api/keyauth/client-verify` keeps answering `HWID Mismatch ... 1 of 1 PC(s)` with the key-derived HWID | Owner: find which store the verifier reads (D1 vs KeyAuth vs KV cache); workaround used: a newly generated key |

## 2026-12-02 — keyauth worker fixes

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-016 | P1 | HWID reset cleared `hwid` but not `hwid_seats`, which the verifier counts | **FIXED** (worker `thenexus-ticket-transcripts`, active version `1a97a1c8`) | Raw rows showed stale `hwid_seats` while the panel said `READY (UNUSED)`; after `SET ... hwid_seats=''` reset clears seats, `client-verify` succeeds with the old key, and the key runs in the VM (`docs/QA/KEYAUTH_HWID_RESET_FIX.md`) | Regression: reset a bound key and verify with a fresh HWID in staging |
| I-017 | P2 | `hwid_for_key()` is case-sensitive: upper- and lower-case spellings of one key are different devices | OPEN | VM: seat bound to `NXR-KEFFE...` (lowercase key); uppercase key hashed to `NXR-KC0F...` → mismatch until reset | Normalise (toupper) before hashing in loader + overlay, or store both `hwid` values at bind |
