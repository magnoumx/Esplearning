# Loader closes / no menu fix

Date: 2026-12-02

## Observed
- Loader before game waited, then closed after the 10 s settle.
- Loader after game reached "overlay already running" even though no overlay
  window existed.
- A random `sXXXXXX.exe` process held `Local\NxPortOverlayOnce` with no NxWnd;
  the loader only knew the debug name `RobRunPort.exe`.

## Fixes
1. `5_src_loader/loader.cpp`
   - `overlay_running()` no longer treats a bare mutex object as an overlay;
     it requires a real `RobRunPort.exe` or staged `sXXXXXX.exe` process.
   - `stop_overlay()` now sweeps and terminates stale random overlay/mapper
     processes before spawning.
   - The overlay is spawned as `--no-loader --open-menu --trusted-key`; this
     removes the `CREATE_NO_WINDOW` + console-dependent loader shell that made
     the child exit immediately, and opens the menu.
2. `2_src_port/rr_esp.c`
   - `--no-loader` now starts the menu thread and honors `--open-menu`.
   - `--trusted-key` is parsed before the loader shell.
3. `2_src_port/rr_auth.c`
   - `rr_auth_trust()` initializes the live-cookie salt. Without it
     `rr_auth_live()` stayed false even though the menu showed Licensed, so the
     reader never attached (the `No game` symptom).

## Evidence
Loader log:
```
21:52:57 [ OK ] key accepted
21:52:57 [ !! ] stopped the previous overlay - starting the bundled build
21:52:59 [ OK ] overlay active
F1 Toggle menu
```
Process after start: `s089190` with window title **NxMenu**; menu visible.
Screenshot: `docs/ui/evidence/classic-shell/loader-menu-open.png`.

Builds: overlay `BUILD_OK` gate 10/10; loader `BUILD_OK -> Nexus.exe`;
`--ui-test` 193 keys / 0 drift.

## Remaining blocker
The menu opens, but the header still shows `No game` and `status.log` stops
updating: the current driver/EAC read path does not complete world discovery.
Container/buyer actions still cannot be live-proven until that snapshot lands.
