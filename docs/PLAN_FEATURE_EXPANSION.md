# Feature expansion plan — deduplicated catalogue and delivery order

**Branch:** `feat/feature-roadmap` · **Base:** `main` at `9b3a647` (PR #6 merged)
**Scope:** owned game-development fixture and the existing Nexus Classic overlay.
**Rule:** no game-facing setting is marked verified because a checkbox exists. Each phase
has an explicit acceptance gate and evidence path. New risky/automation features default off.

## 1. Information architecture (re-arranged, not redesigned)

Classic keeps its logo, green tokens, compact proportions and window behavior. The 12
current tabs are grouped into six top-level workspaces; sub-tabs keep the present pages
inside them.

| Workspace | Contains today | New sub-tabs |
|---|---|---|
| Combat | Aim, RCS, Risky (aim parts) | Silent aim, Trigger refinements, No Flash, Aim warning |
| Players | Players, Labels, chams | Custom ESP layout |
| World | Loot, World, Radar, Colors, Environment | Cargo, Base scan, Money, Vehicle/Full map |
| Automation | — | Auto loot/sell, Inventory manager, Harvest, Routes |
| Cosmetics | — | Outfits/body, masks/bags/keychains, weapons, vehicles, custom models |
| System | Settings, keybinds, diagnostics | HUD editor handoff, profiles, English companion text |

Sub-tabs are horizontal, compact and searchable; only supported controls are exposed.
Advanced numeric/key controls sit behind a collapsible **Advanced** section.

## 2. Deduplication record

These duplicate requirement fragments are merged into one implementation item; no
feature is implemented twice:

| Duplicate source | Canonical item |
|---|---|
| Triggerbot listed in aim and in later notes | C3 Triggerbot |
| Silent aim listed twice, including the risky note | C2 Silent aim |
| No Flash listed twice | C6 No Flash |
| Cargo ESP listed in World and later | V4 Cargo/loot |
| Vehicle markers listed in aim and later | V3 Vehicle markers/full map |
| Player labels + custom ESP layout listed twice | V1 Labels / V2 Layout editor |
| Freecam and FOV changer listed in Misc and separately | V7 Camera |
| Skin changer and cosmetic gallery listed separately | K1/K3 Cosmetics |
| No recoil / RCS / no spread / auto pistol listed separately | C4 Recoil family |
| Money table and buyer cash listed separately | V4 Money/buyers |
| Base summary and plot panel listed separately | V6 Base/plot scan |
| Aim assist details (sticky, bone, calibration, prediction) repeated | C1 Aim assist |

The implementation already merged the three duplicate DOM controls found in C03:
`radar_on`, `aa_target_clan` and `aa_target_police` now have one control each; settings
and defaults are unchanged.

## 3. Deduplicated feature catalogue

Status: **DONE** = implemented and tested in the user-mode host; **EXISTING** = code/UI
present but no fresh live proof; **PARTIAL** = setting/code exists with missing UI or
sub-feature; **NEW** = no implementation found; **BLOCKED** = data/offset unavailable.

### Combat

| ID | Feature | Status | Best implementation path |
|---|---|---|---|
| C1 | Aim assist: hold, FOV, smoothing, calibration, distance, sticky target, closest bone, multipoint, prediction, target filters, visibility/glass | EXISTING + PARTIAL | Reuse `rr_aim.c`/`rr_esp.c`; add sticky-target hysteresis, arrested filter, glass profile, persist calibration; expose missing UI. Live gate: controlled owned-fixture targets. |
| C2 | Silent aim: own bind, chance, radius, head-only, prediction, aim filters, server-camera refinement | PARTIAL | Existing `silent_aim`, shot hook and filters; add UI, risk badge, chance/radius/head-only state, validate shot ray and server camera. |
| C3 | Triggerbot: radius, delay, automatic fire, 40 ms tolerance, only-aimlock, per-target visibility | EXISTING + PARTIAL | Extend the current trigger state machine with target identity/lock state and a 40 ms missing-frame grace; never release on one stale frame. |
| C4 | Recoil family: RCS, X/Y reduction, no spread, auto pistol interval | PARTIAL | Keep RCS; add independent X/Y percentages, spread suppression and opt-in pistol cadence; all marked risky and default off. |
| C5 | Aim warning when another player is aiming at us | NEW | Add an aim-state field to the player snapshot; screen banner with 250 ms attack/hold hysteresis; no false positives from local camera. |
| C6 | No Flash | NEW | Suppress local flash VFX lookup/state once, not per frame; expose under Combat/Risky and default off. |

### Visuals / players / vehicles

| ID | Feature | Status | Best implementation path |
|---|---|---|---|
| V1 | Player ESP: boxes, skeletons, hitboxes, arrows, snaplines, labels, health/armor/weapon/role/clan/downed, chams, tracers, weather, colors, widths | EXISTING | Preserve current renderer/digests; add arrested/downed filters, vehicle-glass visibility and label toggles. |
| V2 | Custom ESP layout: per-label show/hide, drag positions, undo/reset/presets | NEW | Extend the working HUD editor state into a shared `layout_profile` consumed by the renderer; compact preview validates placement. |
| V3 | Vehicle markers/occupants/police filters/full map/local suppression | PARTIAL | Reuse radar/world snapshot; add model filter list and a full-map layer; keep local vehicle suppression. |
| V4 | Loot/cargo/world/money: loose items, nodes, containers, doors, dropped, vehicle cargo, rarity, cargo icons/size, money tables/buyers | EXISTING + PARTIAL | Reuse `rr_loot`/world data; add selective cargo rarity/icon size and money-table state; keep hidden-container exclusion. |
| V5 | Radar/off-screen indicators/styles/colors | EXISTING | Keep current radar; add style presets and off-screen color mapping through existing palette. |
| V6 | Base scan ≤250 m + summary above base | IN PROGRESS | Implemented: nearest plot + observable snapshot cargo, exact ID/rarity, owner, known sell-price sum via the game getter (dump RVA), World tab controls. Live base/price proof pending. Hidden inventories excluded. |
| V7 | FOV changer + freecam WASD/mouse/speed/toggle | PARTIAL | Freecam exists; add FOV key/mode preserving ADS zoom, bindable toggle, focus gating. |
| V8 | Police slot HUD roster | NEW | Read active + non-spawned rosters, show occupied/available only when data is complete. |

### Automation / inventory

| ID | Feature | Status | Best implementation path |
|---|---|---|---|
| A1 | Auto loot/sell: category/item filters, min price, interval, priority by highest known sell value, skip own/party base and own/party vehicle | IN PROGRESS | Ground loot/node slice implemented: one validated flag write per interval, highest value first, rarity/value filters. Container inventories, buyers, skip zones and acknowledgement queue remain.  |
| A2 | Inventory manager: equip higher-rarity weapons/healing/plates, organise useful before sale, replace cheaper eligible loot | NEW | Same queue; rarity/value comparator; only act on validated slots; default off; never write directly around game validation. |
| A3 | Auto harvest: one E press / 10 s when game focused, menu closed, freecam off | **DONE** (host build; live NOT_TESTED) | Added `auto_harvest`/`harvest_interval_ms`, Automation tab and gated `SendInput` tap in the render thread. |
| A4 | Routes: record movement/interactions, save multiple routes, select/play, optional repeat, wait-for-ready on growing tables in selected route | NEW | Record timestamped pose/input intents; serialise versioned JSON; replay with focus/abort guards; readiness checks only tables observed in that route. |

### Cosmetics / models

| ID | Feature | Status | Best implementation path |
|---|---|---|---|
| K1 | Local cosmetic gallery: clothing/body, masks, bags, keychains, weapons, compatible vehicles | NEW | Local catalogue + preview thumbnails; selection only, no network; game skin application in owned fixture. |
| K2 | Custom OBJ/GLB models: static OBJ, humanoid GLB pose, vehicle GLB clips, scale/rotation/height | NEW | Local file loader; OBJ static mesh, GLB skinned/vehicle clips; explicit stage reporting; no remote assets. |
| K3 | Skin changer and Tung Tung/instant reveal | PARTIAL / NEW | Existing instant loot/tung settings; add local cosmetic skin application, default off. |

### UI / system / robustness

| ID | Feature | Status | Best implementation path |
|---|---|---|---|
| U1 | HUD editor: tabs, inspector, preview, drag labels, snap, undo/redo, reset, presets, contrast previews | DONE (prototype) | `ui/hud-editor/index.html` exists; next integrate layout export with overlay labels. |
| U2 | Companion menus in English | VERIFY | Audit all menu strings/help; no fabricated controls. |
| U3 | Config/UI dedupe + compact groups/search | IN PROGRESS | C03 audit; duplicate controls removed; add searchable/collapsible advanced groups. |
| R1 | Trigger tolerance/fire hold/visibility only silent/vehicle glass | PARTIAL | Implemented partly in trigger state machine; add tests and live proof. |
| R2 | Dead/arrested targets excluded; police dead flag | PARTIAL | Snapshot already has alive/category fields; add explicit dead-flag read and filters. |
| R3 | Seated prediction/occupant skeleton freshness | PARTIAL | Use vehicle pose when seated; remove extra smoothing for occupant skeletons. |
| R4 | Longhorn rear panels opaque; Hole surface not solid; skip party fixed | PARTIAL | Existing geometry fixes; add regression fixtures. |
| R5 | Calibration persistence | PARTIAL | Save learned calibration in the background; restore on launch. |

## 4. Delivery phases and gates

| Phase | Deliverable | Gate |
|---|---|---|
| F0 Foundation (started) | Dedupe controls, six-workspace IA, settings schema additions, Automation tab, auto harvest | Build `BUILD_OK`, gate 10/10, UI keys 183/0 drift; host screenshot; auto harvest live gate documented |
| F1 Automation core | Action queue, auto loot/sell filters/scoring/skips, inventory manager | Queue serialisation tests + owned-fixture inventory actions; no parallel actions |
| F2 Routes/base | Route recorder/player, base scan summary | Saved-route replay and base-summary geometry/value tests |
| F3 Combat | Silent aim UI/refinement, trigger tolerance/aimlock, recoil family, aim warning, No Flash | Controlled target/aim-state tests; risky features off by default |
| F4 Cosmetics/models | Gallery, OBJ/GLB loader, skin changer | Local model load/preview and render-stage tests; owned assets only |
| F5 Visuals/UI | Custom ESP layout, full map, police roster, compact/search settings | 100/125/150 DPI, layout/persistence, rollback |
| F6 QA/docs | Evidence matrix, V1 fallback, performance | No `VERIFIED` without runtime evidence |

## 5. Starting slice (this branch)

Implemented now:
- Removed the duplicate `radar_on` control and the duplicate clan/police aim controls;
  settings and defaults retained.
- Added `Automation` workspace with **Auto harvest** and interval (1000–60000 ms), default off.
- Added gated `SendInput` E tap in the render thread: enabled + game focused + menu closed +
  freecam off + interval elapsed.
- Added `auto_harvest` / `harvest_interval_ms` to `BR_SETTINGS`; config table auto-generated;
  `--ui-test` reports 183 keys, 0 drift.

Evidence and limits:
- Build `BUILD_OK`, render gate 10/10; selftest exit 0.
- Auto harvest has no live game proof yet (no ROB RUN session in this pass); mark it
  `NOT_TESTED` live until an owned-fixture run proves the E press and all three gates.
- Base scan + sell-price resolver are implemented against the 2026-12-02 dump; live
  game proof is still required for the remote getter and plot/cargo output.
- No game setting defaults changed; no renderer/driver/loader changes.
