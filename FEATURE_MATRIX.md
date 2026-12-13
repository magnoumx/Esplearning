# ESPLEARNING — FEATURE VERIFICATION MATRIX
> **SUPERSEDED (2026-12-08, later same day):** the strip below was reversed.
> `AGENTS.md` §2/§3.1 authorize and mandate stealth/anti-detection (UD) and
> live-game work again; restore driver/mapper/loader from `_preserved_strip_wip/`.
> Rows below are a historical snapshot.

## Live-game strip to offline read-only diagnostics, 2026-12-08

| Component | Status | Evidence and limits |
|---|---|---|
| Build after strip (driver/mapper/loader/aim/spawn/clean removed) | VERIFIED | `build_port.bat` BUILD_OK (SKIP_VERIFY=1), no unresolved externals |
| Offline selftest | VERIFIED | `--selftest`: 37 PASS / 0 FAIL, digest stream stable across two in-process runs |
| Renderer regression gate | VERIFIED | `verify_render.ps1` 10/10 digests, 0 golden mismatches; table updated after intended draw change |
| User-mode read transport (OpenProcess + ReadProcessMemory) | VERIFIED | `--probe --exe mspaint.exe`: attach, 48-byte PBI PEB query, 96-module LDR enumeration |
| Demo overlay | VERIFIED | `--demo --scene=crowd` window + process ran; elevated process could not be closed from non-elevated shell (END hotkey closes) |
| Memory write / injection / input automation removal | VERIFIED | No callers of rr_write/alloc_remote/create_thread/mouse_move/hide_process remain; symbols deleted from headers |
| Menu UI without aim/env/rcs sections | VERIFIED | Both menus parse (node Function on script blocks), tags balanced; label mismatch pre-existing at HEAD |
| LOS raycast telemetry | REMOVED | Worker gated off with the aim subsystem; no other consumer |
| Live-game use | HALTED | Two accounts banned 2026-12-08; no live attach, no stealth/bypass work (AGENTS.md §5) |

Evidence: selftest.log, probe.log, render_digests.txt, this session's build logs.

## Standalone appearance studio, 2026-12-07

| Component | Status | Evidence and limits |
|---|---|---|
| Local fonts, original logo, color/size/stroke/opacity controls | VERIFIED | Actual separate browser preview; no native menu substitution |
| Character/object/typography specimen tabs | VERIFIED | Distinct content, visibility controls and keyboard tab navigation |
| Name placement, snapping, undo/redo and presets | VERIFIED | Pointer/keyboard tests on fixed sample data; name label only |
| Appearance code and local persistence | VERIFIED | 32 validator/codec cases, browser reload/import and actual download readback |
| Clipboard export | PARTIAL | Promise resolves; independent clipboard readback not verified |
| Responsive widths 360–1440 | VERIFIED | Four measured browser widths and captured screenshots; physical DPI not covered |
| Full Layout Studio and native rendering agreement | PARTIAL | Multi-label editing, profile comparisons and native renderer integration remain open |

Evidence: `docs/QA/TEST_RUNS/2026-12-07_appearance.md`. No game, driver, mapper or native application was launched by this work unit.

## 2026-12-07 standalone startup acceptance

This section records fresh standalone application checks. Earlier subsystem rows retain their existing scope and evidence. The UI harness uses the real host/pages with offline test doubles for external services. Detailed results and limits are in docs/QA/TEST_RUNS/2026-12-07_stage01.md.

| Component | Status | Evidence and scope |
|---|---|---|
| Login/settings startup and reopen | VERIFIED | Two cycles per mode with current-source native UI host |
| Reload, late page greeting, F5 retry | VERIFIED | NavigationId-tracked reload and native failure injection |
| Browser process crash recovery | VERIFIED | Owned isolated browser terminated, process exit confirmed, replacement PID and ready visible page observed |
| Resize and DPI bounds handling | VERIFIED | Real window resizing and simulated WM_DPICHANGED, controller/client bounds compared |
| Configuration initialization APP-005 | VERIFIED | 32 concurrent callers with delayed zero-fill, zero invalid default reads after correction |
| Physical cross-monitor DPI matrix | NOT TESTED | Synthetic DPI events cover host handling, physical monitor movement remains pending |
| Real entitlement/network timing and integrated loader | NOT TESTED | External services are offline in this harness |
| Menu thread start/stop ownership APP-006 | VERIFIED | Blocked-worker timeout/restart tests and real login/settings regression cycles |
| Configuration transaction writes APP-009/010 | VERIFIED | Injected close failure, overlapping threads/processes, collision preservation, long-filename round trip through storage API |
| Inbound Unicode bridge APP-013 | VERIFIED | ASCII, Arabic plus non-BMP text, and malformed UTF-16 callback tests |
| Crypto diagnostics APP-019 | VERIFIED | Per-thread last-error isolation test |
| Public cross-thread menu messages | VERIFIED | 1,024 messages from eight producers, owned payloads, per-producer FIFO, close/reopen and shutdown races; isolated native boundary |
| Outbound Unicode APP-020 | VERIFIED | Signed/unsigned UTF-8, invalid input, script fallback, signer-buffer ownership, and Arabic/emoji in real login DOM |
| Callback COM ownership APP-021 | VERIFIED | Four adapters, eight concurrent threads, AddRef/Release counts, null-output handling, invocation and destruction |
| Superseded browser requests APP-022 | VERIFIED | Delayed failed environment completions, recovery, prior-window completion after reopen, and current/fallback error handling; ten injected cases |
| Remaining shared-state/COM lifetime | PARTIAL | Successful delayed controller completion, later config mutations, and excluded worker paths remain unverified; I-050 is partial |
| Repeated UI resource measurements | VERIFIED | 36 complete standalone cycles across three runs, 12 recoveries, checked thread joins and released host pointers; raw host memory/CPU/handle samples recorded |
| Resource leak attribution and extended soak | PARTIAL | APP-023 handle growth remains unattributed; 30-second settling and snapshot-only control recorded; child-process memory/GPU and extended runtime not measured |
| Dependency/obsolete-code review | PARTIAL | Unused generic callback header removed; all three embedded pages have consumers; wider inventory pending |
| WebView current-document boundary APP-007 | VERIFIED | Native URI rejection/equivalence checks and actual canceled about:blank navigation; login/settings recovery regressions |
| HTML-write failure recovery | VERIFIED | Owned blocking-directory fixture produces a native error and no bridge; removal plus F5 restores the page |
| External product links | PARTIAL | Exact fixed allowlist tested; system-browser opening implemented but not invoked during QA |
| Legacy configuration corruption/bounds | VERIFIED | Real storage API, truncated/tampered/appended files, exact/undersized capacity, UTF-8, 65,536-byte boundary and oversized rejection |
| Protected preference key migration APP-011 | PARTIAL | Documentation now matches AES-GCM/public identity derivation; protected-key format migration remains open |

