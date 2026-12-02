# V4 Control Center — validation report

**Branch:** `v4-validate` (worktree `C:\Users\hgjk\Downloads\podkladka\v4-wt`)
**Base / before:** `b80dc2a`
**Commit:** the commit that adds this report (see `git log -1` in the worktree)
**Date:** 2026-12-02
**Scope:** V4 opt-in control center (`ui/control-center-v4/index.html`) in the
real WebView2 host, with V2/V1 fallback preserved. No production default was
changed: V4 loads only with `[ui] menu_v4=1` in `C:\Nexus\Nexus.ini`.

## Environment

| Item | Value |
|---|---|
| OS | Windows 11 build 10.0.26300 |
| Compiler | MSVC 19.52 (VS 18 Community) |
| WebView2 runtime | 158.0.4370.45 (host) |
| Host window | 600 × 840 client, one fixed window (`embedded menu`) |
| Headless browser | Chrome 150.0.7871.115 (CDP) |
| Overlay binary | `2_src_port/RobRunPort.exe` copied to `1_run/RobRunPort.exe` |

## Build

```
cd 2_src_port
python tools\build_v4.py            # embeds the six-key codec into menu_v4.html
cmd /c build_port.bat               # step 10 runs tools\verify_render.ps1
```

Result: `BUILD_OK -> RobRunPort.exe (copied to ..\1_run)`, exit code 0;
`[10/10] render digest gate` passed. Warnings: only the three accepted
pre-existing ones (`rr_mem.c:443/464` C4267, `gpu.cpp:8` C4005); 0 C4013.
Build log: `build_v4i.log` (kept in the build directory, not committed).

## Test results (run after the last edit)

| Suite | Command | Result |
|---|---|---|
| Codec / profile contract | `node tools/v4_codec_test.mjs` | **15/15 pass** — `docs/QA/V4_EVIDENCE/v4_codec_final.txt` |
| UI behaviour | `node tools/v4_ui_test.mjs` | **19/19 pass** — `docs/QA/V4_EVIDENCE/v4_ui_final.txt` |
| Real host readiness | `C:\Nexus\logs\wv2_error.log` | `embedded menu ready (0x00000000)`; no `wait for embedded menu` timeout |
| Host status/account | CDP against live host page | title `NEXUS / Control Center V4`, host badge `Host connected`, account `Not signed in.`, Auth `Idle`, Verified `No`, expiry `Unavailable`, connection `online`, version `1.0.0` |
| Host prefs | change density in host | `C:\Nexus\v4-prefs.json` = `{"accent":"ice","density":"comfortable","navigation":"rail","scale":100,"reducedMotion":false,"help":true}` |
| Native clipboard | click *Copy redacted logs* | toast `Redacted logs copied`; `Get-Clipboard` returned the redacted log lines; host event `Copied Redacted logs through the native host` |
| Native export | click *Export diagnostics* | host wrote `C:\Nexus\logs\v4-diagnostics-20261202-050520.txt` (308 bytes); event records the full path |
| V2 fallback | `[ui] menu_v4=0` | page title `V2 · Nexus — Overlay`, **151** `data-key` controls, no V4 hook; screenshot `screens/v2-fallback.png` |
| V1 fallback | `[ui] menu_v2=0` (unchanged host path) | not re-run in this unit; V2 binary selector was not modified |
| Real DPI | 125 % / 150 % desktop | **BLOCKED** — see residual risk R1 |

Headless viewport / DPI captures were produced by `tools/v4_ui_test.mjs`:

- `docs/QA/V4_EVIDENCE/screens/600-overview.png`
- `docs/QA/V4_EVIDENCE/screens/600-appearance.png`
- `docs/QA/V4_EVIDENCE/screens/600-profiles.png`
- `docs/QA/V4_EVIDENCE/screens/600-diagnostics.png`
- `docs/QA/V4_EVIDENCE/screens/600-account.png`
- `docs/QA/V4_EVIDENCE/screens/responsive-420.png`, `responsive-980.png`
- `docs/QA/V4_EVIDENCE/screens/dpi-1_25.png`, `dpi-1_5.png`
- `docs/QA/V4_EVIDENCE/screens/v2-fallback.png`

Real host captures (desktop `CopyFromScreen`, window rect 980,300,600,840):

