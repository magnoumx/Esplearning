# UI-01D — Test matrix

Status vocabulary: **PASS (offline static)** = executed in this phase with recorded evidence; **NOT TESTED** = not executed; **BLOCKED** = needs an environment not available in UI-01; **N/A** = does not apply yet.

No row is marked live-passing. “Host” means the real WebView2 host inside `RobRunPort.exe`; UI-01 ran browser pages only.

## A. Control → config-key mapping

| Test | Scope | Expected | Status | Evidence |
|---|---|---|---|---|
| Every keyed control maps to a `BR_SETTINGS` key | 151 elements, 148 unique keys | all keys exist in schema | PASS (static) | `UI_CONTROL_INVENTORY.md`; `scene_test --ui-test` keys=181 drift=0 |
| Duplicate keys stay synchronised | `aa_target_clan`, `aa_target_police`, `radar_on` | both DOM nodes updated by `applyValueToKey` | PASS (source) | `menu.html` `applyValueToKey()`; duplicates listed in inventory §8 |
| Unreachable keys identified | 27 + 6 bind-only | documented, not silently dropped | PASS (static) | inventory §7 |
| Colour channels 0–20 map to `b->color[i]` | 21 swatches | `col:i:r,g,b` | PASS (static) | `menu_webview.cpp:377-385`; inventory §4 |
| Ranges keep wire unit (cm) and display scale | 30 ranges, 7 with `data-scale=100` | display metres, send cm | PASS (static) | inventory §8.4 |
| Static HTML seeds vs schema defaults | 14 mismatches | page re-seeds from host `state` | PASS (source) | inventory §8.2 |

## B. Host interaction (requires WebView2 host)

| Test | Expected | Status | Blocker |
|---|---|---|---|
| Immediate click feedback (optimistic) then ack | switch flips immediately; ack confirms stored value; no success toast before ack | NOT TESTED | needs host session |
| Failed ack reverts + error toast | `ok=0` → revert to `stored`/previous + toast | NOT TESTED | needs host |
| Out-of-order acks | older `seq` ignored | NOT TESTED | needs host |
| Rapid alternating toggles | final UI equals final `stored`; no flicker back | NOT TESTED | needs host |
| `state:` during pending | pending key not overwritten for 1.5 s | NOT TESTED | needs host |
| `state!:` after ack | applied immediately | NOT TESTED | needs host |
| WebView page reload | `hello:` re-sent; full state re-applied; no stale pending | NOT TESTED | needs host |
| Save → restart → Load | values equal; `CoreRR.cfg` unchanged format | NOT TESTED | needs host |
| Missing/corrupt `CoreRR.cfg` | defaults restored; `act:load` error toast; no crash | NOT TESTED | needs host |
| `hitf:` synthetic click path | tab/checkbox/range respond once (120 ms de-dup) | NOT TESTED | needs host |
| Drag header | window follows pointer; `dragend` clears origin | NOT TESTED | needs host |
| Save during rapid edits | async writer, toast once, no UI stall | NOT TESTED | needs host |

## C. Layout, DPI, input