**Generated:** 2026-11-30, Phase 00-B, from `2_src_port/menu_bridge.h`
(`BR_SETTINGS`), the implementation sources and `2_src_port/menu.html`.
**Working tree:** `fa7c5f7` + Phase 00 fixes, branch `qa/phase00-baseline`.

Status vocabulary (from `MASTER_PLAN.md` §2):
`NOT_TESTED` · `IN_PROGRESS` · `SUSPECTED` · `FAILED` · `PARTIAL` · `BLOCKED` ·
`UNSUPPORTED` · `VERIFIED_OFFLINE` · `VERIFIED_INTEGRATION` ·
`VERIFIED_AUTHORIZED_LIVE`.

**No row is `VERIFIED_AUTHORIZED_LIVE`.** Nothing was run against a game.

## A. Subsystems with real evidence

| ID | Component | Source | Evidence class | Status | Evidence |
|---|---|---|---|---|---|
| C-001 | World→screen projection | `rr_render.c:rr_project` | OFFLINE | VERIFIED_OFFLINE | `scene_test --proj-test`: 4000 points, 0 disagree, worst 0.000000 px — `TEST_RUNS/2026-11-30_offline_harness.log` |
| C-002 | Projection used by reader, harness and shipped self-test | `rr_game.c:game_w2s` → `rr_project` | OFFLINE + INTEGRATION | VERIFIED_OFFLINE | Harness and overlay produce identical digests for all 10 cases — `PHASE10` report |
| C-003 | Frame timing split (acquisition/age/render/interval) | `rr_frame.c` | OFFLINE | VERIFIED_OFFLINE | `--pose-test`, `--selftest` timings |
| C-004 | Pose reuse/hold windows from measured tick | `rr_frame.c:pose_reuse_window`, `pose_hold_window*` | OFFLINE | VERIFIED_OFFLINE | closed-form check 85.6 % vs 85.7 %; 50 ms tick reproduces 100/150 ms |
| C-005 | Clock guard (`pose_reuse_allowed`) | `rr_frame.c` | OFFLINE | VERIFIED_OFFLINE | 5 boundary cases + moving-clock model |
| C-006 | Deterministic scenes (14) | `rr_scene.c` | OFFLINE | VERIFIED_OFFLINE | same scene → same digest twice (`--digest` reruns) |
| C-007 | Delivery plans (identity/delayed/missing/repeated/reorder) | `rr_replay.c` | OFFLINE | VERIFIED_OFFLINE | gap counters match per plan |
| C-008 | Renderer command stream | `rr_draw.c` + `render/*` | OFFLINE + INTEGRATION | VERIFIED_OFFLINE | 10 digests in `render_digests.txt`; gate `10/10` |
| C-009 | Config round-trip | `menu_bridge.h`, `menu_webview.cpp` | INTEGRATION | VERIFIED_INTEGRATION | `--selftest` config checks, 39 PASS |
| C-010 | Vehicle/loot glyph switches | `rr_draw.c:192`, `render/rr_loot.c` | INTEGRATION | PARTIAL | digests moved (160→270, 20→30) and demo capture shows glyphs; **no live game check** |
| C-011 | WebView2 state/ack | `menu_webview.cpp` | LIVE (menu) | PARTIAL | signed-envelope unwrap fixed; menu renders and toggles in-game (`docs/QA/evidence/ingame_menu_hotkey.png`); no automated state/ack test yet |
| C-012 | Snapshot publication (double buffer) | `rr_esp.c:1115-1124`, `rr_game.c` snapshot_read/publish_cache | — | PARTIAL | 2026-12-07: roster-generation race fixed (gen captured before row copy, stale-only rejection); gen-filter harness PASS (3 cases); batched transform reads added (NaN-poisoned fallback); 2026-12-07 (live): v1.3.0 roster populates via object-scan fallback — status.log `characters=105→232, camera=model` (overlay s82f353, game pid 28132); on-screen box/marker render still owner-unconfirmed — 2026-12-07: paint n=48 cam=1 live, present DComp-Commit fixed, ESP master toggle must be ON |
| C-013 | Thread safety of counters/config | `rr_esp.c`, `menu_webview.cpp` | — | SUSPECTED | `ISSUES.md` I-002/I-003 |
| C-014 | Driver / mapper | `3_src_driver`, `4_src_mapper` | — | NOT_TESTED | review-only, never executed |
| C-015 | Loader packaging | `5_src_loader` | BUILD + LIVE (spawn) | PARTIAL | `BUILD_OK` 03:55; stale `s<hex>.exe` sweep fixed; live spawn verified (`s236ce5.exe`); payloads RC4+CRC, temp copies zero-overwritten before delete |

