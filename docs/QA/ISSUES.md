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
