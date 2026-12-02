# Classic shell polish — QA and next design gate

Base: Classic commit 432c396. This is a CSS-only title/status bar polish; all existing HTML, JavaScript and native behavior are unchanged. The original logo and green brand are retained. The Windows build and screenshots have not been executed for this change.

## Shell acceptance

- Title bar: logo, brand, actual session and connection status, close button. No unrelated actions.
- Footer: compact status and existing shortcut hints, with truncation rather than overflow.
- No header or footer overlap at 420, 600 and 980 CSS pixels.
- Verify actual shipped WebView2 DPI at 100%, 125%, 150%; temporary test builds alone do not close the DPI issue.
- Verify contrast, keyboard focus, reduced-motion and animation cost. Keep existing fallback.
- Use a supported ordinary user-mode UI test host; no protected-game or privileged operations.

## Next design task: owned-game HUD editor

Develop the layout editor in a separate authorized game-development project.
Use a compact category tab strip, left property inspector, right character preview, accessible color/size controls, drag labels with snap guides, reset layout, and undo/redo. The preview displays the owned project's own sample character and metadata, with explicit source status. Use the same design tokens as Classic and a 600px stacked/narrow layout. Do not connect it to the protected game's runtime or automation.

## Settings audit

Classify ordinary interface settings as invariant, user preference, advanced, duplicate, or unsupported. Never remove a control just because it was enabled in a screenshot. Confirm ownership, user override, persistence and compatibility before consolidating controls. Keep appearance sharing allowlisted and exclude credentials and game-control data.

## Release status

Do not claim stable on build success alone. Open issues from 432c396: shipped DPI, menu-only reopen and V1 scrolling at 150%. Record exact commands, screenshots, failures and rollback. No changes to renderer, targeting, input automation, game data, privileged code or auth.

## C02 — shell polish verification (PR #6 worktree)

**Base:** `432c396` · **PR head before this pass:** `b152cab` · **build:** `cd 2_src_port && cmd /c build_port.bat` → `BUILD_OK`, gate `10/10`, 0 C4013.
**Host:** Windows 11 10.0.26300, 2560×1440 at 125 %; WebView2 158; user-mode `--menu --nohide` only. No game, driver or privileged action.

### Changes made (C02)

- Removed the duplicated footer status: `#fdot`, `#game` ("Waiting for game"/"Attached") and
  the decorative `#preview` label. The header pill remains the single live player/game
  status (and is the only element JS updates for that state).
- Footer now keeps the existing shortcut hints at usable widths: all three at 600/480
  CSS px, only the first below 440 px. No wrap or horizontal page overflow.
- Removed the shipped host's pinned `--force-device-scale-factor=1`. The host now follows
  the real monitor DPI while keeping the existing 600×840 physical window. Hit tests were
  already forwarded as client fractions and remain correct at fractional DPR.
- Added an optional QA-only `NX_WEBVIEW_SCALE` environment override to exercise the same
  shipped binary at 100/150 % on a single-scale machine; unset means native DPI.
- Added a menu-only low-level keyboard hook for F1. Close now hides the window and F1
  reopens it; the overlay path is excluded to avoid a double toggle.

### Observed

| Check | Result | Evidence |
|---|---|---|
| Header/footer | 54/32 px at 600, 49/29 px at 420; no overlap | `docs/ui/evidence/classic-shell/shell_final_100.png`, `shell_layout_420.png`, `shell_layout_980.png` |
| 600 CSS / 100 % | shipped binary + `NX_WEBVIEW_SCALE=1.0`: 600×840 CSS, DPR 1, scroll 600/600, footer 3 hints | `shell_final_100.png` |
| Real 125 % | shipped binary, no override: 600×840 physical, 480×672 CSS, DPR 1.25, no overflow | `shell_final_125.png` |
| 150 % | shipped binary + `NX_WEBVIEW_SCALE=1.5`: 400×560 CSS, DPR 1.5, top rail 400/400, Settings icon fits | `shell_final_150.png` |
| Header/footer status | header shows session + live pill; footer shows only shortcuts | screenshots; DOM inventory |
| Contrast | subtitle 9.27, pill 9.91, footer 9.41, card title 11.60, help 7.53, active nav 10.04 | computed from live DOM |
| Keyboard focus | first stop close, then nav, then controls; 2 px focus ring on every stop | `shell_focus.png` |
| Tooltip | appears beside the rail icon, above content | `shell_tooltip.png` |
| F1 reopen | close → window `vis=False`; F1 → `vis=True`; log `menu key hook on` | observed with `findwin.ps1`; log tail |
| Appearance persistence | opacity 80 / scale 95 survived host restart; Reset restored 100/100 | observed via CDP |
| Reduced motion / animation | `data-motion=reduced` disables ambient/panel animation; measured 0–31 ms CPU per 6 s (≤0.5 % of one core) with no frame-rate drop; reduced motion disables the animation | live measurement |
| 420/980 layout | scrollWidth = clientWidth at both; no horizontal page scrollbar | `shell_layout_420.png`, `shell_layout_980.png` |
| V1 fallback | `menu_v2=0` loads `Nexus — Overlay`; legacy horizontal tab strip still scrolls at 150 % | `shell_v1_150.png` |

### Limits / blockers

- The 100/150 % runs use `NX_WEBVIEW_SCALE` because only one system scale is available;
  125 % is a genuine system-DPI run. The env override is QA-only and unset by default.
- V1 fallback remains a legacy fixed-width page with horizontal tab scrolling at 150 %.
  It loads and works; it is not made responsive in this PR.
- Full-overlay F1 without a game is still untested; the menu-only reopen path is fixed.
- Header/footer polish did not change any setting defaults. See C03 audit for proposed
  control consolidation, none of which is implemented yet.
