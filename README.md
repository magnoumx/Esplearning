# Nexus — ROB RUN overlay

External overlay for **ROB RUN** (Unity / IL2CPP, AppID 4262460). It reads game
memory through a mapped kernel transport and draws with Direct2D over a layered
transparent window; a WebView2 page hosts the settings UI.

This repository contains **source only** — no binaries, no build output.

## Layout

| Path | What |
|---|---|
| `1_run/` | Distribution folder: the single `Nexus.exe`, `Nexus.ini`, launch script |
| `2_src_port/` | Overlay itself: reader, renderer, menu, auth, aim, icons |
| `3_src_driver/` | `WmPort` kernel transport (IOCTL read/write/query) |
| `4_src_mapper/kd2_src/` | Manual mapper used to load the driver image |
| `5_src_loader/` | Single-file console loader (`Nexus.exe` build target) |
| `offsets/` | Managed field and rig definitions in JSON |
| `tools/` | Offset generation, auditing, dump-to-CSV conversion |
| `docs/` | Design notes and reference screenshots |

## Build

Requirements: Visual Studio 2022+ (MSVC x64), Windows SDK, WebView2 Runtime.

```bat
2_src_port\build_port.bat      :: overlay  -> 2_src_port\RobRunPort.exe + copy to 1_run
5_src_loader\build_loader.bat  :: loader   -> 5_src_loader\Nexus.exe + copy to 1_run
```

`build_loader.bat` runs `pack_payload.c` first, which encrypts the current
`1_run` payloads into `5_src_loader/payload/*.enc`; those are then embedded as
RCDATA. **Build the overlay before the loader**, otherwise the embedded copy is
stale. `build_port.bat` refuses to finish if `RobRunPort.exe` is running (the
copy would silently fail).

The driver (`3_src_driver/driver.sys`) is built with `build_driver.bat` and
mapped by `kd2.exe`; once mapped it stays resident until reboot.

## Architecture

```
Nexus.exe  (console loader, administrator)
  ├─ verifies the licence key over HTTPS
  ├─ unpacks RobRunPort.exe + kd2.exe + driver.sys + WebView2Loader.dll
  │    from RC4 blobs into %TEMP%\nx######, then deletes them
  ├─ maps the driver through kd2 when the device is absent
  └─ starts the overlay, which waits for the game by itself

RobRunPort.exe (overlay)
  ├─ reader thread    : process attach, GOM scan, world dictionary walk
  │                      -> RR_PLAYER snapshot published under a lock
  ├─ aim worker       : target pick, prediction, mouse injection
  ├─ render thread    : Direct2D over a layered window, 1 ms cadence
  ├─ menu thread      : WebView2 UI, hit forwarding, settings bridge
  └─ auth thread      : key verify, session, tamper checks
```

Data lives in `C:\Nexus\` (`key.txt`, `CoreRR.cfg`, `logs\`), never beside the
executable: the overlay runs from a temp folder that is deleted on exit.

## Reading the game

`rr_game.c` is the only file that touches game memory structure. It resolves
classes by name from the IL2CPP image, then walks `WorldEntitiesModel`
dictionaries (`_battleCharacters`, `_vehicles`, `_containers`, `_doors`, …) and
publishes a flat `RR_PLAYER[]` snapshot. Everything above it (`rr_draw.c`,
`rr_aim.c`, the menu) only sees that snapshot, which is what keeps the renderer
testable without a running game.

Offsets live in `robrun_offsets.h` / `robrun_sdk_offsets.h` and are cross-checked
against `offsets/robrun_offsets.json`. `tools/dumptocsv.py` converts an
Il2CppDumper `dump.cs` + `script.json` pair into the CSV set that
`tools/gen_offsets.py` consumes.

## Known limitations

See `PLAN.md`. The honest short list:

- **World props**: the dictionary walk classifies entries but resolves a world
  position for only a fraction of them; the position carrier lookup and the
  per-category offsets for the newer dictionaries (`_lootNodes`, `_storages`,
  workbenches) are still being reconciled with the current dump.
- **Free camera** writes the local character transform; it needs a live pass to
  confirm the chain is not cached.
- **Direct 3D aim** and the **door toggle** write into `PlayerRotationInputModel`
  and `OpenCloseRequestModel` respectively, both gated behind their own toggles
  because the write paths are new.

## Notes for reviewers

- `rr_protect.h` is shared between the loader and the overlay on purpose: one
  audited copy of the anti-debug / integrity logic.
- The menu protocol is `kind:payload` text frames (`state:`, `state!:`, `hitf:`,
  `telem:`, `roster:`). `state!:` is the write acknowledgement and is applied
  even while the page is holding a user edit; `state:` is a poll and is not.
- `menu.html` embeds fonts as base64 to work from `file://` without a web server.
