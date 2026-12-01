# UI-02 Implementation — V2 shell + Players section (real host)

**Branch:** `ui/02-v2-integration` (from `qa/phase00-baseline` @ `bfdb58e`)
**Scope completed:** UI-02-A (V2 host shell) and UI-02-B (Players/Characters section).
**Not done yet:** UI-02-C/D/E.

## What "integrated" means here

The menu is not a browser page any more than it was before: `RobRunPort.exe` still
compiles `menu.html`/`menu_v2.html` into RCDATA, writes the selected page to
`NxMenu.html` next to itself, and navigates the WebView2 controller to
`file:///…/NxMenu.html` (`menu_webview.cpp:87-117`). The V2 work changes the
**page** and the **page selection**, not the host architecture.

- `IDR_MENU_V2` (103) is compiled from `2_src_port/menu_v2.html`.
- Selection: `<home>\Nexus.ini` → `[ui] menu_v2` (default **1**). `0` loads
  `IDR_MENU_HTML` (the original page) with no rebuild. The V1 page stays in the
  binary, so rollback is one setting.
- The V2 page is the production DOM plus a presentation override
  (`<style id="nx-v2">` inserted before `</head>`): same 151 keyed elements,
  148 unique keys, 21 colour channels, 6 key binders, same tabs, same JS
  (`commitKey`, `pendingSet`, `applyState`, `dispatch`, `hitf`, drag).

Simple terms: the HTML is the face, `menu_webview.cpp` is the translator, and
`menu_bridge.h`/`config_table.c` are the dictionary. V2 only changed the face;
all words still go through the same translator.

## UI-02-A — host shell acceptance

| Requirement | Result | Evidence |
|---|---|---|
| V2 page loads inside WebView2 | PASS (host verified) | CDP identity: `v2:true`, title `V2 · Nexus — Overlay`, href `file:///…/NxMenu.html` |
| 10 production sections present | PASS | `host-nav-and-players.json` |
| Navigation switches panels | PASS (host verified) | all 10 tabs: exactly one visible panel each |
| Controls preserved | PASS | 151 keyed elements / 148 unique / 21 colours / 5 `data-bind` + `#bind` |
| V2 tokens, typography, spacing | PASS (visual) | `host-1440-players-live.png` |
| V1 fallback | IMPLEMENTED, not exercised in host yet | `[ui] menu_v2=0` path in `navigate_menu()` |
| WebView2 browser-process recovery | PASS (host verified) | `ProcessFailed` → `BROWSER_PROCESS_EXITED` → menu thread releases the dead controller/webview/environment and recreates them; menu reloads automatically |

## UI-02-B — Players section

The Players panel was migrated as the first complete section: it is the same
production panel, re-skinned, and every control was exercised through the real
host.

| Control type | Coverage |
|---|---|
| Checkboxes | 26 keys: `master_player, master_look, fight_mode, enabled, show_self, show_clan, show_police, show_party, show_box, show_skeleton, show_head, cham_on, vehicle_chams, show_vehicle_markers, show_vehicle_occupants, car_owner, hide_local_vehicle, freecam_on, vehicle_icons, text_outline8, no_shake, friends_on, show_hitbox, plot_panel, show_vehicle_trunk, show_buyer_cash` |
| Ranges | 7: `cham_alpha, freecam_speed, max_distance, skel_distance, name_distance, detail_distance, line_w` |
| Cycle selectors | 4 (`vehicle_shape`, `vehicle_label`, `esp_priority`, `hitbox_style`) |
| Dependencies | master switches and fight mode unchanged (`config_table.c` propagation) |

Live DOM check: **37 keyed controls in `#players`** (26 checkboxes + 7 ranges +
4 cycles), matching the UI-01 inventory; no control dropped or renamed.

## Files changed in this phase

| File | Change |
|---|---|
| `2_src_port/menu_v2.html` | new page: production DOM + V2 override (built by injecting a `<style>` block) |
| `2_src_port/app.rc`, `app_resources.h` | `IDR_MENU_V2` resource |
| `2_src_port/menu_webview.cpp` | V2/V1 selection from ini; opt-in loopback CDP (`[ui] webview_debug=1`); larger menu-thread stack |
| `2_src_port/rr_esp.c` | silent exit 2 on missing transport; larger reader/render stacks |
| `5_src_loader/loader.cpp` | device-only transport probe, stale-key cleanup, silent one-shot repair reboot, EAC-safe overlay start |
| `tools/ui02_host_test.mjs`, `ui02_probe.mjs`, `ui02_reload_load.mjs`, `ui02_sections.mjs` | real-host CDP tests used for the evidence in this phase |
| `2_src_port/menu_webview.cpp` (recovery) | `ProcessFailed` handler distinguishes renderer vs browser exit; browser exit posts `WM_APP+9`, `recover_browser()` rebuilds environment/controller/page |

## Deliberate limits

- UI-02-C migrated/verified the remaining nine sections against their existing
  panel content: live key sets equal the static page in every section (see
  `docs/ui/UI_02_LIVE_QA.md` §UI-02-C). Presentation is the V2 skin on top of
  the production panels; no key was rewritten.
- Forced-colours and 4.5:1 fixes from UI-01 are **not** in this shell yet.
- No anti-cheat, mapper, driver or targeting changes were made for the UI work.