- `docs/QA/V4_EVIDENCE/host/v4-host-final.png` — final build, appearance page
- `docs/QA/V4_EVIDENCE/host/v4-host-account.png` — Account & security page
- `docs/QA/V4_EVIDENCE/host/v4-host-diagnostics.png` — Diagnostics page
- `docs/QA/V4_EVIDENCE/host/v4-host-overview.png` — earlier overview capture

## What was verified in the real host

1. The page loads from the embedded resource and reports readiness through the
   legacy `hello:` message; the host clears its start-error overlay and shows
   the V4 window.
2. `v4:hello` and `v4:status` round-trips populate the connection badge.
3. `v4:prefs` writes only the six allowlisted appearance keys; the file above
   is the observed result after a real select change.
4. `v4:diag` appends redacted events to the host log.
5. `v4:clip` writes the supplied UTF-8 text to the Windows clipboard through
   the native host and acknowledges with `v4:clip:ok`; the page only shows
   "copied" after that acknowledgement (or a successful browser clipboard).
6. `v4:export` writes a timestamped diagnostics file under `C:\Nexus\logs` and
   returns the path; the page logs `Exported diagnostics to <path>`.
7. `v4:prefs`/`v4:diag` failures produce a page warning; no fake success.
8. V2 remains selectable and renders with its original 151 controls.

## Defects found during validation and fixed in this branch

| ID | Defect | Fix |
|---|---|---|
| V4-D1 | Copy buttons called a missing `copy()` helper (JS ReferenceError, no feedback) | added `copy()` with browser clipboard, native-host `v4:clip` handshake, and `execCommand` fallback |
| V4-D2 | V4 page never sent the legacy `hello:` message, so the host waited 15 s and painted "Nexus could not open WebView2" even though the page had loaded | page sends `hello:` on host init; host invalidates the window when a late hello clears the error |
| V4-D3 | Host status serializer emitted a leading comma when the host was absent (`{"t":...,",level":...}`), so the page rejected status JSON | serializer now emits separators only between fields |
| V4-D4 | "Verified session" compared the integer host enum to the string `"live"`, showing Verified without server confirmation | compare against `AUTH_LIVE`; only a `verified` flag from the host can show Verified |
| V4-D5 | Clipboard APIs are blocked on the WebView2 `file://` origin, so copy always failed | native host clipboard with acknowledgement (D1 implementation) |
| V4-D6 | Browser download export was silent/unreliable inside WebView2 | native `v4:export` file write with host path in the event log |

## Residual risks / not verified

- **R1 — real DPI:** 125 % and 150 % were verified only with headless device
  scale factors and host-side DPI emulation; the real host window is 600 × 840
  at 100 % effective scale. No real secondary monitor or 125/150 % session was
  exercised.
- **R2 — window resizing:** the host still creates a fixed 600 × 840 window and
  does not handle `WM_SIZE`; responsive layout is proven in headless viewports
  only. Resizing the host is not supported yet.
- **R3 — authenticated session:** the live host was started with `--menu` and
  no game/auth session; Auth stayed `Idle` and the account page correctly
  showed `Verified: No`. The "Verified" path needs a live signed-in session.
- **R4 — standalone export:** native export is verified in the host; a plain
  browser download fallback (no host) is not exercised.
- **R5 — opt-in stays opt-in:** `menu_v4` defaults off in the shipped
  configuration; V4 becomes active only when the owner sets `menu_v4=1`.
  `tools/build_v4.py` must be run before `build_port.bat` when the source page
  changes; `menu_v4.html` is a generated artifact and must be committed with
  the source.
- **R6 — profile import:** appearance code import creates a named profile and
  applies it; full companion-state import is intentionally not part of V4
  (host config writes remain out of scope).

## Rollback

- V4 → V2: set `[ui] menu_v4=0` (default) in `C:\Nexus\Nexus.ini`; no build
  change required. Verified.
- V2 → V1: set `menu_v2=0`; selector unchanged in this branch.
- No production settings, driver files, or default configuration were changed
  by this work.

## Next two tasks

1. Add `WM_SIZE` handling to the menu host and repeat the UI matrix at real
   125 % / 150 % desktop scaling (not emulation), capturing host window
   screenshots at each scale.
2. Run a live authenticated overlay session (game + signed-in host) and verify
   the Account page shows Verified only after server confirmation, including
   expired-licence and offline/error states.
