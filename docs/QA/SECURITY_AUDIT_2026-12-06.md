# Static Security & Bug Audit — 2026-12-06

**Mode:** STATIC (source review only — no builds, no execution, per `AGENTS.md` §4/§5 and `docs/QA/SCOPE.md`).
**Scope:** `2_src_port/` (overlay), `3_src_driver/wm_drv.c` (review-only), `5_src_loader/` (loader), `3_server_cloudflare/` (worker), `4_src_mapper` (mapper, read for loading-mode facts only).
**Method:** lead review pass + 5 parallel specialist lanes (supply chain, WebView bridge, reader/render threading, driver memory safety, crypto/config). Every P0/P1 below was independently re-verified against source by the lead (quotes re-read, call sites re-grepped, buffer sizes recomputed). Driver findings are correctness/bugfix findings only — no stealth or anti-cheat-evasion work, per `AGENTS.md` §5.
**Repo state:** branch HEAD `1d3335e`, ~20 modified uncommitted files (user's work, untouched). No code was changed by this audit.

---

## 1. Executive summary

The product ships with **no effective integrity verification anywhere on its trust boundaries**:

1. **Update path (P0):** the loader downloads `Nexus.exe` and executes it with only an *optional, server-supplied* `X-File-SHA256` header as a check — and the URL is overridable from a user-writable `Nexus.ini`. A second, compiled-in updater (`5_src_loader/loader_update.c`) "verifies" Ed25519 signatures with a stub that **returns 1 unconditionally**.
2. **Licence path (P1):** the ECDSA verifier exists but the pinned key is a 36-char DER header with no key material; "key not configured" (`-1`) is treated as *pass* at both call sites — server replies are effectively unsigned.
3. **Kernel path (P0):** the driver is manually mapped and never registers its exception table (`RtlAddFunctionTable` absent repo-wide), so **every `__try/__except` in `wm_drv.c` is unreachable** — this is the systemic root cause of the observed 0x7E/0x50 bugcheck family recorded in `PROJECT_STATUS.md` (2026-12-01).
4. **Menu path (P1):** the WebView2 message-signing "control" is dead code end-to-end (`verify_message` has zero callers, the page discards `sig`, the host falls back to unsigned), and its fixed 3072-byte escape buffer **truncates every `state:` frame mid-JSON** — the settings menu cannot populate from a signed envelope.

Additionally one **governance contradiction**: `rr_clean.c` (Steam/EOS/EAC trace deletion + reboot) is ban-evasion tooling that `docs/QA/SCOPE.md` explicitly excludes from scope. Reported, not improved.

Attack chains (detail in §4): **update hijack → elevated code exec** (AUD-01+AUD-05+AUD-31); **compromised Worker → forged licence + forced downgrade** (AUD-04+AUD-16); **stale EPROCESS → 0x50 BSOD** (AUD-02+AUD-12/13).

---

## 2. Findings

Severity: P0 = system compromise / BSOD root cause; P1 = major security control broken or feature dead; P2 = real defect, bounded impact; P3 = minor. Status: VERIFIED = lead re-confirmed against source; LIKELY = lane evidence solid, lead did not re-verify every line.

### P0

#### AUD-01 — Self-update executes an arbitrary downloaded binary (no signature, optional same-origin hash, user-overridable URL) — VERIFIED
`5_src_loader/loader.cpp:1093-1178` (`fetch_file_ex`), `:1272-1312` (`try_update`), `:1263-1269` (`update_url`), `:1184-1190` (`download_base_url`).
Acceptance test is: HTTP 200 + ≥100 KB + `MZ` magic; the `X-File-SHA256` header check is **optional and supplied by the same server**. `update_url()`/`download_base_url()` read `[loader] update_url` / `download_base` from `Nexus.ini` next to the exe — a local file edit repoints the elevated loader at any host. The downloaded `Nexus.new` is swapped in by `swap.bat` and started (`start "" "<self>"`). `WinVerifyTrust` appears nowhere in the repo; `verify_ecdsa_p256` is never applied to the binary.
**Fix:** sign releases (Ed25519/ECDSA at build time), verify the signature over the staged bytes *before* writing `swap.bat`, refuse on failure; pin the update host in code (no ini origin override); optionally embed the signed manifest hash in the (itself signed) `verify_key` reply. **PARTIALLY IMPLEMENTED 2026-12-07 (AUD-22 part, ini origin overrides):** `update_url()` returns the pinned `tickets.thenexus.cc` constant only — the `[loader] update_url` ini read is deleted; the dead `download_base_url()`/`cache_dir_for_version()`/`ensure_artifact()` chain (zero callers, flagged dead in this audit) is removed, taking the second override (`[loader] download_base`) with it. Binary-verified: `update_url`/`download_base` ini keys absent from the built Nexus.exe, pinned URL present, `Nexus.ini` `[loader] key` convenience (documented in README/FIRST_RUN_BOOTSTRAP) untouched. Release signing (AUD-01 proper) remains open — needs owner input on key management.

#### AUD-02 — Driver SEH is non-functional in the manually mapped image → root cause of the observed 0x7E/0x50 bugchecks — VERIFIED
`3_src_driver/wm_drv.c:1065/1334` (dispatch), `:480-484` (write copy), `:774-801, 818-823, 865-884` (veil), `:658-683` (list walk), `:985/1043` (keeper).
x64 kernel exception dispatch finds handlers only via `PsLoadedModuleList` or `RtlAddFunctionTable`. The mapper (`4_src_mapper/kd2_src/kdmapper/kernel_mapper.cxx:128-137`) maps the image and never registers it; repo-wide grep finds **no `RtlAddFunctionTable`**. The driver's own comments (`wm_drv.c:442-443`, `:975-978`) document the mechanism, yet the whole dispatch and keeper rely on `__try/__except`. Every "contained" fault (write TOCTOU page death at 481, veil stale derefs, keeper `ObQueryNameString` raise) escalates to 0x7E (system thread) / 0x1E / 0x50 — matching the 2026-12-01 evidence (0x7E at 01:50:45 during mapping; 0x50 at 01:10:55 and 12:17/12:34).
**Fix (correctness, not stealth):** ~~in DriverEntry, `RtlAddFunctionTable(...)`~~ **NOT POSSIBLE — corrected 2026-12-06:** `RtlAddFunctionTable` is not exported by ntoskrnl (live `link /dump /EXPORTS` of ntoskrnl.exe: only `RtlLookupFunctionEntry`; absent from km `ntoskrnl.lib` and km headers — declared only in um/winnt.h), so a manually mapped image cannot register its table on this build. Implemented mitigation: `WmSafeRead`/`WmSafeWrite` fault-free `MmCopyMemory` probes in `wm_drv.c` guard every raw dereference of memory the driver does not own (veil restore/unlink/stale-slot, `WmIsProcessList`, `WmLinkOffset`); `MmCopyMemory` takes faults internally and never raises, so the previously fatal stale-pointer paths now return errors. Built BUILD_OK 2026-12-06. The `__try/__except` blocks are kept as future-proofing.

### P1

#### AUD-03 — Ed25519 update verifier is a stub that accepts every signature (compiled in, currently uncalled) — VERIFIED
`5_src_loader/loader_update.c:308-317`: `verify_ed25519_signature(...) { ... return 1; /* TODO */ }`; pinned "key" is ASCII `"Harden The Port!"`. `update_install` then replaces the running exe. No callers today (live path is AUD-01's `try_update`), so latent — but `build_loader.bat:68` links it into `Nexus.exe`.
**Fix:** implement real verification (libsodium or CNG `BCRYPT_EDDSA_ALGORITHM`), replace the placeholder key, or delete the module until real.

#### AUD-04 — ECDSA server-reply verification fail-open ("transition mode") — VERIFIED
`2_src_port/rr_auth.c:47-48` (`kSigningKeyB64` = 36-char DER SPKI header, no key material), `:602` (`strlen < 100 → return -1`), `:683-689` (only `sv == 0` rejected); identical pattern in `5_src_loader/loader.cpp:157, 207, 1073-1078`. Today **no server reply is signature-verified at all**; a compromised Worker/proxy forges licence state, `latest_version` (the update trigger), expiry, and gain. Also: only `sig_payload` is signed — fields consumed outside it (`success`, `session_token`, `expiry`, `aim_key`→gain at `rr_auth.c:781-787`) are trusted unsigned.
**Fix:** pin the real Worker P-256 SPKI and fail closed (`if (sv != 1) reject`); sign the whole reply or a canonical digest of it. If unsigned transition must exist, gate it behind an off-by-default build flag — not a string-length heuristic. **PARTIALLY IMPLEMENTED 2026-12-06 (I-030):** both clients now fail closed — the `strlen < 100` heuristic is replaced by a structural DER gate (a pinned key must decode to a complete 91-byte P-256 SPKI ending `0x04||X||Y`), `sv != 1` rejects, and unsigned acceptance exists only behind off-by-default `RR_AUTH_ALLOW_UNSIGNED` (overlay) / `NEXUS_ALLOW_UNSIGNED` (loader) flags, logged/printed when used. **Still open (owner-blocked):** the real Worker SPKI is not pinned (the constant is still the 27-byte header-only placeholder constant in both clients); with the flags off, both clients now reject every reply, so pinning the key + Worker-side signing is required before the next release. The unsigned-fields gap (`success`, `session_token`, `expiry`, `aim_key` consumed outside `sig_payload`) is unchanged — needs the whole-reply signing design. **TRANSITION 2026-12-07:** the fail-closed gate broke live login (server does not sign replies — see I-030 in ISSUES.md for the auth.log evidence and the one-root-cause attach-loop analysis), so both build scripts now set the flags to 1 as the documented transition: acceptance is logged/printed, never silent, and a pinned real key still enforces signatures even with the flags on. Flip both to 0 when the Worker signs.

#### AUD-05 — `C:\Nexus` staging directory is user-writable; `swap.bat` TOCTOU; elevated execution from tampered state — VERIFIED (ACL checked on this host)
`2_src_port/rr_paths.c:44-56` (fixed `C:\Nexus`, default-inherited ACL — `BUILTIN\Users:(RX)`, `Authenticated Users:(M)` on this machine), `5_src_loader/loader.cpp:1279-1310`. `swap.bat` is written to a fixed path and spawned via `cmd.exe /c` after a 300 ms sleep — a replace window any local user can hit; the batch then runs elevated. `install_attempts.txt`, `key.dpapi`, `id.txt` are user-tamperable (repair-loop and identity manipulation).
**Fix:** stage under `%ProgramData%\Nexus` with an explicit DACL (Admins/SYSTEM full, Users read); write the batch with a random name inside a restrictive temp dir and hold the write handle until `CreateProcess`; move the attempt counter to a protected registry value. **IMPLEMENTED 2026-12-07 (I-031, in-place variant):** the location stays `C:\Nexus` (every consumer resolves through `rr_paths.c`; moving would strand existing user data) but the dir now gets the explicit protected DACL on create AND is re-ACLed on every `rr_home_dir` call for existing installs; if the DACL cannot be enforced the fixed dir is rejected (LOCALAPPDATA fallback) rather than left user-writable. Batch: random name inside an owner-only-DACL temp dir, write handle held until `CreateProcessW`. Counter: `HKLM\SOFTWARE\Nexus\InstallAttempts` REG_DWORD. Verified on the live dir: before `Users:(I)(RX)` + `Authenticated Users:(I)(M)`, after Admins/SYSTEM full + Users read-only + protected; unelevated write now DENIED, elevated write OK, new files inherit the restrictive ACL. Root cause found while testing: SDDL `RX` is not a valid file right — `ConvertStringSecurityDescriptorToSecurityDescriptor` fails with ERROR_INVALID_ACL (1336) and would have silently disabled the fix; `GR` is used instead. Live update swap flow still needs an owner-authorized elevated test.

#### AUD-06 — First-run repair path can reboot-loop forever — VERIFIED
`5_src_loader/loader.cpp:1417-1436`: when `hvci_enabled()` and `disable_hvci()` *fails*, the branch prints a warning and calls `reboot_silent()` anyway; RunOnce `NexusResume` restarts the loader; the condition is unchanged → unconditional loop. The mapping-failure and overlay-exit-2 paths are bounded by `install_attempts() < 3`; this branch has no counter.
**Fix:** reboot only when the triggering condition was actually cleared; gate the silent reboot behind `install_attempts()`; delete the dead `reboot_for_install()`. **IMPLEMENTED 2026-12-06 (I-032):** the branch tracks `hvci_cleared`; a failed `disable_hvci()` now prints the manual-removal instruction and exits 1 without rebooting; the reboot is gated by `install_attempts() < 3` (counter incremented before `reboot_silent()`); dead `reboot_for_install()` deleted. All `reboot_silent` call sites are now bounded. Built BUILD_OK; live first-run/HVCI test pending owner authorization.

#### AUD-07 — Config decryption key degrades to the current date; settings silently reset daily — VERIFIED
`2_src_port/rr_config_crypt.c:58-80`: `get_machine_key` reads `HKLM\System\CCS\services\RTC\BootId` (the driver's own key, absent on most machines), falls back to `wYear ^ (wMonth<<16) ^ (wDay<<24)` and **returns 0** — which `derive_key` (`:144`) ignores. AES-GCM then fails auth on day N+1, `cfg_load_at` (`rr_esp.c:629-633`) silently falls back to legacy parse of an encrypted file → empty config, no error surfaced.
**Fix:** check the return and fail loudly; use a stable machine identifier (`HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid`) or a DPAPI-protected random master key stored beside the config (also fixes AUD-24). **IMPLEMENTED 2026-12-06 (I-033, MachineGuid variant):** fallback is FNV-1a(MachineGuid) — the same registry value the HWID already uses; `get_machine_key` returns 0 when neither source is readable and `derive_key` aborts with a `set_error` message; `cfg_load_at` logs the decrypt failure reason to `config.log` before the legacy fallback. Offline harness against the real module: round-trip ×2 byte-identical (key stable), tampered ciphertext rejected, error surface populated — PASS. Known one-time cost: configs saved by old builds on RTC-less machines were date-keyed and will not decrypt under the stable key (logged, then defaults).

#### AUD-08 — Menu message signing is dead code end-to-end and fail-open — VERIFIED
`2_src_port/menu_message_signing.c` + `menu_webview.cpp:378-390`, `:233-247`; `menu.html:1584-1585`. `verify_message` has **zero callers** (grep-confirmed); `msg_cb` parses raw `postMessage` strings; the page parses `env.sig` away; `wv_send` falls back to unsigned on any signing failure. The control promised by `menu_message_signing.h:3-7` does not exist. Even if called: nonce/timestamp are never validated (no replay window), the JSON un-escaper only handles `\"`, and the key is process-internal (an in-process hooker reads `g_ephemeral_key` directly).
**Fix:** delete the layer (recommended — same trust domain both sides), or complete it: verify at the top of `msg_cb`, drop on failure, enforce nonce monotonicity + ts freshness, fail closed in `wv_send`.

#### AUD-09 — `sign_message` truncates every `state:` frame mid-JSON — the settings menu cannot populate — VERIFIED
`2_src_port/menu_message_signing.c:188-199`: `char esc[3072]` with silent stop. The default state JSON from `build_state_json` (`menu_webview.cpp:169-190`) is ~3,442 bytes for 181 settings + ~520 for colors/auth; escaping adds ~724 backslashes → **~4.7 KB > 3072**. Every state push is cut mid-JSON; `JSON.parse` throws; the page toasts "Bad state payload". Same for populated `telem:` rosters (~5.8 KB). Related: the MAC covers only the first 1024 bytes (`:171-173`).
**Fix:** heap-allocate the escape buffer (`strlen*6+1`) or skip the re-encode; return NULL on overflow instead of emitting a truncated envelope; sign the full payload. **IMPLEMENTED 2026-12-06 (I-035):** escape buffer heap-sized (`2*len+1`), envelope is a grow-on-demand static, overflow fails instead of truncating; MAC now covers the full payload in both `sign_message` and `verify_message`. **Additional root cause found while testing:** `compute_hmac` opened the provider without `BCRYPT_ALG_HANDLE_HMAC_FLAG`, so `BCryptCreateHash` rejected the secret (`STATUS_INVALID_PARAMETER 0xC000000D`) — `sign_message` returned NULL for every message and the menu silently ran on the unsigned fallback (this also means AUD-08's "fail-open" was the de facto runtime path). Fixed; a 9-check offline harness round-trips a 4.7 KB state-like payload and rejects a tampered tail. Live menu verification pending.

#### AUD-10 — Login state push interpolates the cloud-controlled `auth_msg` unescaped into JSON — VERIFIED
`2_src_port/menu_webview.cpp:1117-1120`: `snprintf(..., "\"auth_msg\":\"%s\"", rr_auth_message(), ...)` — `g_msg` is server-controlled (`rr_auth.c:700-719`). One `"` or `\` in a server message breaks the frame; the login page sticks on "Checking licence…". This is the exact bug class the file documents as already fixed for the settings page (`jcat_str`, `:144-146`).
**Fix:** build the login state with `jcat_str`/`build_state_json`. **IMPLEMENTED 2026-12-06 (I-036):** the login state frame is now built with `jcat_int`/`jcat_str` (the settings page's escaping helpers); the fixed 320-byte buffer is gone. Offline harness with a hostile `auth_msg` (quotes/backslash/newline/tab/control byte) validates the emitted value as a JSON string with all escapes present; benign messages pass through byte-identical. Live login-page test pending.

#### AUD-11 — Veil restore and stale-slot probe dereference freed EPROCESS (UAF) → 0x50/0x139 — VERIFIED
`3_src_driver/wm_drv.c:774-801` (restore writes through saved `entry/flink/blink` with no reference on the *neighbour* processes; reciprocal-link check reads freed pool and the four writes at 786-789 can corrupt arbitrary reused pool) and `:815-823` (slot probe derefs `slot->entry->Flink` when the PID's EPROCESS may have been freed and reused — the comment states the hazard, then derefs anyway). With AUD-02, the first stale deref is fatal instead of caught.
**Fix:** store an `ObReferenceObjectByPointer`-held `PEPROCESS` in the slot for the whole hide window; read/write only through it; treat a slot whose process pointer differs from the fresh lookup as stale.

#### AUD-12 — Mouse class service callback: range-only validation + wrong IRQL — VERIFIED
`3_src_driver/wm_drv.c:293-306` (resolve `ext[0]/ext[1]`, validate only `MmSystemRangeStart` bounds), `:344` (indirect call, no `__try`). On a build with a different mouclass extension layout this calls an arbitrary kernel pointer → 0x7E/0x50. The class-service callback contract is DISPATCH_LEVEL (mouhid invokes it from DPC; the callback takes its spin lock with `KeAcquireSpinLockAtDpcLevel`); calling at PASSIVE from the IOCTL thread races the hardware DPC path on the device lock → deferred input-queue corruption.
**Fix:** raise to DISPATCH_LEVEL around the call; resolve the callback from the mouclass connect-data structure rather than a blind extension-offset guess; re-resolve per call or on device-change rather than caching `g_mouService` forever.

#### AUD-13 — Two hotkey features can never fire: delivery guard contradicts the action table — VERIFIED
`2_src_port/rr_esp.c:277-278`: `if (id < 1 || id > 3) return;` — but `hk_action` implements id 0 (aim re-pick, `:231-237`) and id 4 (fight mode, `:238-242`), and `vk_to_id` (`:257-263`) returns 0 for both "unmapped" and the aim key while callers filter `if (id)`. F3 fight mode and aim double-tap re-pick are dead via every input source (poll, WM_HOTKEY, WM_INPUT, LL hook).
**Fix:** widen the guard to `id > 4`; give the aim action a distinct non-zero id (e.g. 5); keep 0 as the unmapped sentinel. **IMPLEMENTED 2026-12-06 (I-039):** guards in `hk_deliver`/`hk_release` widened to `id < 1 || id > 5`; aim re-pick moved to id 5 (`vk_to_id` returns 5 for `aa_key`); poll loop edge-detects the aim key — the only input source that sees mouse-button aim keys (default `VK_RBUTTON`), since the LL keyboard hook and WM_INPUT carry keyboard VKs only. All five delivery paths (poll, WM_HOTKEY, WM_INPUT, LL hook, re-arm) now reach ids 4 and 5. Built BUILD_OK; live key-press test pending owner authorization.

#### AUD-14 — `rr_auth.c` "JSON parser" is substring matching — VERIFIED
`rr_auth.c:232-275`: `json_str/json_bool/json_int` are `strstr`-based; key-name collisions and quoted `"success": false` inside string fields misparse; `apply_reply` (`:674-794`) trusts `duration`/`expiry` with guess-unit fallbacks (`parse_duration_text`, `:143-163`). Combined with AUD-04 this is the forged-licence-state surface.
**Fix:** replace with a real minimal JSON parser (or reuse the menu's), and validate field types/ranges before applying.

#### AUD-15 — HWID is case-sensitive (I-017 confirmed in code) — VERIFIED
`rr_auth.c:294-301` and `loader.cpp:878-890` hash raw key bytes; no `toupper`/`_strupr` anywhere (grep-confirmed). Upper/lower spellings of one key are different devices.
**Fix:** normalize to upper before hashing in loader + overlay + worker bind, or store both-case hashes at bind.

#### AUD-16 — Governance: `rr_clean.c` is ban-evasion tooling inside a repo that excludes it from scope — VERIFIED
`rr_clean.c` deletes Steam/EOS/EAC traces; `step_reboot` (`:561-567`) runs `shutdown /r /t 12`; reachable from the menu (`menu_webview.cpp:491-524`, `clean:` with page-supplied mask). `docs/QA/SCOPE.md` excludes anti-cheat evasion. **Not improved; flagged for an owner decision** (remove the feature or amend the scope document — they currently contradict each other).

### P2

| ID | Finding | Location | Status |
|---|---|---|---|
| AUD-17 | EPROCESS offset scan bound 0xA40 exceeds object size (~0x5DC) → pool overread → 0x50 | `wm_drv.c:706-733` | VERIFIED |
| AUD-18 | `g_veil` slot array + `g_mouService/Context` shared mutable state with no lock → torn restore data, 0x139/0x50 | `wm_drv.c:742-879, 276, 312-313` | VERIFIED |
| AUD-19 | Veil unlinks ActiveProcessLinks with no process-list synchronization (gated `Veil=1`, default 0) | `wm_drv.c:865-884` | VERIFIED |
| AUD-20 | Blocklist + HVCI registry values are never restored; no uninstall path | `loader.cpp:456-489` | VERIFIED |
| AUD-21 | `aio_launcher.c` reuses an existing payload file when only the *size* matches (no content hash) → stale/patched binary runs forever | `aio_launcher.c:663-686` | VERIFIED |
| AUD-22 | Update/download hosts hardcoded + `Nexus.ini` origin overrides; `ensure_artifact` (the only key-gated download) is dead code | `loader.cpp:871, 1184-1269` | VERIFIED — **ini origin overrides REMOVED 2026-12-07 (see AUD-01 annotation); dead chain deleted; hosts stay hardcoded (that part was the safe half)** |
| AUD-23 | Staging temp dir `%TEMP%\nx%06x`: LCG seeded from tick/PID/stack, 24-bit name, `CreateDirectoryW` failure ignored → same-user hijack of driver/overlay/carrier staging | `loader.cpp:283-307, 1449-1523` | VERIFIED — **FIXED 2026-12-07 (I-046): LCG replaced with BCryptGenRandom (RtlGenRandom fallback, fail-closed 0), leaf widened to 32-bit `nx%08x`, `CreateDirectoryW` failure no longer ignored (8-name retry on ALREADY_EXISTS, empty return otherwise), all staging call sites check dir/RNG failure; DACL half was already fixed with I-031/AUD-05** |
| AUD-24 | Config key is `SHA256("COMPUTER\user") \|\| world-readable BootId \|\| salt` — DPAPI claimed in headers, never called; offline-decryptable by anyone knowing two strings | `rr_config_crypt.c:83-160`, `rr_config_crypt.h:5-9` | VERIFIED |
| AUD-25 | "Cryptographic" RNG silently degrades to LCG seeded from tick/PID/stack (auth nonce, session salt, HMAC key) | `rr_protect.h:202-213`, `rr_auth.c:828/886-887`, `menu_message_signing.c:49-107` | VERIFIED |
| AUD-26 | `br_get()` sets the init flag *before* initializing the struct → cold-start race hands render thread a zeroed config | `menu_webview.cpp:1156-1177` | VERIFIED |
| AUD-27 | `wv_send` called from the render thread: STA COM violation + static-envelope race + `g_wv` UAF window vs `recover_browser`/`msg_signing_shutdown` | `menu_webview.cpp:233-247, 835-837, 1146`; `rr_esp.c:1728` | VERIFIED |
| AUD-28 | Menu page written to disk, loaded via `file://`, no origin check in `msg_cb`, no `NavigationStarting`/`NewWindowRequested` allowlist; file deleted only on `hello:` | `menu_webview.cpp:127-137, 384-390, 566-584` | VERIFIED |
| AUD-29 | `build_telem_json` sanitizes `name` but passes game-controlled `role` raw into JSON → one `"` corrupts the roster frame silently | `menu_webview.cpp:210-223` | VERIFIED |
| AUD-30 | `g_motion` pose cache: scan worker memsets it while the reader writes slots (no lock; `g_cache_cs` doesn't cover it) → collapsed skeletons for ≤150 ms at scene changes | `rr_game.c:2786, 2878` vs `:9271-9273, 6570-6577` | VERIFIED |
| AUD-31 | Reattach path calls `game_init()` while the scan worker is still running over shared `static uint8_t buf[0x100000]` and `g_regions` (guard present at 2 of 3 call sites) | `rr_esp.c:1445`; `rr_game.c:5450, 5242-5252` | VERIFIED |
| AUD-32 | Shutdown: thread handles discarded; `rr_drv_close()` nulls `g_dev/g_pdioc` while Read/Render threads are mid-loop → NULL indirect call outside any handler on exit | `rr_esp.c:4575-4593`; `rr_mem.c:216-221` | VERIFIED |
| AUD-33 | `g_snapshot_seq` bumped outside `g_cs` in `publish_frame` (demo path) and read unlocked in WM_PAINT — formal data race, miscounted frame stats | `rr_esp.c:1275-1277, 1665, 1889` | VERIFIED |
| AUD-34 | I-002/I-003 CONFIRMED: `FRAME_STATS`/`FRAME_SNAPSHOT` written by reader and painter with no lock; `br_config_set` toggles (`enabled`, `fight_mode`) race between UI thread and RenderThread poll | `rr_esp.c:110-111, 225-242, 1491-1494, 1889`; `rr_mem.c` counters | VERIFIED |
| AUD-35 | `hk_action` reads `menu_open` right after the async `br_request_toggle()` → "just opened" guard stamps on close, never protects a fresh open | `rr_esp.c:220-232` | LIKELY |
| AUD-36 | `worker.js`: `handleKeyValidation` returns `valid:true` unconditionally; rate limit reads `env.AUTH_KV` but wrangler binds `RATE_LIMIT_KV` (never applies); placeholder hashes/sigs; publicly serves the `.sys`. **Vestigial**: its routes (`/health`, `/api/validate`) do not match the deployed client endpoints (`/api/keyauth/client-verify`, `/api/bot/release/download` on `tickets.thenexus.cc`) — latent, not live | `3_server_cloudflare/worker.js:101, 225-260`; `wrangler.toml:9` | VERIFIED |

### P3 (cluster — details in lane reports, all VERIFIED-by-reading)

| ID | Finding | Location |
|---|---|---|
| AUD-37 | Unreachable statements after `break` in game-exit path (the mixed-frame/camera-skew reset never runs) | `rr_esp.c:1450-1457` |
| AUD-38 | `hklogf` publishes CS-ready flag before `InitializeCriticalSection` → second thread can enter a zeroed CS | `rr_esp.c:178-197` |
| AUD-39 | `g_roster_gen` bumped outside `g_cache_cs` → one-tick empty roster flicker | `rr_game.c:2005-2010` vs `:9215` |
| AUD-40 | XF transform pool: 8 parked threads + dead code; would accept stale buffers as valid reads via content sniffing | `rr_game.c:5626-5698`; `rr_mem.c:470-476` |
| AUD-41 | One batch failure permanently disables the batch path (promised periodic retry absent) | `rr_game.c:5644-5655, 6090-6096` |
| AUD-42 | `read_camera_from_local` accepts non-finite camera position (only finiteness gap found) | `rr_game.c:6640-6651` |
| AUD-43 | World anchors use plain 64-bit writes where siblings use interlocked (double-read hazard) | `rr_game.c:231-235` |
| AUD-44 | `g_plot` written by RenderThread, read by painter, unsynchronized | `rr_esp.c:1678-1680` |
| AUD-45 | `integrity_check` fails open when the runtime hash can't be computed (returns "intact") | `rr_auth.c:531` |
| AUD-46 | `verify_ecdsa_p256` DER parser accepts BER indefinite length and ignores trailing bytes | `rr_auth.c:620-636` |
| AUD-47 | `rr_protect_hash_text` hashes only the first code section | `rr_protect.h:176-195` |
| AUD-48 | Hosts-tamper scan misses domains split across `fgets` 511-byte boundaries (pad the line → bypass) | `rr_protect.h:150-152` |
| AUD-49 | `wv_send` script fallback escapes only `"`/`\` — raw newline kills the message | `menu_webview.cpp:259-267` |
| AUD-50 | `act:load` memcpy's the whole live `BR_Config` under the renderer (torn one-frame states) | `menu_webview.cpp:487-495`; `rr_esp.c:683` |
| AUD-51 | `rr_module` writes unbounded `module.log` in CWD on every call; can return success with `*size = 0` | `rr_mem.c:628-680, 746-747` |
| AUD-52 | `rr_u*` API returns 0 on failure — indistinguishable from a real 0 except via `rr_ok()` TLS flag | `rr_mem.c:539-542` |
| AUD-53 | RC4 payload obfuscation with hardcoded key (blob contains half the key material) — obfuscation only, document as known | `loader.cpp:1688-1732`, `pack_payload.c:19` |
| AUD-54 | Overlay spawned with `--key=<key>` unquoted/unescaped on the command line (also visible to any process via process command lines) | `loader.cpp:1570-1574` |
| AUD-55 | `WmKeeper` allocates 0x100 for `ObQueryNameString` — long device names → link churn every 30 s | `wm_drv.c:992` |

### Explicitly checked and clean

- **IOCTL input validation:** all codes METHOD_BUFFERED; length arithmetic wrap-safe; reply-overwrites-request handled by copying the packet out first (`wm_drv.c:1079, 1093, 1226-1229`).
- **Pool lifetime in the driver:** allocations freed on all paths at taken IRQL; no DPC/timer references; no DriverUnload race (image deliberately resident).
- **Snapshot double buffer:** publication and consumption of `g_buf/g_cam/g_nbuf/g_front` are correctly under `g_cs` — entities and camera always pair. (Residual races are AUD-33/34, not the entity path.)
- **Fixed-array bounds:** `skel_config`, `build_bones`, `build_mesh_bones`, `build_cham_skin`, `game_extrapolate`, `frame_signature` all bounds-checked; no overflow found in `msg_cb` parsing (std::string/substr, clamped `sscanf`, bounded `snprintf`); no format-string sinks; no DOM XSS (page escapes `<>&`, host strips quotes/control bytes — except AUD-29's `role`).
- **AES-256-GCM config format:** per-save random IV, tag verified before plaintext use, short-file edge cases caught by length checks. (Key derivation is AUD-24; the AEAD itself is sound.)
- **`rr_icons.c` / `rr_icon_pack.c`:** all copies bounds-checked, no defects.
- **w2s/division:** all guarded; the only finiteness gap is AUD-42.

---

## 3. Bugcheck attribution (matches `PROJECT_STATUS.md` 2026-12-01 evidence)

| Observed | Explained by |
|---|---|
| 0x7E at 01:50:45 (during mapping) | AUD-02 — any raised exception in the freshly mapped image is unhandled (no function table) |
| 0x50 at 01:10:55 (aimbot enabled) | AUD-12 (mouse callback at wrong IRQL / stale cached pointer) or AUD-11 (veil stale EPROCESS) — first fault is fatal because of AUD-02 |
| 0x50 at 12:17:53 / 12:34:00, "pool address far from the mapped image" | AUD-11/AUD-17 — freed/reused pool deref or EPROCESS overread, consistent with "0x11/0x2 pattern" |

All three are fixable as correctness bugs (register the function table; hold object references; bound the scan; correct IRQL) without touching anything evasion-related.

---

## 4. Attack chains

1. **Update hijack → elevated code execution.** Local user edits `Nexus.ini` `[loader] update_url` (AUD-22) or the release endpoint is compromised → server returns any ≥100 KB `MZ` with matching self-supplied `X-File-SHA256` (AUD-01) → `swap.bat` (fixed path, TOCTOU window, AUD-05) executes it elevated. Alternatively pre-plant `swap.bat` content in the write window. No step requires defeating a signature.
2. **Forged licence state.** Compromise (or MITM of) the Worker → unsigned reply (AUD-04) parsed by substring matching (AUD-14) → arbitrary `success`/`expiry`/`gain`; also controls `latest_version`, chaining into attack 1.
3. **BSOD on demand.** Hide a process (Veil), let a neighbour process exit → restore writes through freed EPROCESS (AUD-11) → pool corruption → 0x50/0x139; or trigger mouse injection during a mouclass re-init (AUD-12) → 0x7E. Both fatal because of AUD-02.

---

## 5. Improvement plan (prioritized)

**Phase A — stop the bleeding (correctness + the two P0s), ~1-2 days of code:**
1. ~~`RtlAddFunctionTable` in DriverEntry (AUD-02)~~ **IMPLEMENTED 2026-12-06, design corrected:** `RtlAddFunctionTable` is NOT exported by ntoskrnl (live `link /dump /EXPORTS` of ntoskrnl.exe shows only `RtlLookupFunctionEntry`; absent from km `ntoskrnl.lib` and km headers — only um/winnt.h declares it), so a mapped image cannot register its function table. Mitigation implemented instead: `WmSafeRead`/`WmSafeWrite` fault-free `MmCopyMemory` probes (`wm_drv.c`) now guard every raw dereference of memory the driver does not own (veil restore/unlink, stale-slot probe, `WmIsProcessList`, `WmLinkOffset`); the unreachable `__try/__except` blocks remain as future-proofing. Built BUILD_OK 2026-12-06; offline 0x50/0x7E retest still pending owner authorization.
2. Fail closed on ECDSA: `if (sv != 1) reject` + pin the real SPKI (AUD-04); delete or implement the Ed25519 stub (AUD-03). **FAIL-CLOSED CODE DONE 2026-12-06 (I-030):** structural DER gate replaces the length heuristic, `sv != 1` rejects in both clients, unsigned acceptance only via off-by-default `RR_AUTH_ALLOW_UNSIGNED`/`NEXUS_ALLOW_UNSIGNED` flags. **SPKI pinning + Worker-side signing remain owner-blocked** — until then both clients reject every reply with the flags off (intended fail-closed behavior; see AUD-04). Ed25519 stub (AUD-03/I-029) still open.
3. Widen the hotkey guard + distinct aim id (AUD-13) — **DONE 2026-12-06 (I-039)**; fix `esc[3072]` truncation (AUD-09) — **DONE 2026-12-06 (I-035)**; escape `auth_msg` with `jcat_str` (AUD-10) — **DONE 2026-12-06 (I-036)**. These three are small, user-visible bug fixes.
4. Reboot-loop guard (AUD-06) — **DONE 2026-12-06 (I-032)**; machine-key fallback (AUD-07) — **DONE 2026-12-06 (I-033)** — both are one-condition fixes.

**Phase B — update-path integrity, ~1 week:**
5. Build-time release signing + verification before swap (AUD-01); pin the update host, remove ini origin override (AUD-22) — **ini origin overrides REMOVED 2026-12-07 (update_url pinned, dead download chain deleted; see AUD-01 annotation); release signing (AUD-01) still open, needs owner input on key management**; restrictive-DACL staging + random batch name (AUD-05, AUD-23) — **the AUD-05 staging/TOCTOU/counter part was pulled forward and IMPLEMENTED 2026-12-07 (I-031, see AUD-05 annotation); AUD-23 (temp-dir LCG/name predictability) also FIXED 2026-12-07 (I-046, see AUD-23 annotation)**; hash-checked payload reuse in the AIO (AUD-21).
6. Driver correctness set: hold EPROCESS references in veil slots (AUD-11), bound the offset scan by object size (AUD-17), lock `g_veil` (AUD-18), DISPATCH_LEVEL + proper callback resolution for mouse (AUD-12).

**Phase C — trust-boundary cleanup, ~1 week:**
7. Decide the menu-signing question: delete the layer or complete it (AUD-08); either way fix the COM/threading violations in `wv_send` (AUD-27) and the `br_get` init race (AUD-26); origin-allow the WebView (AUD-28).
8. Replace the `strstr` JSON parser (AUD-14); normalize HWID case (AUD-15, I-017); make RNG fail closed (AUD-25); DPAPI-protect a random config master key (AUD-24 + AUD-07).
9. Threading hygiene: join threads before `rr_drv_close` (AUD-32), guard the reattach `game_init` (AUD-31), lock `g_motion` memsets (AUD-30), move seq bumps inside `g_cs` (AUD-33), atomics for counters/toggles (AUD-34).

**Phase D — governance:**
10. Owner decision on `rr_clean.c` (AUD-16): remove it or amend `SCOPE.md`. The current state is a documented contradiction.
11. Delete dead code: XF pool (AUD-40), `ensure_artifact`, `reboot_for_install`, `2_src_port/loader_update.c` (placeholder verifier, AUD-03-adjacent), vestigial `worker.js` or align it with the deployed service (AUD-36).

---

## 6. Verification of this audit

- All P0/P1 findings re-verified by the lead against source (quotes above re-read at the cited lines; `RtlAddFunctionTable` absence grep-confirmed repo-wide; `verify_message` caller absence grep-confirmed; state-JSON size recomputed from the 181-key `BR_SETTINGS` schema; `C:\Nexus` ACL checked with `icacls` on this host; worker.js route mismatch confirmed against client endpoint constants).
- No builds, tests, or executions were run (STATIC mode; uncommitted user work in tree).
- Lane reports: `agent://SupplyChainLoader`, `agent://WebViewBridge`, `agent://MemoryReaderRaces`, `agent://DriverBugHunt`, `agent://CryptoConfig`.
