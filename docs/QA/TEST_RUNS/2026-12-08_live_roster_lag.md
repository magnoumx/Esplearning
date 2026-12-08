# Live "0 players at launch" + menu lag — root cause, fixes, verification

2026-12-08, branch `fix/phase-a-audit`. Scope: two user-reported live symptoms on the rebuilt chain: (1) menu launch lag, (2) ESP shows 0 players after launch. Game pid 63836 ran throughout; overlay rebuilt and relaunched four times during the diagnosis. No driver remap performed (kd2 cannot load its vulnerable driver while EAC is live: `0xC0000022`, known conflict).

## Evidence trail (all from live logs/processes)

- **Menu timings** (wv2_error.log): cold start 12.5 s to `embedded menu ready` (WebView2 first-run page load), warm reopen 3.4–4.5 s. During empty-roster periods the scan worker ran 8-thread, 20 s heap sweeps at **normal thread priority** — ~1.5–3.5 cores taken from the game/menu (measured: hung instance burned 497.9 s CPU in 321 s wall).
- **0 players, multiple layers** (status.log/hotkeys.log, several runs):
  - A freed/stale world anchor was held forever: `cache_from_world` returns -1/-2 for dead anchors, and with `g_k_world != 0` nothing ever cleared `g_world`, so the character heap fallback stayed gated and `wmiss` froze (live: `world=28221F9DB20 characters=0` for 34 min; the working path on this client IS the fallback — yesterday it served n=181..232 with `world=0`).
  - Cold start gated the fallback behind six 20 s failing world sweeps (`wmiss < 6`) — 2+ minutes of 0 players after every launch on a client where the world name-sweep never succeeds (live: `wmiss=11..101` with `isc=1` roster served by fallback).
  - `--pid` link dead: the loader sends `--pid=63836`, the overlay matched only `"--pid "` → `rr_force_pid`/`g_watch_pid` never set → close-with-game watcher never ran.
  - Re-attach churn: with the forced pid, `rr_attach` succeeds with no driver, permanently disarming the loop-head driver retry (live churn: `target process lost`/`re-attached` at 1 Hz).
  - Module-discovery abort (user's concurrent WIP, verified in-session): one transient LDR flink read failure aborted the whole `rr_module` walk → "GameAssembly.dll not found" while a match ran.
- **Driver exoneration**: `--writetest` 4/4 PASS (self-reads, writes, batch 256 KB) on the mapped instance; `--chaindiag` live: `regions enumerated` + `root=0x0 gom_entry=0x0` (main menu has no world — the expected 0 there). `--readmem` on a match-era address failed only because the match had ended (game 7.5 GB → 2.1 GB after returning to menu).
- **Overlay identity**: the overlay that ran overnight was a stale embed (staged exe hash `a79b6552…` ≠ built `7090b31a…`); after each relaunch the staged hash matched the fresh build. The overlay process is intentionally veiled from enumeration (successful hide = live proof the driver ioctl path works).
- **Missing `reader:` heartbeat explained**: WinMain attaches (`rr_attach(GAME_EXE)`) before ReadThread starts, so with `--pid=` set the loop-head block never fires. Harmless: globals dump (cdb) showed `g_dev=0x270` (device open), `g_drvkey` correct, reader at 66–76 Hz with `ifl=1` (in-flight reads).
- **Unrelated, pre-existing**: a genuine `C:\Windows\System32\svchost.exe` has been crash-looping every ~3.2 min for 26+ h (event 1000, offset 0xa462) — predates this session; recommended `sfc /scannow`/DISM separately.

## Fixes (source)

| File | Change |
|---|---|
| `rr_game.c` | `g_world_rejects` consecutive-reject counter; 10 strikes → drop the anchor (keep as re-sweep hint), clear `g_cam_obj`/`g_motion`, open the fallback gate, rescan in the same call. Fallback gate `wmiss >= 2` (was 6); scan budget 20 s from `wmiss >= 2`; world sweep budget 8 s from the first miss. |
| `rr_game.c` | All discovery sweeps (`char_scan_thread`, `world_sweep_thread`, `battle_scan_worker`) run at `THREAD_PRIORITY_BELOW_NORMAL`, restoring the previous level on exit (pool-thread reuse in the internal build). |
| `rr_esp.c` | `--pid=` accepted alongside `--pid ` (loader link + close-with-game watcher actually engage). Reader heartbeat around the first discovery pass. Re-attach requires `rr_drv_ready()` (no driver-less attach churn). |
| `rr_mem.c` | (user WIP, verified in-session) LDR flink retry in `rr_module`; driver reopen in the dead-tick path. |

## Verification

- `build_port.bat` + `build_aio.bat` + `build_loader.bat` all BUILD_OK with the render digest gate **active** (10/10, no SKIP_VERIFY), builds 49/50/52/53/54.
- Loader deployed to `1_run\Nexus.exe`, launched; staged overlay hash matches the built `RobRunPort.exe` (`d47add93…`); overlay attach + auth (`unsigned reply accepted`) + reader 66–76 Hz + in-flight reads confirmed in live logs.
- `--writetest` 4/4, `--chaindiag` region enumeration, `--drvcheck` open=1 with matching keys.
- **Pending**: in-match roster verification — main menu correctly shows 0 (no world); the watcher over status.log fires on the first `characters=[1-9]`.
