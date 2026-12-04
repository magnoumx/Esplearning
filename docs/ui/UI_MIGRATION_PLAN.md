# UI-01C — Migration plan (proposal, no implementation)

**Goal:** adopt the V2 presentation without losing one setting, default, key binding or ack contract. The production page is 905,920 bytes (807 KB of it base64 fonts); the prototype is 24,457 bytes and uses system fonts. The plan stages the move so the old menu stays available at every step.

## Non-negotiables (from source reading)

1. `BR_SETTINGS` keys, defaults, ranges and the wire unit do not change. 181 keys, 21 colours, `BR_VERSION 18`, `CoreRR.cfg` stays compatible.
2. The page↔host protocol is unchanged: `set:<key>:<v>:<seq>`, `col:<i>:<r>,<g>,<b>`, `act:save|load`, `clean:auto`, `hello:`, `get:`, `close:`, `drag`, `dragend`; host replies `state:`, `state!`, `ack:`, `telem:`, `toast:`, `clean:`, `roster:`, `hitf:`.
3. Optimistic UI + `pendingSet` + `seq` ordering + 1.5 s state suppression + failure revert stay exactly as in `menu.html`'s `commitKey()`/`dispatch()`/`applyState()`.
4. `NavigateToString` is not used in production: the host writes `NxMenu.html` next to the binary and navigates `file:///`, because `about:blank` has no origin and `WebMessageReceived` never fires (`menu_webview.cpp:87-117`). The new page must keep a real file origin.
5. Offline-only assets. No CDN, no external font URL, no network fetch in the page; `file://` origin blocks many browser APIs.

## Smallest safe migration

**Do not rewrite the 905 KB file in one commit.** Build a second page and switch by flag.

- **Step 0 — freeze.** Record `sha256(menu.html)` and `sha256(menu_bridge.h)`, keep `IDR_MENU_HTML` untouched, and add a UI smoke page test that asserts the current page still loads offline (`data-preview="1"`).
- **Step 1 — V2 shell, no settings yet.** New `menu_v2.html` with only the app frame: rail, header, status pill, 6 sections, empty panels. Reuse the production JS core (bridge, `dispatch`, `commitKey`, `pendingSet`, `applyState`, binds, drag, `hitf`) by extracting it to `menu_core.js` — one script, embedded as a second RCDATA or inlined by `update_menu.ps1`.
- **Step 2 — section mapping.** Six V2 sections mapped from the ten production tabs, every control present exactly once:
  - Overview/status ← Players master + status/telemetry surfaces (pill, game, LOS).
  - Characters ← Players (visibility, rendering, ranges, vehicles).
  - Objects & icons ← Labels + Loot + World.
  - Visual style ← Colors + Environment + Radar presentation.
  - Diagnostics ← Radar internals + RCS + Risky (read-only helpers).
  - System & access ← Save/Load, cleaner, auth surface (currently host-only), build/version.
- **Step 3 — control components.** One checkbox row, one slider row, one cycle button, one colour swatch, one bind button. Each keeps `data-key` / `data-values` / `data-labels` / `data-scale` / `data-unit` / `data-color` / `data-bind` verbatim so the existing JS finds them.
- **Step 4 — density/typography pass.** Adopt V2 tokens; keep the production control labels verbatim unless reviewed; add `@media (forced-colors: active)` before any switch is shipped.
- **Step 5 — preview flag.** `[ui] menu_v2=0|1` in `Nexus.ini` read by `menu_webview.cpp`; `IDR_MENU_V2` chosen when 1. Default 0 until the P2 gate passes. If the page never sends `hello:` within 3 s, fall back to `IDR_MENU_HTML` (host-side, log line `menu v2 hello timeout, falling back`).
- **Step 6 — equivalence test.** A fake-bridge harness (same page, `window.chrome.webview` stub) replays a scripted ack stream and asserts: all 148 keys render, every control sends the exact `set:` string with a monotonically increasing `seq`, failed ack reverts, stale ack ignored, rapid toggles settle on the last ack, reload re-requests state.
- **Step 7 — size and fonts.** If Chakra Petch/Barlow are required, subset to the used glyphs as WOFF2 (target <120 KB total) instead of 807 KB TTF base64; otherwise use `Segoe UI`/`Inter` fallback exactly as the prototype. Measure the new RCDATA size before/after.
- **Step 8 — rollout.** Enable `menu_v2=1`, ship, monitor `wv2_error.log` for `hello timeout`, `Bad state payload`, `web message failed`. Rollback is flag 0 or `git revert` of the switch commit — no config migration.

## Rollback

- `menu.html` and `IDR_MENU_HTML` remain in the build; the flag selects the page at runtime.
- Nothing is written to `CoreRR.cfg` by the new page beyond the same `act:save`; a rollback needs no settings migration.
- If the V2 page crashes the WebView, the host can relaunch the menu with the V1 resource without restarting the overlay.

## Assets and provenance

| Asset | Source | Licence risk | Plan |
|---|---|---|---|
| V2 inline SVG icons (15 symbols) | authored in the design branch | repo-owned | copy into production page after review |
| V2 tokens | `OVERLAY_VISUAL_SYSTEM_V2.md` §3 vs `nexus_theme.h` | repo-owned | reconcile token names, keep one table |
| Production fonts (Chakra Petch, Barlow) | base64 TTF inside `menu.html` (807 KB) | verify original font licences before redistribution | subset or replace with system fonts |
| Game sprite icons (`2_src_port/icons`, 539 PNG) | extracted from the game's Unity atlases (`tools/extract_icons.py`) | **game assets**, not repo-owned | keep as runtime icon pack, document provenance; presentation mapping must not claim ownership |
| Brand logo | `2_src_port/brand/*`, loader `brand.ico` | repo-owned | reuse |

## Accessibility and input contracts to preserve

- Rail: Arrow Up/Down/Left/Right cycles tabs; Home/End jump; tab roles and `aria-selected`; Esc sends `close:`.
- Controls: Space/Enter toggles checkboxes; Arrow keys step ranges; focus ring must stay visible.
- Key binder: click arms, next key captured, Esc cancels, mouse buttons 1/4/2/5/6 map; binder must not leak the key to the game while armed.
- `hitf:` synthetic coordinate dispatch must keep its 120 ms de-duplication.
- New: forced-colours switch state, `aria-live` for toasts, 4.5:1 minimum for help text.

## Explicit non-goals for UI-02

- No change to ESP rendering, offsets, prediction, driver/mapper or game interaction.
- No deletion or rename of any `BR_SETTINGS` key, default or range.
- No prototype sample data in production paths.
