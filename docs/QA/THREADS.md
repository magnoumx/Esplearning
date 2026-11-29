# THREAD INVENTORY — Phase 07

Read-only inventory. No race was reproduced; the "SUSPECTED" rows are source
reading only.

## Worker threads created by the product

| Where | Thread | Purpose | Lifetime |
|---|---|---|---|
| `rr_esp.c:4084` | `ReadThread` | game discovery + snapshot publication | process |
| `rr_esp.c:4085` | `RenderThread` | paint pacing | process |
| `rr_game.c:2295` | `char_scan_thread` (N) | parallel character scan | per scan |
| `rr_game.c:2571` | `battle_scan_worker` | battle list scan | per scan |
| `rr_los.c:94` | `los_worker` | line-of-sight sampling | until stopped |
| `rr_auth.c:774` | `auth_thread` | licence check | process |
| `menu_webview.cpp:1077/1085` | `menu_thread` | WebView2 host | process |
| `menu_webview.cpp:415/447` | anonymous | update/download helpers | short |

## Shared state and guards

| State | Written by | Read by | Guard |
|---|---|---|---|
| `g_buf[2]`, `g_front`, `g_nrender`, `g_cam[2]` | ReadThread | paint | `g_cs` (critical section) |
| `g_frame`, `g_frame_stats` | ReadThread | paint | **none** (plain ints) — SUSPECTED |
| `BR_Config` (`br_get()`) | menu thread | ReadThread, paint | **none** — SUSPECTED |
| `g_world`, caches, pose cache | ReadThread | ReadThread, paint via snapshot | partly `g_cs` |
| hotkey log | any | any | `g_hk_log_cs` |
| auth state | auth thread | UI | `g_cs` in `rr_auth.c` |
| LOS capture | `los_worker` | aim | own state |

43 lock sites in total; the two SUSPECTED rows are the ones with no guard.

## Why these are SUSPECTED and not FAILED

- `g_frame_stats` is a set of 32-bit counters incremented by the reader and
  printed by the status formatter. A torn read shows a wrong number in a log,
  not a crash. Reproducing it needs a stress run with a reader at high rate.
- `BR_Config` is written by `br_config_set` on the WebView thread while the
  reader reads fields every tick. A torn int is unlikely on x86 (aligned 32-bit
  loads/stores are atomic in practice) but the *set of fields* can be observed
  mid-update — e.g. `master_player=1` before the child switch is written.

## Phase 07 lifecycle evidence

20 consecutive `RobRunPort.exe --selftest --nohide --no-pause` runs, all exit 0
(`TEST_RUNS/2026-11-30_lifecycle.log`). Each run creates a window, a D3D11
device, a D2D context, a DWrite factory and a WIC encoder, then shuts them down.

Not covered: 100-cycle soak, forced device loss, WebView2 teardown ordering,
late callbacks. Those need the interactive modes.
