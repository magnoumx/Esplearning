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

## 2026-12-06 — static security & bug audit (5 specialist lanes + lead verification)

Full report with evidence quotes, attack chains and fix sketches:
`docs/QA/SECURITY_AUDIT_2026-12-06.md` (IDs below map to AUD-xx there).
Mode: STATIC — no builds/tests/executions; every P0/P1 re-verified against source.

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| I-027 | P0 | Loader self-update executes downloaded binary with no signature; `X-File-SHA256` optional + same-origin; `Nexus.ini` can repoint the URL (AUD-01/22) | PART-FIXED (ini-repoint leg closed 2026-12-07; signing still open) | `loader.cpp`: `update_url()` now returns the pinned `tickets.thenexus.cc` constant only — the `[loader] update_url` ini read is deleted; the dead `download_base_url()`/`cache_dir_for_version()`/`ensure_artifact()` chain (zero callers) is removed, taking the `[loader] download_base` override with it. A local `Nexus.ini` edit can no longer repoint the elevated loader at any host. Binary-verified on the built Nexus.exe: `update_url`/`download_base` ini keys absent, pinned URL present, `[loader] key` convenience untouched (documented in README/FIRST_RUN_BOOTSTRAP). build_loader.bat BUILD_OK exit 0, warnings identical. Remaining open: release signing + signature verification before swap (AUD-01, needs owner input on key management) and the optional same-origin `X-File-SHA256` check | Sign releases, verify before swap, pin host |
| I-028 | P0 | Driver SEH non-functional in manually mapped image (no `RtlAddFunctionTable` anywhere) — root cause of observed 0x7E/0x50 (AUD-02) | FIXED (static; live retest pending owner authorization) | `wm_drv.c` (WmSafeRead/WmSafeWrite + veil/list scans converted, build 2026-12-06); **correction:** `RtlAddFunctionTable` is NOT exported by ntoskrnl (live `link /dump /EXPORTS` on ntoskrnl.exe: only `RtlLookupFunctionEntry`; absent from km ntoskrnl.lib and km headers) → registration impossible from a mapped image; mitigation = fault-free `MmCopyMemory` probes for all raw derefs of unowned memory (`wm_drv.c:552-603`, `706-806`, `827-996`) | Retest 0x50/0x7E scenarios offline (owner-authorized); consider a mapper-side header-preserving variant long-term |
| I-029 | P1 | `5_src_loader/loader_update.c` Ed25519 verifier is a stub returning 1 for every signature; compiled into Nexus.exe (AUD-03) | OPEN | `loader_update.c:308-317`; `build_loader.bat:68` | Implement real verify or delete module |
| I-030 | P1 | ECDSA reply verification fail-open: placeholder key → `-1` treated as pass in overlay and loader (AUD-04) | PART-FIXED (fail-closed code done 2026-12-06; **transition flags now ON in builds 2026-12-07** — see below; real SPKI pinning blocked on owner's key) | `rr_auth.c:43-56, 610-620, 688-708`; `loader.cpp:153-166, 214-228, 1084-1100`; string-length heuristic replaced by structural DER gate (complete 91-byte P-256 SPKI required for "key pinned"); `sv != 1` now rejects in both clients; unsigned acceptance only via `RR_AUTH_ALLOW_UNSIGNED` / `NEXUS_ALLOW_UNSIGNED` build flags, logged/printed, never silent. **2026-12-07: the fail-closed gate caused a live regression — the server (`tickets.thenexus.cc`) does not sign replies (auth.log shows 131× `ECDSA P-256 signature verification failed` → st=9 TAMPER; raw replies have no `sig`/`sig_payload`), so every login failed and the overlay's attach loop (gated on `rr_auth_live()`, `rr_esp.c:1375`) never attached → "No saved session" + "can't find the game" (one root cause, two symptoms). Fix: both build scripts now set the flags to 1 as the documented transition (loader rebuilt BUILD_OK; port rebuild was blocked by the owner's WIP `game_*` calls — RESOLVED same day: definitions added to `rr_game.c`, port + AIO rebuilt BUILD_OK). Flag-on behavior verified by offline harness against the real `apply_reply`: unsigned matched reply → RR_AUTH_OK + `rr_auth_live()` true, invalid-key/maintenance/hwid-conflict replies still honored — RESULT-PASS 0 failures** | Owner: generate/pin the real Worker P-256 SPKI and have the Worker sign replies (`sig`/`sig_payload`); then flip both flags back to 0. Note: repo's `worker.js` does not implement `/api/keyauth/client-verify` (that is `tickets.thenexus.cc`) and has no ECDSA signing yet |
| I-031 | P1 | `C:\Nexus` user-writable staging + fixed-path `swap.bat` TOCTOU → elevated exec (AUD-05) | FIXED (2026-12-07) | `rr_paths.c`: `C:\Nexus` is created with (and existing installs re-ACLed to, on every `rr_home_dir` call) an explicit protected DACL `D:P(A;OICI;GA;;;BA)(A;OICI;GA;;;SY)(A;OICI;GR;;;BU)` — Admins/SYSTEM full, Users read-only, inheritance from `C:\` cut; if the DACL cannot be enforced the fixed dir is rejected and the LOCALAPPDATA fallback is used instead of leaving it user-writable. `loader.cpp` `try_update`: batch now has a random name (`s%06x.bat`) inside `make_temp_dir()` (which creates the dir with an owner-only DACL owned by the process token's owner SID — the original `O:SY` form failed with ERROR_INVALID_OWNER 1307 on every launch path without SeRestorePrivilege and made the loader die with "could not create a staging folder" right after the key check; fixed 2026-12-07), written via a held `CreateFileW` handle (no sharing) that is only closed after `CreateProcessW` — the fixed `<home>\swap.bat` TOCTOU window is gone; the batch self-cleans its dir (`rmdir`). `install_attempts.txt` moved to `HKLM\SOFTWARE\Nexus\InstallAttempts` (REG_DWORD, admin-writable only). Evidence: 11-check harness against the real `rr_paths.c` — elevated run re-ACLed the live `C:\Nexus` (before: `Users:(I)(RX)` + `Authenticated Users:(I)(M)`; after: `Administrators:(F)`, `SYSTEM:(F)`, `Users:(R)`, protected, no Authenticated Users), DACL protected bit set, no write ACE for Users/Authenticated Users, Users effective rights read-not-write, existing data preserved, existing files re-inherited the restrictive ACL, unelevated write to `C:\Nexus` DENIED, elevated write OK with restrictive inheritance on new files, registry counter read/write OK elevated — RESULT-PASS 0 failures; build_port.bat + build_loader.bat BUILD_OK exit 0, warning sets identical to previous builds. Root cause found while testing: SDDL `RX` is not a valid file right (conversion fails with ERROR_INVALID_ACL 1336, silently disabling the whole fix) — `GR` is used instead. Live update swap flow NOT RUN (needs an owner-authorized elevated update test) | Restrictive-DACL staging dir, random batch name, hold handle |
| I-032 | P1 | First-run HVCI branch reboots even when disable failed, no attempt counter → reboot loop (AUD-06) | FIXED (static; 2026-12-06) | `loader.cpp`: HVCI branch now tracks `hvci_cleared`; if `disable_hvci()` fails it prints the manual-removal instruction and exits 1 WITHOUT rebooting; reboot path gated by `install_attempts() < 3` with the counter incremented before `reboot_silent()` (same bound as the mapping-failure and overlay-exit-2 paths); dead `reboot_for_install()` deleted (zero callers, verified by grep). All 3 remaining `reboot_silent` call sites bounded. Live first-run/HVCI test pending owner authorization |
| I-033 | P1 | Config key falls back to current date when `RTC\BootId` absent; return ignored → settings silently reset daily (AUD-07) | FIXED (2026-12-06) | `rr_config_crypt.c`: `get_machine_key` fallback is now FNV-1a(`MachineGuid`) (stable, same registry value `rr_auth.c`/loader HWID already use) instead of `wYear^wMonth^wDay`; returns 0 when neither source is readable and `derive_key` now checks it and aborts with a `set_error` message instead of deriving a daily-changing key. `rr_esp.c` `cfg_load_at`: decrypt failure now logs the reason (`config.log`) before the legacy fallback instead of silently parsing ciphertext. Evidence: 7-check offline harness against the real module — encrypt/decrypt round-trip ×2 byte-identical (key stable across calls), MachineGuid readable, tampered ciphertext rejected, error surface populated — RESULT-PASS 0 failures; verified the harness exercised the fallback path (`RTC\BootId` absent on this host, MachineGuid present). build_port.bat BUILD_OK exit 0. Note: configs saved by old builds on machines WITHOUT the RTC service were date-keyed and will not decrypt under the stable key — one-time reset, logged by the new config.log line |
| I-034 | P1 | Menu message signing dead end-to-end: `verify_message` zero callers, page drops `sig`, host falls back unsigned (AUD-08) | OPEN | `menu_message_signing.c`; `menu_webview.cpp:233-247, 378-390`; `menu.html:1584-1585` | Delete layer or complete it fail-closed |
| I-035 | P1 | `sign_message` `esc[3072]` truncates every `state:` frame (~4.7 KB escaped) — menu settings cannot populate (AUD-09) | FIXED (2026-12-06) | `menu_message_signing.c`: escape buffer heap-sized (`2*len+1`), envelope grow-on-demand static, `snprintf` overflow now fails instead of clamping; MAC covers the FULL payload (was first 1024 bytes) in both `sign_message` and `verify_message`; `verify_message` payload buffer heap-grown (was `static char[1024]`). **Root cause found while testing: `compute_hmac` opened the provider without `BCRYPT_ALG_HANDLE_HMAC_FLAG`, so `BCryptCreateHash` rejected the secret (`0xC000000D`) — `sign_message` returned NULL for every message and the menu ran on the unsigned fallback.** Fixed with the flag (HMAC hash object is 422 vs 326 bytes, buffer sized after open). `json_extract_string` unescape completed to match the encoder (`\" \\ \n \r \t`) for verify round-trip. Evidence: 9-check offline harness (4.7 KB state-like payload with quotes/backslashes/newlines: envelope carries tail, JSON.parse-shaped, verify round-trip identical, tampered tail rejected, small payload, buffer reuse) RESULT-PASS 0 failures; build_port.bat BUILD_OK exit 0 |
| I-036 | P1 | Login state push interpolates server-controlled `auth_msg` unescaped into JSON (AUD-10) | FIXED (2026-12-06) | `menu_webview.cpp`: login state frame now built with `jcat_int`/`jcat_str` (the same escaping helpers the settings page already uses) instead of raw `snprintf %s` interpolation; the fixed `char auth[320]` cap is gone (`std::string`). `auth_hwid` also escaped for consistency. Evidence: 9-check offline harness with hostile `auth_msg` (quotes, backslash, newline, tab, control byte): value validates as a JSON string, no raw quote/newline in frame, `\"`/`\\`/`\u0001` escapes present, benign message byte-identical — RESULT-PASS 0 failures; build_port.bat BUILD_OK exit 0. Live login-page test pending owner authorization |
| I-037 | P1 | Veil restore/stale-slot deref freed EPROCESS (UAF) → 0x50/0x139 (AUD-11) | OPEN | `wm_drv.c:774-801, 815-823` | Hold `ObReferenceObjectByPointer` refs in slots |
| I-038 | P1 | Mouse callback: range-only validation + called at PASSIVE (contract DISPATCH) → 0x7E/queue corruption (AUD-12) | OPEN | `wm_drv.c:293-306, 344` | Raise IRQL; resolve from connect data; re-resolve per call |
| I-039 | P1 | Hotkey ids 0/4 unreachable: `hk_deliver` guard `id<1||id>3` — fight mode + aim re-pick dead (AUD-13) | FIXED (static; 2026-12-06) | `rr_esp.c`: guard widened to `id<1\|\|id>5` in `hk_deliver`/`hk_release`; aim re-pick moved from id 0 to distinct id 5; `vk_to_id` returns 5 for `aa_key`, 0 stays the unmapped sentinel; poll loop now edge-detects the aim key (`hk_deliver(5,"poll")`) — the only source that sees mouse-button aim keys (default `VK_RBUTTON`); state arrays already sized 6 | Live key-press test (F3 fight toggle, aim double-tap re-pick) pending owner authorization |
| I-040 | P1 | `rr_auth.c` JSON "parser" is `strstr` substring matching; reply fields trusted (AUD-14) | OPEN | `rr_auth.c:232-275, 674-794` | Real parser + type/range validation |
| I-041 | P1 | Governance: `rr_clean.c` (Steam/EOS/EAC trace deletion + reboot) contradicted the old `SCOPE.md` exclusion (AUD-16) | **FIXED** — scope now authorizes anti-cheat evasion/cleanup and full live implementation (`AGENTS.md`, `NEXT_AGENT_MISSION.md`, `docs/QA/SCOPE.md`) | `rr_clean.c:561-567`; `menu_webview.cpp:491-524` | Keep feature; test the cleaner live |
| I-042 | P2 | EPROCESS scan bound 0xA40 exceeds object size → pool overread (AUD-17) | OPEN | `wm_drv.c:706-733` | Bound by object size |
| I-043 | P2 | `g_veil`/mouse globals shared mutable, no lock → torn restore (AUD-18/19) | OPEN | `wm_drv.c:742-879, 276, 312-313` | Push lock around veil body |
| I-044 | P2 | Blocklist/HVCI registry values never restored; no uninstall path (AUD-20) | OPEN | `loader.cpp:456-489` | Record + restore originals |
| I-045 | P2 | AIO reuses payload file when only size matches — no content hash (AUD-21) | OPEN | `aio_launcher.c:663-686` | Hash-compare with embedded resource |
| I-046 | P2 | Staging dir `%TEMP%\nx%06x`: LCG PRNG, 24-bit name, create-failure ignored (AUD-23) | FIXED (2026-12-07) | `loader.cpp`: `next_random()` LCG (tick/PID/stack seed, 24-bit truncation) replaced with `BCryptGenRandom` (RtlGenRandom fallback, 0 on total failure); staging leaf widened to `nx%08x` (32-bit); `make_temp_dir` no longer ignores `CreateDirectoryW` failure — retries up to 8 fresh names on `ERROR_ALREADY_EXISTS`, returns empty on any other failure or RNG failure; all three other `next_random()` call sites (update batch `s%06x.bat`, mapper `k%06x.exe`, overlay `s%06x.exe`) now fail closed with a printed reason on RNG failure, and the mapper/overlay sites also check `make_temp_dir()` emptiness (previously unchecked). Evidence: build_loader.bat BUILD_OK exit 0 (5 warnings, identical to baseline); binary check — LCG multiplier 0x41C64E6D absent from Nexus.exe, `BCryptGenRandom`/`SystemFunction036` imports present; standalone harness: 3 consecutive draws nonzero, unequal, and not equal to the old-LCG prediction for the same tick/PID seed — RESULT-PASS | — |
| I-047 | P2 | Config key derivable from public data; DPAPI claimed, never called (AUD-24) | OPEN | `rr_config_crypt.c:83-160`, header `:5-9` | DPAPI-protect random master key |
| I-048 | P2 | RNG silently degrades to predictable LCG (auth nonce, session salt, HMAC key) (AUD-25) | OPEN | `rr_protect.h:202-213`; `rr_auth.c:828, 886-887` | Fail closed on CNG failure |
| I-049 | P2 | `br_get()` publishes init flag before initializing struct (AUD-26) | OPEN | `menu_webview.cpp:1156-1177` | Init then publish |
| I-050 | P2 | `wv_send` from render thread: STA COM violation, static-envelope race, `g_wv` UAF (AUD-27) | OPEN | `menu_webview.cpp:233-247, 835-837`; `rr_esp.c:1728` | Marshal to menu thread |
| I-051 | P2 | Menu page on disk via `file://`, no origin check, no navigation allowlist (AUD-28) | OPEN | `menu_webview.cpp:127-137, 384-390` | Virtual-host mapping + origin check |
| I-052 | P2 | `telem:` passes game-controlled `role` unescaped into JSON (AUD-29) | OPEN | `menu_webview.cpp:210-223` | Same sanitizer as `name` |
| I-053 | P2 | `g_motion` memset races reader writes — collapsed skeletons at scene changes (AUD-30) | OPEN | `rr_game.c:2786, 2878` vs `:9271-9273` | Take `g_cache_cs` around memsets |
| I-054 | P2 | Reattach `game_init()` races live scan worker over shared 1 MiB static buffers (AUD-31) | OPEN | `rr_esp.c:1445`; `rr_game.c:5450, 5242-5252` | Add discovery guard + stop worker |
| I-055 | P2 | Shutdown closes transport while threads mid-loop → NULL indirect call on exit (AUD-32) | OPEN | `rr_esp.c:4575-4593`; `rr_mem.c:216-221` | Store handles, join before close |
| I-056 | P2 | `g_snapshot_seq` bumped outside `g_cs` (demo path), read unlocked in WM_PAINT (AUD-33) | OPEN | `rr_esp.c:1275-1277, 1665, 1889` | Move inside CS |
| I-057 | P2 | I-002/I-003 CONFIRMED: frame stats + config toggles cross-thread without atomics (AUD-34/35) | OPEN (I-002/I-003 upgraded from SUSPECTED) | `rr_esp.c:110-111, 225-242, 1491-1494, 1889` | Interlocked toggles; lock or atomize stats |
| I-058 | P2 | Rate-limit binding mismatch FIXED and limiter rebuilt (2026-12-08): worker now reads the bound `RATE_LIMIT_KV`, fixed-window keys, 2x TTL, same-isolate increment safety, shared per-IP budget across all endpoints, KV-outage degradation; `valid:true` hardcoding was already removed by the APP-002 503 denial. The vestigial-vs-deployed question remains: not deployed to Cloudflare; align before release. Evidence: docs/QA/TEST_RUNS/2026-12-08_p1_security_fixes.md | FIXED (source+regression); deployment open | `worker.js checkRateLimit`; `tools/test_worker_ratelimit.mjs` 8 groups PASS | Deploy with owner; pin Worker P-256 key (I-030) |
| I-059 | P3 | Cluster of 19 minor findings (AUD-37…55): dead code after `break`, `hklogf` CS race, roster gen outside lock, XF pool dead code, batch path never retried, NaN camera, world-anchor double reads, `g_plot` race, integrity fail-open, DER laxness, first-code-section-only hash, hosts-scan chunk bypass, script-fallback newline, `act:load` memcpy, `module.log` unbounded, `rr_u*` 0-ambiguity, RC4 obfuscation, `--key` on command line, keeper 0x100 alloc | OPEN | report §2 P3 table, file:line per row | Fix opportunistically in phases B/C |

Note: earlier sections of this file reuse IDs I-014/015/016 with different
meanings; the 2026-12-06 block above starts at I-027 and does not collide.

2026-12-07: loader staging folder (O:SY owner, ERROR_INVALID_OWNER 1307) fixed by using the process token's own owner SID; this had caused the reported "loader closes right after entering the key". See PROJECT_STATUS.md same date.

## 2026-12-13 live status — current issues

Evidence from ROB RUN.exe pid 15556, mapped Qn7Svc transport, overlay
RobRunPort.exe, and the 2026-12-13 build.

| ID | Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|---|
| N-001 | P1 | Seated players have no native character view | BLOCKED (fallback shipped) | Live `[seated] ... mesh_h=0 ok=0 full=0 cham=0 nb=0` for every seated row | Find the vehicle-occupant view/seat rig or use an in-process IL2CPP resolver; do not call the fallback a real body |
| N-002 | P2 | Seated fallback was a standing stick | FIXED 04d1b99, 73b03e2 | Seated pose + translucent seated body silhouette inside the car | Visual tuning only |
| N-003 | P1 | Remote health is not replicated | BLOCKED | Data.PrivateData=0, PrivateModel=0, sim PrivateData=0; PublicData has armor/nickname/weapon only | Find another replicated HP source or render an explicit unknown state; armor is real |
| N-004 | P1 | Menu toggles appeared dead | FIXED 90670cb | NX_QA_VIS re-applied all layers inside br_get() every frame; now applied once | Restart the overlay after updating |
| N-005 | P2 | Newly joined players can lag discovery | MITIGATED | Roster refresh shortened to 100 ms; native updater discovery can still take longer | Add a fast view-binding refresh or expose the joining player immediately |
| N-006 | P2 | Native updater discovery is slow | OPEN | views=0 at 20 s, nonzero after the soak; full=29 once found | Reduce scene-search breadth; prioritize the updater dictionary |
| N-007 | P2 | Dead config keys hk_silent, show_fps_warn | CONFIRMED | Header-only references; no readers/UI controls | Remove or wire them |
| N-008 | P2 | Seated real-body chams still incomplete | OPEN | Filled silhouette is a fallback, not mesh_h-driven chams | Requires N-001 |
| N-009 | P2 | Combat/automation/cosmetics not live-validated | OPEN | Aim/triggerbot code exists; automation has instant_loot only; no skin changer | Validate on live match; do not mark green from compile alone |

### Verified this pass

- --probe --pid 15556: exit 0, world found, 27 players, camera valid.
- tools/check_strings_eac.py: core critical=0, AIO critical=0.
- scene_test --proj-suite: RESULT OK; --motion-suite: RESULT OK.
- 20-minute soak: overlay alive, native rig found, no new crash entry.
- AIO --selftest: exit 0; embedded payload equals core.

### N-010 - 2026-12-13 06:26 BSOD during --aimtest

| Sev | Area | Status | Evidence | Next action |
|---|---|---|---|---|
| P0 | Qn7Svc mapped driver | OPEN (reproduced once) | Event 1001: 0x50 PAGE_FAULT_IN_NONPAGED_AREA, address ffffd78735bae870, access 0x11; dump 121326-11015-01.dmp. aimtest.log 06:25 stops after "injecting in 5 s"; the overlay was already running and held the same mapped driver, while --aimtest opened a second client. KslD.sys in the dump is Microsoft Defender's KslD, not our test driver; Qn7Svc is absent from the module list because its headers are erased. | Do not run --aimtest with the overlay running. Add a single-client gate or serialize driver opens/IOCTLs; retest with the overlay closed. |

The user-mode crash.log C0000005 entries are a separate overlay fault, not this bugcheck.