## B. Every public setting (161)

Columns: setting · initial · min · max · first implementation use · UI binding
in `menu.html` · status.

`—` in *first use* means the field is declared but never read outside
`menu_bridge.h` (dead switch). `—` in *UI* means no `data-key` control in
`menu.html`.

| ID | Setting | Init | Min | Max | First use | UI | Status |
|---|---|---|---|---|---|---|---|
| S-001 | `enabled` | 1 | 0 | 1 | `2_src_port/aio_launcher.c:20` | yes | NOT_TESTED |
| S-002 | `show_box` | 1 | 0 | 1 | `2_src_port/rr_esp.c:525` | yes | NOT_TESTED |
| S-003 | `show_skeleton` | 0 | 0 | 1 | `2_src_port/rr_esp.c:510` | yes | NOT_TESTED |
| S-004 | `show_name` | 1 | 0 | 1 | `2_src_port/rr_esp.c:525` | yes | NOT_TESTED |
| S-005 | `show_armor` | 1 | 0 | 1 | `2_src_port/rr_esp.c:527` | yes | NOT_TESTED |
| S-006 | `show_distance` | 1 | 0 | 1 | `2_src_port/rr_esp.c:526` | yes | NOT_TESTED |
| S-007 | `show_weapon` | 1 | 0 | 1 | `2_src_port/rr_esp.c:528` | yes | NOT_TESTED |
| S-008 | `show_head` | 1 | 0 | 1 | `2_src_port/rr_esp.c:526` | yes | NOT_TESTED |
| S-009 | `show_corpse_mark` | 0 | 0 | 1 | `2_src_port/render/rr_boxes.c:67` | — | NOT_TESTED |
| S-010 | `show_knockout` | 1 | 0 | 1 | `2_src_port/render/rr_test_config.c:43` | — | NOT_TESTED |
| S-011 | `show_self` | 0 | 0 | 1 | `2_src_port/rr_draw.c:132` | yes | NOT_TESTED |
| S-012 | `show_clan` | 1 | 0 | 1 | `2_src_port/rr_draw.c:136` | yes | NOT_TESTED |
| S-013 | `show_police` | 1 | 0 | 1 | `2_src_port/rr_draw.c:136` | yes | NOT_TESTED |
| S-014 | `show_party` | 1 | 0 | 1 | `2_src_port/rr_draw.c:136` | yes | NOT_TESTED |
| S-015 | `aa_target_party` | 0 | 0 | 1 | `2_src_port/rr_aim.c:87` | yes | NOT_TESTED |
| S-016 | `cham_on` | 0 | 0 | 1 | `2_src_port/rr_draw.c:122` | yes | NOT_TESTED |
| S-017 | `dist_cop` | 0 | 0 | 2000 | `2_src_port/rr_draw.c:41` | — | NOT_TESTED |
| S-018 | `dist_robber` | 0 | 0 | 2000 | `2_src_port/rr_draw.c:42` | — | NOT_TESTED |
| S-019 | `dist_citizen` | 0 | 0 | 2000 | `2_src_port/rr_draw.c:44` | — | NOT_TESTED |
| S-020 | `max_distance` | 30000 | 0 | 200000 | `2_src_port/rr_draw.c:46` | yes | NOT_TESTED |
| S-021 | `skel_distance` | 15000 | 0 | 200000 | `2_src_port/rr_esp.c:1415` | yes | NOT_TESTED |
| S-022 | `line_w` | 1 | 1 | 4 | `2_src_port/rr_draw.c:99` | yes | NOT_TESTED |
| S-023 | `esp_font` | 11 | 8 | 18 | `2_src_port/render/rr_loot.c:61` | — | NOT_TESTED |
| S-024 | `radar_on` | 0 | 0 | 1 | `2_src_port/rr_draw.c:337` | yes | NOT_TESTED |
| S-025 | `radar_range` | 150 | 25 | 500 | `2_src_port/rr_esp.c:1414` | yes | NOT_TESTED |
| S-026 | `aa_on` | 0 | 0 | 1 | `2_src_port/rr_draw.c:306` | yes | NOT_TESTED |
| S-027 | `aa_show_fov` | 1 | 0 | 1 | `2_src_port/rr_draw.c:320` | yes | NOT_TESTED |
| S-028 | `aa_fov_px` | 150 | 30 | 600 | `2_src_port/rr_aim.c:75` | yes | NOT_TESTED |
| S-029 | `fov_change` | 0 | 0 | 160 | `2_src_port/rr_esp.c:1574` | yes | NOT_TESTED |
| S-030 | `silent_aim` | 0 | 0 | 1 | `2_src_port/rr_esp.c:1040` | — | NOT_TESTED |
| S-031 | `direct_aim` | 0 | 0 | 1 | `2_src_port/rr_esp.c:1040` | — | NOT_TESTED |
| S-032 | `silent_hitchance` | 80 | 5 | 100 | `2_src_port/rr_esp.c:1041` | — | NOT_TESTED |
| S-033 | `show_target_line` | 0 | 0 | 1 | `2_src_port/rr_draw.c:328` | yes | NOT_TESTED |
| S-034 | `aa_key` | 0x12 | 1 | 254 | `2_src_port/rr_esp.c:223` | — | NOT_TESTED |
| S-035 | `hk_overlay` | 0x2D | 1 | 254 | `2_src_port/rr_esp.c:225` | — | NOT_TESTED |
| S-036 | `hk_menu` | 0x70 | 1 | 254 | `2_src_port/rr_esp.c:224` | — | NOT_TESTED |
| S-037 | `hk_panic` | 0x23 | 1 | 254 | `2_src_port/rr_esp.c:226` | — | NOT_TESTED |
| S-038 | `aa_smooth` | 5 | 1 | 10 | `2_src_port/rr_esp.c:512` | yes | NOT_TESTED |
| S-039 | `aa_aim_cal` | 100 | 10 | 2000 | `2_src_port/rr_esp.c:739` | yes | NOT_TESTED |
| S-040 | `aa_dist` | 0 | 0 | 1000 | `2_src_port/rr_aim.c:95` | yes | NOT_TESTED |
| S-041 | `aa_target_clan` | 0 | 0 | 1 | `2_src_port/rr_aim.c:87` | yes | NOT_TESTED |
| S-042 | `aa_target_police` | 0 | 0 | 1 | `2_src_port/rr_aim.c:87` | yes | NOT_TESTED |
| S-043 | `aa_multipoint` | 0 | 0 | 1 | `2_src_port/rr_aim.c:112` | yes | NOT_TESTED |
| S-044 | `aa_multipoint_scale` | 100 | 20 | 300 | `2_src_port/rr_aim.c:114` | yes | NOT_TESTED |
| S-045 | `aa_humanize` | 0 | 0 | 100 | `2_src_port/rr_esp.c:972` | yes | NOT_TESTED |
| S-046 | `aa_bone` | 0 | 0 | 9 | `2_src_port/rr_aim.c:82` | yes | NOT_TESTED |
| S-047 | `aa_los_on` | 0 | 0 | 1 | `2_src_port/rr_esp.c:643` | yes | NOT_TESTED |
| S-048 | `aa_closest_first` | 0 | 0 | 1 | `2_src_port/rr_aim.c:129` | yes | NOT_TESTED |
| S-049 | `show_loot` | 0 | 0 | 1 | `2_src_port/rr_esp.c:508` | yes | NOT_TESTED |
| S-050 | `show_loot_nodes` | 0 | 0 | 1 | `2_src_port/rr_esp.c:508` | yes | NOT_TESTED |
| S-051 | `loot_tier_none` | 1 | 0 | 1 | `2_src_port/rr_esp.c:1418` | yes | NOT_TESTED |
| S-052 | `loot_tier_common` | 1 | 0 | 1 | `2_src_port/rr_esp.c:1418` | yes | NOT_TESTED |
| S-053 | `loot_tier_uncommon` | 1 | 0 | 1 | `2_src_port/rr_esp.c:1418` | yes | NOT_TESTED |
| S-054 | `loot_tier_rare` | 1 | 0 | 1 | `2_src_port/rr_esp.c:1419` | yes | NOT_TESTED |
| S-055 | `loot_tier_epic` | 1 | 0 | 1 | `2_src_port/rr_esp.c:1419` | yes | NOT_TESTED |
| S-056 | `loot_tier_legendary` | 1 | 0 | 1 | `2_src_port/rr_esp.c:1419` | yes | NOT_TESTED |
| S-057 | `loot_tier_exotic` | 1 | 0 | 1 | `2_src_port/rr_esp.c:1419` | yes | NOT_TESTED |
| S-058 | `vehicle_chams` | 0 | 0 | 1 | `2_src_port/rr_draw.c:122` | yes | NOT_TESTED |
| S-059 | `show_containers` | 0 | 0 | 1 | `2_src_port/rr_esp.c:504` | yes | NOT_TESTED |
| S-060 | `show_doors` | 0 | 0 | 1 | `2_src_port/rr_esp.c:504` | yes | NOT_TESTED |
| S-061 | `show_dropped_loot` | 0 | 0 | 1 | `2_src_port/rr_esp.c:504` | yes | NOT_TESTED |
| S-062 | `show_vehicle_loot` | 0 | 0 | 1 | `2_src_port/rr_esp.c:504` | yes | NOT_TESTED |
| S-063 | `radar_world` | 0 | 0 | 1 | `2_src_port/rr_esp.c:1414` | yes | NOT_TESTED |
| S-064 | `show_crouch` | 0 | 0 | 1 | `2_src_port/rr_esp.c:1413` | yes | NOT_TESTED |
| S-065 | `show_health` | 0 | 0 | 1 | `2_src_port/rr_esp.c:527` | yes | NOT_TESTED |
| S-066 | `show_vehicle_markers` | 0 | 0 | 1 | `2_src_port/rr_draw.c:174` | yes | NOT_TESTED |
| S-067 | `show_vehicle_occupants` | 0 | 0 | 1 | `2_src_port/rr_draw.c:222` | yes | NOT_TESTED |
| S-068 | `vehicle_label` | 0 | 0 | 2 | `2_src_port/rr_draw.c:180` | yes | NOT_TESTED |
| S-069 | `vehicle_icons` | 1 | 0 | 1 | `2_src_port/rr_draw.c:192` | yes | NOT_TESTED |
| S-070 | `vehicle_shape` | 1 | 0 | 2 | `2_src_port/rr_draw.c:184` | yes | NOT_TESTED |
| S-071 | `car_owner` | 1 | 0 | 1 | `2_src_port/rr_draw.c:217` | yes | NOT_TESTED |
| S-072 | `hide_local_vehicle` | 1 | 0 | 1 | `2_src_port/rr_draw.c:173` | yes | NOT_TESTED |
| S-073 | `freecam_on` | 0 | 0 | 1 | `2_src_port/rr_esp.c:1553` | yes | NOT_TESTED |
| S-074 | `freecam_key` | 0x46 | 1 | 254 | `2_src_port/rr_esp.c:1554` | — | NOT_TESTED |
| S-075 | `freecam_speed` | 40 | 5 | 400 | `2_src_port/rr_esp.c:1558` | yes | NOT_TESTED |
| S-076 | `rcs_on` | 0 | 0 | 1 | `2_src_port/rr_esp.c:823` | yes | NOT_TESTED |
| S-077 | `rcs_strength` | 45 | 5 | 100 | `2_src_port/rr_esp.c:818` | yes | NOT_TESTED |
| S-078 | `loot_label` | 0 | 0 | 2 | `2_src_port/rr_esp.c:508` | yes | NOT_TESTED |
| S-079 | `box_style` | 1 | 0 | 3 | `2_src_port/render/rr_boxes.c:94` | yes | NOT_TESTED |
| S-080 | `box_fade` | 1 | 0 | 1 | `2_src_port/rr_draw.c:275` | yes | NOT_TESTED |
| S-081 | `show_snapline` | 0 | 0 | 1 | `2_src_port/render/rr_boxes.c:77` | yes | NOT_TESTED |
| S-082 | `snapline_radius` | 90 | 0 | 900 | `2_src_port/render/rr_boxes.c:85` | yes | NOT_TESTED |
| S-083 | `radar_cone` | 1 | 0 | 1 | `2_src_port/render/rr_radar.c:114` | yes | NOT_TESTED |
| S-084 | `fade_start` | 2500 | 0 | 200000 | `2_src_port/rr_draw.c:272` | yes | NOT_TESTED |
| S-085 | `show_box_fill` | 0 | 0 | 1 | `2_src_port/render/rr_boxes.c:94` | yes | NOT_TESTED |
| S-086 | `name_plate` | 1 | 0 | 1 | `2_src_port/render/rr_plates.c:89` | yes | NOT_TESTED |
| S-087 | `show_role_tag` | 1 | 0 | 1 | `2_src_port/render/rr_plates.c:64` | yes | NOT_TESTED |
| S-088 | `show_radar_local` | 1 | 0 | 1 | `2_src_port/render/rr_radar.c:108` | yes | NOT_TESTED |
| S-089 | `skel_style` | 1 | 0 | 2 | `2_src_port/render/rr_skin.c:247` | yes | NOT_TESTED |
| S-090 | `skel_joints` | 0 | 0 | 1 | `2_src_port/render/rr_skin.c:251` | yes | NOT_TESTED |
| S-091 | `health_style` | 1 | 0 | 2 | `2_src_port/render/rr_boxes.c:106` | yes | NOT_TESTED |
| S-092 | `health_numbers` | 0 | 0 | 1 | `2_src_port/render/rr_boxes.c:128` | yes | NOT_TESTED |
| S-093 | `show_fps_warn` | 1 | 0 | 1 | — | — | NOT_TESTED |
| S-094 | `name_distance` | 6000 | 0 | 200000 | `2_src_port/render/rr_plates.c:52` | yes | NOT_TESTED |
| S-095 | `detail_distance` | 4000 | 0 | 200000 | `2_src_port/render/rr_plates.c:103` | yes | NOT_TESTED |
| S-096 | `cham_alpha` | 30 | 5 | 100 | `2_src_port/rr_esp.c:510` | yes | NOT_TESTED |
| S-097 | `master_player` | 1 | 0 | 1 | `2_src_port/rr_draw.c:116` | yes | NOT_TESTED |
| S-098 | `master_loot` | 0 | 0 | 1 | `2_src_port/rr_draw.c:117` | yes | NOT_TESTED |
| S-099 | `master_world` | 0 | 0 | 1 | `2_src_port/rr_draw.c:118` | yes | NOT_TESTED |
| S-100 | `master_radar` | 0 | 0 | 1 | `2_src_port/rr_draw.c:119` | yes | NOT_TESTED |
| S-101 | `master_look` | 1 | 0 | 1 | `2_src_port/rr_draw.c:120` | yes | NOT_TESTED |
| S-102 | `master_aim` | 0 | 0 | 1 | `2_src_port/rr_draw.c:306` | yes | NOT_TESTED |
| S-103 | `fight_mode` | 0 | 0 | 1 | `2_src_port/rr_draw.c:115` | yes | NOT_TESTED |
| S-104 | `hk_fight` | 0x72 | 1 | 254 | `2_src_port/rr_esp.c:227` | — | NOT_TESTED |
| S-105 | `weapon_label` | 2 | 0 | 2 | `2_src_port/render/rr_plates.c:102` | yes | NOT_TESTED |
| S-106 | `weapon_icons` | 1 | 0 | 1 | `2_src_port/render/rr_plates.c:114` | yes | NOT_TESTED |
| S-107 | `radar_rotate` | 1 | 0 | 1 | `2_src_port/render/rr_radar.c:142` | yes | NOT_TESTED |
| S-108 | `radar_blips` | 1 | 0 | 2 | `2_src_port/render/rr_radar.c:147` | yes | NOT_TESTED |
| S-109 | `radar_bg` | 0 | 0 | 80 | `2_src_port/render/rr_radar.c:102` | — | NOT_TESTED |
| S-110 | `radar_x` | 0 | -2000 | 12000 | `2_src_port/render/rr_radar.c:87` | — | NOT_TESTED |
| S-111 | `radar_y` | 0 | -2000 | 12000 | `2_src_port/render/rr_radar.c:87` | — | NOT_TESTED |
| S-112 | `radar_marker_size` | 3 | 1 | 8 | `2_src_port/render/rr_radar.c:168` | yes | NOT_TESTED |
| S-113 | `loot_icons` | 1 | 0 | 1 | `2_src_port/render/rr_loot.c:39` | yes | NOT_TESTED |
| S-114 | `show_marker_dot` | 1 | 0 | 1 | `2_src_port/render/rr_boxes.c:143` | yes | NOT_TESTED |
| S-115 | `arrow_size` | 22 | 8 | 64 | `2_src_port/render/rr_oof.c:51` | yes | NOT_TESTED |
| S-116 | `arrow_inset` | 40 | 0 | 200 | `2_src_port/render/rr_oof.c:28` | yes | NOT_TESTED |
| S-117 | `show_oof` | 0 | 0 | 1 | `2_src_port/rr_esp.c:528` | yes | NOT_TESTED |
| S-118 | `oof_range` | 40000 | 500 | 200000 | `2_src_port/render/rr_oof.c:26` | yes | NOT_TESTED |
| S-119 | `oof_size` | 14 | 6 | 40 | `2_src_port/render/rr_oof.c:51` | — | NOT_TESTED |
| S-120 | `show_soldier` | 1 | 0 | 1 | `2_src_port/rr_draw.c:53` | yes | NOT_TESTED |
| S-121 | `show_prisoner` | 1 | 0 | 1 | `2_src_port/rr_draw.c:52` | yes | NOT_TESTED |
| S-122 | `show_citizen` | 1 | 0 | 1 | `2_src_port/rr_draw.c:55` | yes | NOT_TESTED |
| S-123 | `show_robber` | 1 | 0 | 1 | `2_src_port/rr_draw.c:51` | yes | NOT_TESTED |
| S-124 | `show_cop` | 1 | 0 | 1 | `2_src_port/rr_draw.c:50` | yes | NOT_TESTED |
| S-125 | `show_cameras` | 0 | 0 | 1 | `2_src_port/rr_esp.c:501` | yes | NOT_TESTED |
| S-126 | `show_alarms` | 0 | 0 | 1 | `2_src_port/rr_esp.c:501` | yes | NOT_TESTED |
| S-127 | `show_bases` | 0 | 0 | 1 | `2_src_port/rr_esp.c:501` | yes | NOT_TESTED |
| S-128 | `show_workbenches` | 0 | 0 | 1 | `2_src_port/rr_esp.c:501` | yes | NOT_TESTED |
| S-129 | `show_atms` | 0 | 0 | 1 | `2_src_port/rr_esp.c:501` | yes | NOT_TESTED |
| S-130 | `show_bodybags` | 0 | 0 | 1 | `2_src_port/rr_esp.c:502` | yes | NOT_TESTED |
| S-131 | `show_storage` | 0 | 0 | 1 | `2_src_port/rr_esp.c:502` | yes | NOT_TESTED |
| S-132 | `show_defences` | 0 | 0 | 1 | `2_src_port/rr_esp.c:502` | yes | NOT_TESTED |
| S-133 | `show_garages` | 0 | 0 | 1 | `2_src_port/rr_esp.c:502` | yes | NOT_TESTED |
| S-134 | `show_growtables` | 0 | 0 | 1 | `2_src_port/rr_esp.c:503` | yes | NOT_TESTED |
| S-135 | `show_crypto` | 0 | 0 | 1 | `2_src_port/rr_esp.c:503` | yes | NOT_TESTED |
| S-136 | `world_range` | 30000 | 500 | 200000 | `2_src_port/rr_draw.c:167` | yes | NOT_TESTED |
| S-137 | `loot_min_value` | 0 | 0 | 100000 | `2_src_port/rr_draw.c:168` | yes | NOT_TESTED |
| S-138 | `show_loot_value` | 1 | 0 | 1 | `2_src_port/rr_esp.c:508` | yes | NOT_TESTED |
| S-139 | `show_player_list` | 0 | 0 | 1 | `2_src_port/rr_esp.c:1533` | — | NOT_TESTED |
| S-140 | `player_list_key` | 0x4C | 1 | 254 | `2_src_port/rr_esp.c:1532` | — | NOT_TESTED |
| S-141 | `player_list_range` | 200 | 10 | 2000 | — | — | NOT_TESTED |
| S-142 | `instant_loot` | 0 | 0 | 1 | `2_src_port/rr_esp.c:1545` | yes | NOT_TESTED |
| S-143 | `show_misc_world` | 1 | 0 | 1 | `2_src_port/rr_game.c:3761` | yes | NOT_TESTED |
| S-144 | `show_medkits` | 1 | 0 | 1 | `2_src_port/rr_game.c:3752` | — | NOT_TESTED |
| S-145 | `show_cop_boxes` | 1 | 0 | 1 | `2_src_port/rr_game.c:3753` | — | NOT_TESTED |
| S-146 | `show_cash_nodes` | 1 | 0 | 1 | `2_src_port/rr_game.c:3755` | — | NOT_TESTED |
| S-147 | `show_static_loot` | 1 | 0 | 1 | `2_src_port/rr_game.c:3756` | — | NOT_TESTED |
| S-148 | `show_cargo` | 1 | 0 | 1 | `2_src_port/rr_game.c:3758` | — | NOT_TESTED |
| S-149 | `show_buyers` | 1 | 0 | 1 | `2_src_port/rr_game.c:3759` | — | NOT_TESTED |
| S-150 | `show_points` | 1 | 0 | 1 | `2_src_port/rr_game.c:3760` | — | NOT_TESTED |
| S-151 | `hide_empty_containers` | 0 | 0 | 1 | `2_src_port/render/rr_radar.c:31` | yes | NOT_TESTED |
| S-152 | `aa_mode` | 0 | 0 | 2 | `2_src_port/rr_esp.c:313` | yes | NOT_TESTED |
| S-153 | `hk_silent` | 0x71 | 1 | 254 | — | — | NOT_TESTED |
| S-154 | `aa_deadzone` | 2 | 0 | 40 | `2_src_port/rr_esp.c:512` | yes | NOT_TESTED |
| S-155 | `aa_prediction` | 1 | 0 | 1 | `2_src_port/rr_esp.c:949` | yes | NOT_TESTED |
| S-156 | `aa_target_soldier` | 1 | 0 | 1 | `2_src_port/rr_aim.c:17` | yes | NOT_TESTED |
| S-157 | `aa_target_prisoner` | 1 | 0 | 1 | `2_src_port/rr_aim.c:16` | yes | NOT_TESTED |
| S-158 | `aa_target_citizen` | 0 | 0 | 1 | `2_src_port/rr_aim.c:19` | yes | NOT_TESTED |
| S-159 | `aa_target_robber` | 1 | 0 | 1 | `2_src_port/rr_aim.c:15` | yes | NOT_TESTED |
| S-160 | `aa_target_cop` | 0 | 0 | 1 | `2_src_port/rr_aim.c:14` | yes | NOT_TESTED |
| S-161 | `show_aim_line` | 1 | 0 | 1 | `2_src_port/rr_draw.c:306` | yes | NOT_TESTED |
## C. Settings findings from this inventory