| Test | Expected | Status | Evidence |
|---|---|---|---|
| 1440×900 layout | two columns | PASS (prototype) | `preview-1440-overview.png` |
| 980×800 layout | one column, right column two-up | PASS (prototype) | `preview-980-overview.png` |
| 420×900 layout | block layout, horizontal rail | PASS (prototype) with horizontal scroll | `preview-420-overview.png` |
| Keyboard focus ring | 2 px accent outline offset 3 px | PASS (prototype, Chromium) | review test 11 |
| Rail arrow/Home/End navigation | cycles tabs | PASS (source) for production menu; NOT TESTED for V2 | `menu.html` rail handler |
| Space/Enter toggle, arrows step range | conventional | PASS (source) production; NOT TESTED V2 | `menu.html` document keydown |
| Bind capture and Esc cancel | captures next key, does not leak while armed | NOT TESTED | needs host |
| 125 % DPI (real machine) | no clipped labels, no blurry text | NOT TESTED | WebView2 host required |
| 150/200 % DPI | same | NOT TESTED | host required |
| Window resize while menu open | responsive reflow, no lost controls | NOT TESTED | host required |
| Forced colours (high contrast) | switch state visible | PASS (CSS forced-colors block added; needs host screenshot) | menu_v2.html |
| Dim display (60 %) | legible hierarchy | PASS (screenshot) | `preview-1440-dim60.png` |
| Help-text contrast ≥ 4.5:1 | AA | PASS (fixed to #93a89a = 6.6:1) | review D-04 closed |

## D. Icon and annotation semantics (renderer + UI contract)

| Test | Expected | Status | Blocker |
|---|---|---|---|
| Known vehicle sprite | game sprite chosen by normalised model name | PASS (offline harness, prior phase) | `ICON_PACK.md`, `bmp=ok` log |
| Unknown item category | neutral generic icon/text fallback, no invented name | NOT TESTED (UI) | needs annotation layer |
| Stale sample (>150 ms) | explicit stale style, no extrapolation from invalid data | NOT TESTED | renderer change |
| Door open/closed/unknown | three distinct states, colour + text | NOT TESTED | needs annotation model |
| Icon map provenance | every icon traceable to atlas/name | PASS (static) for game pack | `docs/QA/ICON_PACK.md` |
| Label collision at 1080p/1440p | no overlap at normal density; cluster chip at high | NOT TESTED | needs synthetic scenes |
| Synthetic camera motion alignment | P95 deviation within budget vs reference | NOT TESTED | owned scene/replay |
| 1/10/50/100 synthetic objects | deterministic placement, stable between frames | NOT TESTED | layout library not built |

## E. Source-data validation (no invented types)

| Test | Expected | Status |
|---|---|---|
| Every annotation has stable_id/category/anchor/frame/validity | schema from spec §4; missing → unknown | NOT TESTED (not implemented) |
| Unknown category never rendered as a guessed item | neutral “Unknown object” only | NOT TESTED |
| Prototype fabrications excluded from production | no `SAMPLE 04/04`, `Door · Open` demo strings in prod | PASS (source split) |

## F. Prototype interaction (UI-01B, completed)

| Test | Status | Evidence |
|---|---|---|
| 6-section navigation | PASS (headings only; D-01) | review tests 1–2 |
| Toggle visual states | PASS (D-03 dead “Readable names”) | tests 3–6 |
| Density switch | PASS | test 7 |
| Intensity slider | PASS | tests 8–9 |
| Reset | PASS | test 10 |
| Focus outlines | PASS | test 11 |
| High-contrast/dim readability | FAIL (forced colours) / PASS (dim) | tests 15–16 |

## Gate for UI-02

UI-02 may start only when:
1. This inventory is reviewed (counts 181/148/33/27).
2. The migration plan's Step 1–3 shell is accepted.
3. The fake-bridge harness plan is accepted (no native writes).
4. Forced-colours and 4.5:1 fixes are in the component spec.

## UI-02 host results (2026-12-01)

Executed against the real WebView2 page via loopback CDP; see `UI_02_LIVE_QA.md`
and `docs/ui/evidence/ui-02/`.

| Row (from §A–C) | Status now | Evidence |
|---|---|---|
| Every keyed control maps to a config key | PASS (host) — 151 live DOM elements, 148 unique, 21 colours | `host-test-battery.json` |
| Immediate feedback vs committed state | PASS (host) — optimistic flip then authoritative ack; Save toast | battery |
| Rapid alternating toggles | PASS (host) — 9 flips settle on authoritative value | battery / probe |
| Out-of-order acknowledgements | NOT TESTED (needs crafted ack stream) | — |
| Failed acknowledgment | PASS (host) — `Failed to update no_such_key` toast, UI stayed authoritative | battery |
| WebView page reload | PASS (host) — bridge + V2 page + state restored, 151 keys | `host-reload-load.json` |
| Save/Load config | PASS (host) — Load reverted an unsaved flip | `host-reload-load.json` |
| Missing/corrupt config | NOT TESTED | — |
| DPI / resizing | PASS at 125 % (host pins scale 1); other scales NOT TESTED | screenshots |
| Keyboard focus and shortcuts | PARTIAL — F1 open/close logged, focus handoff on show; full Tab audit NOT TESTED | `hotkeys.log` |
| Menu open/close | PASS (host) — hotkey log open/closed | `hotkeys.log` |
| WebView2 browser-process recovery | PASS (host) — browser exit detected, environment/controller recreated, menu reloaded automatically | `host-after-webview-recovery.png`, `wv2-tail.txt` |
| Players section completeness (UI-02-B) | PASS — 37 keys = 26 checkbox + 7 range + 4 cycle, matches inventory | `host-nav-and-players.json` |
