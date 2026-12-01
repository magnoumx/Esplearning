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
| 14 | WebView2 browser-process kill | PASS — `browser process exited - recreating` → `recovering browser` → `embedded menu ready`; CDP page back with bridge, V2 page and 10 tabs; menu repainted automatically | `host-after-webview-recovery.png`, `wv2-tail.txt` |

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


## UI-02-C — remaining sections (same build, real host)

Method: `tools/ui02_sections.mjs` walks all 10 tabs in the shipping page,
records every `data-key` / `data-color` / `data-bind`, then exercises one
checkbox, one range, one cycle and one colour per section through the same
`set:`/`ack:` bridge, calls `get:`, and saves once.

Result: **live key set == static page key set for all 10 sections** (no
missing, no extra), and every smoke action changed the control value and was
accepted by the host.

| Section | Live keys | Static keys | Checkbox | Range | Cycle | Colour |
|---|---|---|---|---|---|---|
| players | 37 | 37 | True→False | 30→55 | Both→Icon | — |
| labels | 30 | 30 | True→False | 400→1005 | Corners+frame→Frame only | — |
| loot | 19 | 19 | True→False | 0→2500 | Name only→Icon only | — |
| world | 14 | 14 | True→False | 800→1005 | — | — |
| aim | 36 | 36 | True→False | 0→80 | Head→Neck & shoulders | — |
| radar | 5 | 5 | False→True | 150→265 | — | — |
| colors | 0 | 0 | — | — | — | #56a8ff→#336699 |
| environment | 0 | 0 | (Clean button only, no config key) | — | — | — |
| rcs | 2 | 2 | False→True | 45→55 | — | — |
| risky | 5 | 5 | True→False | — | Contacts small→Contacts only | — |

Post-save evidence: `CoreRR.cfg` shows the colour write (`color0=51,102,153`)
and the save toast `Settings saved`. Raw data:
`sections-battery.json`, `sections-comparison.json`.

## Final launch check — 2026-12-01 12:4x

- **Menu-only mode verified:** `RobRunPort.exe --menu` (no kernel backend) opened
  the V2 page inside WebView2: `v2:true`, bridge object, 10 tabs, 151 keyed
  controls. Screenshot `menu-only-launch.png`. Safe path to try the UI without
  the kernel transport.
- **Full overlay launch is BLOCKED by the kernel transport.** Two more bugchecks
  after the driver was mapped and the overlay attached to the game:
  - 12:17:53 `0x50 (0xffffab8af7bd4a70, 0x11, …, 0x2)`
  - 12:34:00 `0x50 (0xffffc80a86e2ea70, 0x11, …, 0x2)`
  Both addresses sit in pool far from the mapped image base
  (`0xffffc80a86c18000` this boot) with the same parameter pattern (0x11/0x2),
  which points at pool corruption in the manually mapped driver rather than at
  the UI. Mapping itself succeeds on a clean boot (DriverEntry STATUS_SUCCESS);
  the crash comes later under overlay/game load.
- Conclusion: UI-02 work is host-verified; the driver/transport needs its own
  kernel task (rebuild from `3_src_driver`, safer pool usage, then re-test).

## Post-update check — game 0.7.1.4063

- Game updated and reached the main menu with the overlay attached.
- Host page alive after the update: CDP identity `v2:true`, bridge object, 10
  tabs; menu opened with F1 over the game (`host-live-after-update.png`).
- Class discovery after the update: status line shows `hits=12 cands=3
  accepted=22082062800` and a sync line for the new pid, so the metadata-based
  discovery still resolves the new build. `world=0` at the main menu is
  expected (no match world yet); in-match verification remains NOT TESTED.
- Undetected status: NOT CLAIMED. EAC accepted this launch with the overlay
  attached, which is an observation for this session, not a proof of undetect.

## VM pre-test (Windows 11 Enterprise Evaluation under Hyper-V)

| Attempt | Result |
|---|---|
| ISO validation | PASS — CD001 at 0x8001, `sources\install.wim`, `efi\boot\bootx64.efi` present |
| Answer ISO | built (`C:\vm\answer.iso`, autounattend, UAC off, local admin qa/QaPass123!) |
| Gen1 VM (IDE DVD, 6 GB) | BIOS boots the ISO, Windows logo appears, disk stays at 4 MB → installer stalls before partitioning |
| Gen2 VM (SCSI DVD, Secure Boot off) | UEFI refuses the DVD boot and falls through to `Start PXE over IPv4` |

Conclusion: **VM driver test BLOCKED** by guest installation, not by Nexus.
The PC remains the verified environment; the mapper privilege fix is proven
there (kd2 with SeLoadDriverPrivilege → DriverEntry STATUS_SUCCESS).
