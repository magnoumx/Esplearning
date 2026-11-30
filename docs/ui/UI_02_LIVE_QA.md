# UI-02 Live QA — real WebView2 host

**Date:** 2026-12-01
**Host:** `RobRunPort.exe` embedded by `Nexus.exe`; menu is a real WebView2
controller on `file:///…/NxMenu.html`.
**Test channel:** `http://127.0.0.1:9333` (CDP), enabled only by
`C:\Nexus\Nexus.ini` `[ui] webview_debug=1`; every action below is a real DOM
event inside the shipping page, not a browser copy.
**Game:** ROB RUN running (authorized local session), overlay attached.

## Executed tests

| # | Test | Result | Evidence |
|---|---|---|---|
| 1 | Page identity | PASS — `v2:true`, `bridge:object`, 10 tabs, 151 keyed / 148 unique / 21 colours | `host-test-battery.json` |
| 2 | Navigation 10/10 | PASS — exactly one panel visible per tab | `host-nav-and-players.json` |
| 3 | Checkbox → host → Save | PASS — `show_box` false→true, toast `Settings saved`, cfg `show_box=1` | battery + `CoreRR-after-tests.cfg` |
| 4 | Rapid 9 toggles | PASS — UI settled on the authoritative value (`show_head` parity), cfg matched | battery / probe |
| 5 | Range in display units | PASS — `max_distance` 120→150 m, cfg `max_distance=15000` | battery + cfg |
| 6 | Cycle selector | PASS — `vehicle_shape` 0→1/2, cfg matched; `get:` re-confirmed | probe + cfg |
| 7 | Rejected write | PASS — `set:no_such_key` produced toast `Failed to update no_such_key`; UI stayed authoritative | battery |
| 8 | Load restores saved config | PASS — unsaved flip reverted by Load | `host-reload-load.json` |
| 9 | Page reload | PASS — bridge reattached, V2 page, 151 keys, state re-applied | `host-reload-load.json` |
| 10 | Overlay restart persistence | PASS — after END + Nexus relaunch: `show_box=1`, `show_head=1`, `vehicle_shape=Outline`, `max_distance=150 m` matched cfg | live probe (transcript), cfg |
| 11 | F1 open/close | PASS — hotkey log `menu=open` / `menu=closed`; window shown/hidden | `hotkeys.log` excerpt |
| 12 | Menu drag / focus | PASS (host) — window moved by header drag in earlier session; keyboard focus reaches page on show (`MoveFocus`) | manual |
| 13 | DPI | PASS (125 % system) — host pins `--force-device-scale-factor=1`; layout screenshots show no clipping at 2048×1152 | `host-1440-players-live.png` |
| 14 | WebView2 browser-process kill | **FAILED** — after `taskkill /IM msedgewebview2.exe`, host logged `web message failed…` then showed an empty black window; CDP port gone; no re-create until overlay restart | `host-after-webview-kill.png`, `wv2-tail.txt` |

## Players section coverage (UI-02-B)

`#players` live DOM: **37 keyed controls** — 26 checkboxes, 7 ranges, 4 cycle
selectors. Full key list in `host-nav-and-players.json`. UI-01 inventory for
Players: 26 checkboxes + 7 ranges + 4 cycles = 37 → **no missing control, no
renamed key**.

## Failures and not-tested

- **WebView2 recovery (FAILED):** no `ProcessFailed` handler; a dead browser
  process leaves a blank menu. Work item for UI-02-D.
- **Forced colours / 4.5:1 help text:** still open from UI-01; not exercised in
  this build.
- **Live in-match readability:** menu was opened over the game main scene, not
  during an active match; annotation layer unchanged.
- **Aimbot/kernel stability:** separate from the UI; two earlier bugchecks are
  recorded in `PROJECT_STATUS.md`. Aimbot was not exercised in this QA pass.

## How the tests were run

```
# host build (game closed for the driver, or already attached)
cd 2_src_port && cmd /c build_port.bat
cd 5_src_loader && cmd /c build_loader.bat
# enable QA channel
C:\Nexus\Nexus.ini: [ui] webview_debug=1
# start
1_run\Nexus.exe  (or run_nexus.bat elevated) ; F1
# drive the real page
bun tools/ui02_host_test.mjs
bun tools/ui02_probe.mjs
bun tools/ui02_reload_load.mjs
```

Screenshots: `docs/ui/evidence/ui-02/`. Raw JSON/logs live next to them.