| Finding | Detail |
|---|---|
| Dead switches (no reader) | `hk_silent`, `show_fps_warn` — declared in `BR_SETTINGS`, never read by any `.c/.cpp` outside the header |
| Used, no UI control | 30 fields have an implementation reader but no `data-key` in `menu.html`: `show_corpse_mark`, `show_knockout`, `dist_cop`, `dist_robber`, `dist_citizen`, `esp_font`, `silent_aim`, `direct_aim`, `silent_hitchance`, `aa_key`, `hk_overlay`, `hk_menu`, `hk_panic`, `freecam_key`, `show_fps_warn`, `hk_fight`, `radar_bg`, `radar_x`, `radar_y`, `oof_size`, `show_player_list`, `player_list_key`, `show_medkits`, `show_cop_boxes`, `show_cash_nodes`, `show_static_loot`, `show_cargo`, `show_buyers`, `show_points`, `hk_silent` |
| `PLAN.md` claim vs source | PLAN 3.8 says an `esp_font` slider exists; `menu.html` and `NxMenu.html` contain no `esp_font` control. The field *is* read by `render/rr_loot.c` and `render/rr_oof.c`. Status: **claim unverified / UI missing** |
| `player_list_range` | Read only by `menu_webview.cpp`, no UI binding in either HTML file |

