# LIVE QA — Rob Run session procedure and this session's result

**Scope:** `VERIFIED_AUTHORIZED_LIVE` for the nine work packages. Nothing else
counts. `scene_test` results never promote a live row.

## Prerequisite check (run first)

```powershell
Get-Process -Name 'ROB RUN' | Select-Object Id,StartTime
```

If the game is not running, stop here: every WP below is `NOT_TESTED` in the
live column regardless of how green the build is.

## Procedure

1. Build and ship:
   ```powershell
   cd 2_src_port; .\build_port.bat        # BUILD_OK + gate
   cd ..\5_src_loader; .\build_loader.bat
   ```
2. Start `Nexus.exe` (loader) or `RobRunPort.exe`, log in, attach to the game.
   Confirm in `C:\Nexus\logs\status.log` that `pid=` and `world=` appear.
3. Open the menu (Ctrl+F1) and walk the checklist below.
4. For each item record: what was expected, what was seen, screenshot name,
   relevant log lines. A row without those stays `NOT_TESTED`.

## Checklist (one line per work package)

| WP | Check | Expected | Result |
|---|---|---|---|
| WP-01 | Hold trigger key on a visible player | fires only with a visible hitbox under the crosshair; no wall shots | |
| WP-01 | Same with `trigger_hold` off | exactly one shot per acquisition | |
| WP-02 | Fire while scoped | no camera kick; log `no_shake: N frames stabilised` grows | |
| WP-03 | Strafe target, buffer 0 → 120 ms | crosshair starts lagging, then leads | |
| WP-04 | Add a friend from the player list | not aimed at, not fired on, drawn green | |
| WP-05 | `show_hitbox` sphere / capsule | rings sit on head/neck/spine, scale with distance | |
| WP-06 | Car with items in the trunk | `T<n>` matches the trunk | |
| WP-06 | Buyer table | `$<amount>` in front of the name | |
| WP-07 | Sit in a car | no box, no cham, no radar blip; not targeted | |
| WP-08 | Press K on a plot | panel owner/buildings/timers match the in-game plot UI | |
| WP-09 | Cycle priorities 1..7 | each changes the promised property; Default looks as before | |

## This session (2026-11-30, 12:0x)

| Step | Result |
|---|---|
| `Get-Process -Name 'ROB RUN'` | **no process** |
| Overlay launch (`--nohide --no-pause`) | started, window "The Nexus", `licence ok - starting overlay` |
| Ctrl+F1 (SendKeys and `keybd_event`) | menu window did not appear; `wv2_error.log` gained no new `embedded menu ready` line this session |
| Game attach | none (game not running) |

**Conclusion:** live QA is **BLOCKED on the game not running**. The overlay
starts, but the menu host did not come up in this session — recorded as
`SUSPECTED` (menu host failure without the game), to be confirmed on the next
session with the game attached and the menu opened.

## Log locations

`C:\Nexus\logs\status.log` (reader), `hotkeys.log` (actions), `wv2_error.log`
(menu host), `crash.log`.
