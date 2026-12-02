# NEXUS NOIR V3 — Windows build, WebView2 QA and release preparation

**Date:** 2026-12-02
**Machine:** Windows 11 (10.0.26300), MSVC 19.52, WebView2 Runtime 158.0.4370.45
**Worktree:** `C:\Users\hgjk\Downloads\podkladka\v3-wt` (isolated from the main checkout)
**Branch:** `v3-validate`, based on PR #2 head
**SHA before:** `3ba15e8e26b41965381ca68d29cfa83528ba8050` (PR #2 head / `design/nexus-noir-v3-stable-track`)
**SHA after code fixes:** `1765717570b8fb12e2257eda5ebc7770c8f99379`
**SHA of this evidence commit:** see `git log -1` on the branch (parent `1765717`)

Nothing below is claimed from compilation alone. Every runtime line has a log,
JSON dump or screenshot under `docs/QA/V3_EVIDENCE/` and
`docs/QA/V3_SCREENSHOTS/`.

## 1. Build

```bat
cd 2_src_port
cmd /c build_port.bat
```

- exit code **0**, final line `BUILD_OK -> RobRunPort.exe (copied to ..\1_run)`
- warnings: `gpu.cpp(8) C4005` (macro redefinition), `rr_mem.c(458/479) C4267`
  — the three known warnings; **0 C4013**
- gate: `[10/10] render digest gate` PASS, goldens **0 mismatches**,
  suites `proj-test`, `proj-suite`, `pose-test`, `frame-test`,
  `motion-suite`, `ui-test` all PASS
- log: `docs/QA/V3_EVIDENCE/build_port.log`

The isolated worktree needed build-only support files that are not tracked:
`2_src_port/WebView2SDK`, `2_src_port/brand/*.ttf|png|ico`,
`2_src_port/stamp_hash.ps1`, `1_run/kd2.exe|driver.sys|RTCore64.sys|WebView2Loader.dll`,
`2_src_port/icons`. They were copied from the main checkout and are **not**
committed.

Static contract before and after the fixes:

```text
python tools/verify_nexus_v3.py
PASS ... (10 checks)
SOURCE CONTRACT OK: 151 keyed controls, 148 unique keys; 183885 HTML characters.
exit 0
```

## 2. Real WebView2 QA

Launched the actual host, no game and no driver mapping required:

```bat
RobRunPort.exe --menu --nohide
```

Test config in `C:\Nexus\Nexus.ini` during the runs:

```ini
[ui]
webview_debug=1
menu_v3=1
menu_v2=1
```

`webview_debug=1` adds `--remote-debugging-port=9333`, so the page was
inspected over CDP (DOM, input events, screenshots). The user's original
`Nexus.ini`, `CoreRR.cfg` and `key.dpapi` were backed up and restored after QA.

### 2.1 Sections and controls

Loaded page: `NEXUS NOIR V3 · Overlay`, window 600x840, bridge present,
0 console errors. Every section was opened and measured
(`V3_EVIDENCE/wv_sections.json`, `wv_audit2.json`):

| Section | `data-key` controls | clipped rows | horizontal overflow |
|---|---|---|---|
| Players | 37 | 0 | no |
| Labels | 30 | 0 | no |
| Loot | 19 | 0 | no |
| World | 14 | 0 | no |
| Aim | 38 | 0 | no |
| Radar | 6 | 0 | no |
| Colors | 0 (21 `data-color` swatches) | 0 | no |
| Environment | 0 (colour/graph controls) | 0 | no |
| RCS | 2 | 0 | no |
| Risky | 5 | 0 | no |
| **Total** | **151 (148 unique)** | **0** | **no** |

Control types: 109 checkboxes, 30 ranges, 12 cycle buttons; 21 colour inputs
in Colors, all 21 visible. The three duplicates are deliberate twins
(`aa_target_clan` ×2, `aa_target_police` ×2 in Aim, `radar_on` ×2 in Radar);
toggling one twin moved both (before `true/true` → click → `false/false`).

### 2.2 Settings commit and acknowledgements

Bridge traffic was recorded on the page (`V3_EVIDENCE/wv_interact.json`,
`wv_keys2.json`):

- toggle `master_look`: `ack:master_look:1:0:1` and a `state!` push followed;
  row class and checkbox updated; toggled back to the original value.
- duplicate `aa_target_clan` in Aim: `ack:aa_target_clan:1:0:3`, both twins
  updated.
- range `max_distance` 150 → 200: UI text became `200 m`, host replied
  `ack:max_distance:1:20000:5` (millimetres), restored to 150.
- cycle button `box_style`: `Frame only` → `Side brackets`, restored.
- colour `#112233`: host wrote `color0=17,34,51,0` to `CoreRR.cfg` after Save;
  restored to `51,102,153,0` and saved again (`wv_colorapply.json`).
- rapid toggles: 25 clicks at 30 ms on `master_look`; final state matched the
  parity expectation (false), 54 ack lines recorded across the listener
  duplications, **0 page errors**, no failure toast.

### 2.3 Save / Load / restart

- Save: `CoreRR.cfg` mtime changed 2026-12-01 12:15 → 2026-12-02 02:45 and
  `master_look` went `1 → 0`; toast `Settings saved`.
- Load: with disk `show_box=0` and UI `true`, after the 800 ms pending guard
  expired, Load applied `show_box=false`; toast `Settings loaded`
  (`wv_load3.json`).
- Master normalisation: a master key (`master_look`) is recomputed from its
  children on load (`rr_esp.c:cfg_normalize_masters`), which is why a
  `master_look=0` with `show_skeleton=1` still loads as on. Not a defect.
- Restart: saved `show_box=0`, closed the host, relaunched; the new page
  showed `show_box=false` from `CoreRR.cfg` (`wv_restart2.json`); restored to
  `true` and saved.

### 2.4 Keyboard, focus and hotkeys

- Tab order walked 18 controls (`master_player`, `master_look`, `fight_mode`,
  … `hide_local_vehicle`), focus ring `2px solid rgb(159,245,189)` on every
  focused control (`wv_keys2.json`).
- Space toggles the focused switch and produces the matching `ack`.
- Escape hides the menu window (verified with `IsWindowVisible`).
- **Defect found and fixed (B1):** in `--menu` mode `RegisterHotKey(NULL,…)`
  and the low-level hook post `WM_HOTKEY` / `WM_APP+2` with `hwnd == NULL`;
  the message loop only dispatched window messages, so the documented toggle
  was dead. After the fix in `rr_esp.c`: `key id=1 src=hotkey act`,
  `F1 menu=closed`, second press `F1 menu=open`.
- **Defect found and fixed (B2):** both menus displayed `F1` while the
  registered combination is `Ctrl+<key>`. Footers now read `Ctrl+F1`, the
  bind row reads `Open this menu (Ctrl + key)`.

### 2.5 Responsive layout and DPI

The host window is a fixed `WS_POPUP` at 600x840 with no `WM_SIZE` handler;
`SetWindowPos` changes the frame but WebView2 keeps its 600x840 bounds
(`wv_measure_*.json`, `wv_emul.json`). Responsive CSS was therefore verified
with CDP viewport emulation, not by resizing the host:

| Viewport | nav width | grid columns | overflow | clipped rows |
|---|---|---|---|---|
| 420x840 | 164 | 1 column (380px) | no | 0 |
| 980x900 | 206 | 1 column (706px) | no | 0 |
| 1440x900 | 206 | **2 columns (575.5px each)** | no | 0 |
| 600x840 @ dpr 1.25 | 164 | 1 column (396px) | no | 0 |
| 600x840 @ dpr 1.5 | 164 | 1 column (396px) | no | 0 |

Screenshots: `V3_SCREENSHOTS/emul_1440.png`, `emul_420.png`,
`emul_600_150.png`.

**Real 125 %/150 % DPI is BLOCKED in this session.** `GetDpiForSystem()` and
both monitors report 96 DPI; writing `PerMonitorSettings\DpiValue=2` plus a
`WM_SETTINGCHANGE` broadcast did not change monitor DPI without a sign-out
(value reverted to the original `-1`). The manifest declares
`PerMonitorV2`, and the emulated 1.25/1.5 renders show no clipping.

### 2.6 V2 fallback

`menu_v3=0`, `menu_v2=1`: title `V2 · Nexus — Overlay`, 151 keyed controls,
915 032 characters, no V3 marker, `ack:show_box:1:0:1` works, no console
errors (`wv_v2.json`, `V3_SCREENSHOTS/v2_fallback.png`). The V2 footer now
also reads `Ctrl+F1`.

### 2.7 Console

`build_loader.bat` in the same worktree: exit 0, `BUILD_OK`, `Nexus.exe`
8 111 616 bytes. Captured output (`V3_EVIDENCE/console_out.txt`) shows the
compact header and the unchanged stage vocabulary:

```text
  N E X U S  CONTROL CENTER
  ROB RUN desktop client   /   Build Dec  2 2026
  ──────────────────────────────────────────────────────────
  03:24:53 [ OK ]  key loaded from command line
  03:24:53 [ .. ]  checking the kernel transport
  03:24:53 [ OK ]  transport already loaded
  03:24:53 [ .. ]  signing in
  03:24:55 [FAIL]  HWID Mismatch: ...
```

Forced 84x30 resizing is gone (`con_init` no longer calls
`SetConsoleScreenBufferSize` / `SetConsoleWindowInfo`); the banner is 60
columns. The failure line is 83 characters and wraps in a narrow console — a
cosmetic point for the console phase, not a menu defect. This run used the real
host driver already mapped (`--drvcheck open=1`) and the key that is currently
bound to the QA VM, hence the expected seat mismatch.

## 3. Auth / security review (defensive, no production auth changes)

| ID | Severity | Status | Finding | Evidence |
|---|---|---|---|---|
| A-01 | **P0** | Confirmed | Server signatures are **not verified in production**: both client and loader pin only the 36-char P-256 SPKI prefix (`"MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE"`), so `verify_ecdsa_p256` returns `-1` ("not pinned") and the caller accepts the reply. The server also returns `sig` without `sig_payload`, so even a pinned key would fail closed until the Worker signs a canonical payload. | `2_src_port/rr_auth.c:43-45,498-501,575-592`; `5_src_loader/loader.cpp:129,179,1014-1018`; live `client-verify` JSON contains `sig` but no `sig_payload` |
| A-02 | **P0** | Confirmed | Self-update executes an unsigned download: `try_update` fetches `Nexus.new` over HTTPS and swaps/starts it with no Authenticode, hash or pinned-signature check. | `loader.cpp:try_update` (fetch → swap.bat → start) |
| A-03 | P1 | Confirmed (product design) | Fresh-PC bootstrap disables the vulnerable-driver blocklist and HVCI in HKLM and reboots automatically; no consent, no restore. Requires administrator (`app.manifest`). | `loader.cpp:disable_blocklist/disable_hvci/reboot_silent` |
| A-04 | P2 | Confirmed | Session model: 150 s token, re-issue every 45 s, skew from server `srv`, offline grace until `token_exp`; revocation is therefore effectively server-side and ≤45 s. Token and key are never printed (logs say `key=(set)`). | `rr_auth.c:auth_thread,rr_auth_live,verify_once` |
| A-05 | P2 | Suspected | Nonce is sent but server-side replay checking cannot be verified from the client; no staging test. | request body includes `nonce` |
| A-06 | P2 | Suspected | Malformed/truncated JSON degrades to "Invalid licence key" (fail closed) but there is no automated test for malformed JSON, HTTP 5xx, clock skew or revocation. | code reading |

Least-privilege recommendation: sign `driver.sys` (or ship a WHQL/test-signed
driver) so the blocklist/HVCI changes disappear; make menu-only mode run
without elevation; verify update artifacts with Authenticode or an Ed25519
manifest signed by a pinned key; pin the full SPKI and have the Worker send
`sig_payload` before any "protected" claim.

No keys were invented and no production auth semantics were changed.

## 4. Confirmed bugs and fixes

| ID | Status | Bug | Fix |
|---|---|---|---|
| B1 | **Fixed** `1765717` | `--menu` had no overlay window, so thread-level `WM_HOTKEY` / `WM_APP+2/3` were dropped by `DispatchMessage`; the documented menu toggle was dead (Escape still worked). | message loop delivers thread messages to `hk_deliver` / `hk_release` |
| B2 | **Fixed** `1765717` | Footer and bind label said `F1`, while registration is `Ctrl+F1`. | V2/V3 text corrected |
| B3 | Open (auth A-01) | Signature verification fail-open | pin full SPKI + Worker `sig_payload` |
| B4 | Open (auth A-02) | Unsigned self-update | signed manifest / Authenticode |
| B5 | Open (limitation) | Host window fixed 600x840, no `WM_SIZE`, so the V3 wide two-column layout is unreachable in the real app | add `WM_SIZE` + WebView2 bounds update, or document fixed portrait |
| B6 | Open (environment) | Real 125/150 % DPI needs a desktop session change | re-run on a 125/150 % session |

## 5. Regression results

- `build_port.bat`: exit 0, 10/10 digests, 0 golden mismatches, 0 C4013.
- `verify_nexus_v3.py`: 10/10 PASS after the text changes;
  151 controls / 148 unique.
- V2 fallback still loads, 151 controls, ack works.
- Duplicate twins stay synchronised; rapid toggles end on the expected state.
- Save/Load and restart persistence verified against the real `CoreRR.cfg`.
- Console loader rebuilds and starts; transport already loaded; stages printed.
- No `rr_game.c`, renderer, memory transport, driver or mapper code changed in
  this branch except the message-loop dispatch and HTML labels.

## 6. Motion and alignment

Measured in the owned synthetic harness (no UE arena exists in the tree, so
real ground truth is **BLOCKED**):

- `scene_test --frame-test` OK: generation mismatch, repeated, missing,
  reordered and camera-skew cases all detected as expected
  (`V3_EVIDENCE/frame_test.txt`).
- `scene_test --pose-test` OK: reuse window = tick period (clamped 2–64 ms),
  hold = 2/3 ticks (16–200/240 ms), clock guard 5/5, moving clock 0 reuse /
  100 fresh, redundant reads eliminated 85.6 % at a 50 ms tick, saving 49.9 %
  at 16 ms / 85.6 % at 50 ms (`pose_test.txt`).
- `scene_test --motion-suite` OK: stand 0, walk 0.0533, run 0.36, jump 0.1205,
  crouch 0.45, rotate 0.1667, teleport 30.0 (1 jump), pose_gap 3.9 (1 jump);
  `nan=0`, `max_body=0` (`motion_suite.txt`). The `max_bone` column is the
  per-tick body-position delta, not a bone metric; the `nan` column is the
  non-finite sample count.
- Draw-time extrapolation exists (`rr_game.c:game_extrapolate`, age clamp
  150 ms, 6 m shift guard) but has **no camera/entity ground truth**:
  whether it improves screen-space alignment during turns, sprints, vehicle
  acceleration or frame drops is **SUSPECTED, not proven**. A wide two-column
  screenshot cannot prove motion correctness.

Still open: synchronized camera/entity capture in an owned UE arena, per-frame
screen-space error, stale age, missed frames and discontinuities; compare
baseline vs extrapolation on the same dataset.

## 7. Exact next two tasks

1. Make the host window resizable (`WM_SIZE` → `put_Bounds`) and re-run the
   420/980/1440 layouts in the real WebView2 at 100 %, then repeat the same
   pass on a 125 % and 150 % desktop session (B5/B6).
2. Fix the auth release gates A-01/A-02: pin the full P-256 SPKI and have the
   Worker return a canonical `sig_payload` (verified against staging), then
   verify update artifacts with a pinned signature before execution.

## 8. Rollback

- Code fixes: `git revert 1765717` (message-loop dispatch + label text) and
  rebuild `build_port.bat`; or return to `3ba15e8`.
- Runtime selection: `menu_v3=0` (default) leaves V2; `menu_v2=0` selects V1.
- The user's `C:\Nexus\Nexus.ini`, `CoreRR.cfg` and `key.dpapi` were restored
  to their pre-QA contents after testing.