These are inventory facts, not fixes. They belong to Phases 06 (UI) and 11
(docs reconciliation).

## D. Counts

| Class | Count |
|---|---|
| Public settings | 161 |
| With an implementation reader | 159 |
| Dead switches (no reader anywhere) | 2 (`hk_silent`, `show_fps_warn`) |
| With a `menu.html` control | 130 unique keys (menu.html has 133 attributes); 31 settings have no control |
| Settings with a dedicated automated test | 0 |

## E. Phase 12 audit note

Rows in section A that say VERIFIED_OFFLINE are backed by a command in
`tools/verify_render.ps1` and a log in `docs/QA/TEST_RUNS/`. Rows C-010
(vehicle/loot glyphs), C-012 (snapshot publication), C-013 (thread state),
C-015 (loader) are PARTIAL or SUSPECTED and are not promoted by the existence of
tests elsewhere.

The 161 settings rows remain NOT_TESTED individually: what is verified is the
*contract* every one of them shares (clamping, round-trip, master propagation,
unknown-key rejection) via `--ui-test`, not the visual effect of each switch in
a running game.

## F. Phase 09 additions (built, live validation pending)

| Feature | State | Where | Live acceptance |
|---|---|---|---|
| Triggerbot (delay, FOV, hit chance, hold, LoS) | IMPLEMENTED, NOT_TESTED live | `rr_esp.c:trigger_tick`, settings `trigger_*` | fires only on a visible hitbox under the crosshair |
| 8-way text outline | IMPLEMENTED, offline goldens updated | `gpu.cpp:gpu_set_text_outline`, `text_outline8` | labels readable over bright surfaces |
| Offset provenance (I-020) | RESOLVED | `offsets/robrun_offsets.json`, `tools/gen_offsets.py` | — |

## G. WP-02 / WP-04 (built, live validation pending)

| Feature | State | Where | Live acceptance |
|---|---|---|---|
| No camera/optic shake | IMPLEMENTED, NOT_TESTED live | `rr_game.c:camera_push` (`no_shake`), log line `no_shake: N frames stabilised` | firing while scoped shows no camera kick; mouse swings unaffected |
| Friend whitelist | IMPLEMENTED, NOT_TESTED live | `rr_friends.c`, aim picker, triggerbot, ESP colour, bridge `friend:add/remove` | listed player is skipped by aim and triggerbot and drawn green |
| Build UAC stall | FIXED | `build_port.bat` plain `taskkill` first | build proceeds with no overlay running |

## H. WP-03 / WP-09 (built, live validation pending)

| Feature | State | Where | Live acceptance |
|---|---|---|---|
| Motion prediction: per-target velocity table, lead = network buffer + sample age, scaled | IMPLEMENTED, NOT_TESTED live | `rr_aim.c:rr_aim_lead_*`, applied in `aa_tick` and `trigger_tick` | strafing target at configured ping → crosshair leads, no overshoot at 0 ms |
| ESP priorities (8 positions incl. Default) | IMPLEMENTED, NOT_TESTED live | `esp_priority`, `render/rr_plates.c`, `rr_draw.c` vehicle card, `render/rr_loot.c` | each mode changes the promised property; Default reproduces the current frame |
| Lead reset on world change | PARTIAL | `rr_aim_lead_reset` exists; not called on detach | call it from `game_clear()` next pass |

## I. WP-05 / WP-07 (built, live validation pending)

| Feature | State | Where | Live acceptance |
|---|---|---|---|
| 3D hitbox visualisation (sphere / capsule rings) | IMPLEMENTED, NOT_TESTED live | `render/rr_skin.c:hitboxes_draw`, `show_hitbox`, `hitbox_style` | rings sit on head/neck/spine joints and scale with distance; capsule strokes connect the same joints |
| Local-vehicle suppression in every layer | IMPLEMENTED, NOT_TESTED live | shared `rr_is_local_vehicle` used by boxes, vehicle chams, radar, aim picker, triggerbot | seated car has no box, no cham, no radar blip; occupants of it are not targeted |
| Lead table reset on detach | IMPLEMENTED | `rr_aim_lead_reset()` called from the detach branch | after reattach there is no stale velocity |

## J. WP-06 / WP-08 (built, live validation pending)

| Feature | State | Where | Live acceptance |
|---|---|---|---|
| Plot panel (owner, distance, main building, wall, outbuildings, VIP end, expiring resource) | IMPLEMENTED, NOT_TESTED live | `rr_game.c:game_plot_info`, `rr_draw.c:draw_plot_panel`, `plot_panel`, `plot_key` | panel shows the plot you are standing on; values match the in-game plot UI |
| Vehicle trunk count | IMPLEMENTED, NOT_TESTED live | `game_vehicle_trunk_count` (WEM._vehicleTrunks 0xC0 → Inventory 0x20), label `T<n>` | car card shows the trunk item count; empty trunk shows T0 |
| Buyer cash | IMPLEMENTED, NOT_TESTED live | `game_buyer_cash` (WEM._buyers 0x2A0 → BuyerData.CashAmount 0x28) | buyer label starts with the cash amount |
| Fix: `RR_OFF_WEM_PLOTS` was 0xE8 in the SDK header while the metadata-39 dump says 0x150 | FIXED | `robrun_sdk_offsets.h` | plot panel reads the real dictionary |
| Laundry status / ETA | BLOCKED | needs the laundering process model (not reachable from the offsets we have) | remains NOT_TESTED |

## UI-02 (2026-12-01, branch `ui/02-v2-integration`)

- Menu presentation: V2 page (`IDR_MENU_V2`, `menu_v2.html`) selected by
  `[ui] menu_v2` (default 1, 0 = original page). Schema, defaults, ranges,
  master propagation and the `set/ack/state/state!/telem` bridge unchanged.
- Verified in the real WebView2 host: 151 keyed DOM elements / 148 unique keys
  / 21 colour channels / 6 key binders; Players panel 37 controls (26 checkbox,
  7 range, 4 cycle) — no key renamed, dropped or duplicated.
- 181 `BR_SETTINGS` keys remain the single source; no UI-only setting added.
- Host-verified paths: checkbox→ack→Save→cfg, rapid toggles, range in display
  units, cycle selector, rejected write toast, Load, page reload, restart
  persistence. WebView2 browser-process recovery is PASS (recreate + reload).
  All 10 sections: live key set equals the static page, no missing/extra.

## 2026-12-13 live visual pass

| Item | Status | Evidence |
|---|---|---|
| Unified ESP range | IMPLEMENTED, LIVE | `max_distance` default 350 m gates players, skeletons, names, weapons, loot and vehicles; live overlay shows car cards only inside 350 m |
| Vehicle range slider removed | DONE | The single Ranges card now exposes only ESP range; per-feature range sliders removed |
| Vehicle PNG cards | LIVE | Real `car_buletti_soltempra_1.png` and other model sprites, original alpha/aspect, distance-scaled below the car |
| Vehicle content toggles | LIVE | label = name/icon/both; name and distance switches independent; speed/occupants/owner optional |
| Skeleton first-pose fallback | IMPLEMENTED | box-derived articulated fallback until the native rig is available; partial rig chain draws when present |
| Health rail | IMPLEMENTED, NOT UNIVERSALLY LIVE | `show_health=1` default, `health_style=0`; remote bars require the replicated HealthModel, armor is the reliably replicated bar |
| Weapon glyph | IMPLEMENTED | 22 px default, real weapon PNG/glyph, `FISTS` when unarmed |
| Streamproof | FIXED | affinity applied to every top-level overlay window, not just the menu |
| Settings reset/share | IMPLEMENTED | Reset defaults, Copy config, Paste config in Settings |
| Background animation / reduced motion / UI scale / panel opacity | REMOVED | fixed presentation; no controls |
