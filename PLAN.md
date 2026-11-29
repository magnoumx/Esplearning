# Nexus — Rob Run feature plan

Source of truth for what is being added and in what order. Every task ends
with a build (`BUILD_OK`) and a check of its own surface.

Status legend: `[ ]` todo · `[~]` started · `[x]` done in this repo.

## 0. Groundwork (done)

- [x] Vehicle outline ESP — projects the real vehicle hull through its pose and
      strokes the convex silhouette (Cars page → Vehicle shape: Icon/Outline/Both).
- [x] `state!` write acknowledgements + `get:` polling (switch UI can no longer
      go stale).
- [x] Input: WebView real clicks, `WM_LBUTTONDOWN`, `WM_PARENTNOTIFY`, LL hook,
      8 ms button poller. One press, one action (300 ms dedupe window).
- [x] Data directory `C:\Nexus\` (key.txt, CoreRR.cfg, logs\).
- [x] Identity cache per key (`id.txt`) — no more false HWID alerts.
- [x] World scan: 111 dictionaries, 8k+ entities, 3k+ positioned.
- [x] Payload CRC + debugger refusal (anti-crack), auto-updater skeleton.

## 1. Correctness pass (highest priority)

- [x] 1.1 Warning-free build: `game_focused`, `label_place`, `localtime/time/strftime`,
      `ConvertSidToStringSidA` all properly declared (0 C4013).
- [x] 1.2 Toggle latency: the `state!` ack applies on arrival and every action
      fires a `get:` immediately after; verified by probe + live state frame.
- [x] 1.3 Switch paint: was sibling-order dependent (`input:checked + i.sw`); now
      `label.row:has(input:checked) i.sw`, proven with a stylesheet render test.
- [x] 1.4 Vehicle distance under the marker/outline.
- [x] 1.5 Detach instead of exit: the game closing leaves the overlay running,
      clears every cached world address (`game_clear()`) and waits for the next
      attach.
- [x] 1.5b Log rotation: every log file rotates to `<name>.1` past 512 KB,
      checked at most every 5 s.

## 2. Aimbot & combat

- [x] 2.1 RCS: closed loop on the measured pitch climb, class-agnostic.
- [x] 2.1b RCS horizontal: same closed loop on the heading, converted through
      FOV/width; ±24 px clamp.
- [x] 2.2 Weapon-aware aim: item name -> class; class sets effective range and
      bone (shotgun/pistol -> chest, melee -> body).
- [x] 2.3 Lock: releases at 2.2x FOV instead of locking forever.
- [x] 2.3b Re-pick: double-tap the aim key clears the lock and drops the aim
      point; the picker then takes the best target from scratch.
- [x] 2.4 Multipoint hitbox: 5-sample lattice around the chosen bone on the body
      plane, LoS-filtered, nearest-to-crosshair wins, `aa_multipoint_scale` sizes it.
- [x] 2.5 Humanization: amplitude slider, applied to the emitted counts and only
      while the error is still above 6 px so a converged aim does not shake.
- [x] 2.6 Target line: crosshair to the published aim point, `show_target_line`.
- [x] 2.7 Knocked/downed filter: aim skips `dead` targets, ESP dims and tags them.
- [x] 2.8 Silent aim: `silent_aim` toggles the click redirect at the target's
      head; `silent_hitchance` (5-100 %) makes a percent of shots use the real
      crosshair so the aim reads human. Direct 3D aim rides the existing
      rotation-input writer behind `direct_aim`.
- [x] 2.8b Direct 3D aim: writer exists and is gated behind `direct_aim`; needs
      a live in-game validation run before it is trusted in a preset.

## 3. Player ESP

- [x] 3.1 Skeleton (line width configurable), 2D box, names, distance, weapon,
      armor, crouching.
- [x] 3.2 Health bars: three styles (rail / under-bar / segmented pips).
- [x] 3.3 Per-role profiles: `dist_cop` / `dist_robber` / `dist_citizen` give each
      category its own render range (0 = inherit the global ESP range).
- [x] 3.4 Off-screen arrows: `arrow_size` + `arrow_inset` keys and sliders.
- [x] 3.5 Snaplines clamped to `snapline_radius` around the crosshair.
- [x] 3.6 Corpse marker: ground cross at a dead body, `show_corpse_mark`.
      (No `BodyBagModel` exists in the current dump, so the dead flag is the
      source instead of a bodybag entity.)
- [x] 3.7 Knockout tag: `DOWN` label on revivable players, `show_knockout`.
- [x] 3.8 ESP text size: `esp_font` slider (8-18 px) drives player labels,
      vehicle labels, loot pills and arrow distances.
- [x] 3.8b Text halo: 4 passes -> 2 diagonal passes (40 % fewer DrawTextLayout
      calls per label, same read at ESP sizes).

## 4. Radar

- [x] 4.1 2D radar, range, rotate-with-view, blip styles.
- [x] 4.2 World markers on the radar keep their ESP category colour (dimmed).
- [x] 4.3 Knocked contacts draw as a hollow ring; `radar_marker_size` scales dots.
- [x] 4.4 Radar position: drag pad writes `radar_x` / `radar_y` (HUD pixels),
      renderer honours them; marker size done earlier.
- [x] 4.4b Radar background opacity: `radar_bg` 0-80 %, 0 leaves the game map
      visible.

## 5. World / loot / vehicles / plots

- [x] 5.1 Category scan: containers, doors, dropped loot, vehicle loot,
      loot nodes, storages, plot containers, safe/location/builder doors,
      crypto + all workbench flavours, first-aid, cop boxes, cash nodes,
      plot loot, cargos.
- [x] 5.2 Rarity ramp (5 tiers) + per-category colours for the 20 prop kinds;
      `loot_min_value` gates value-bearing items.
- [x] 5.3 Container `IsEmpty` (0x38) read; `hide_empty_containers` drops them.
- [x] 5.4 Cars/helicopters: owner role + smoothed speed (km/h) in the label.
- [x] 5.4b Engine + owner: `car_owner` shows the owner nickname (CharacterOwner
      -> OwnerNickname) and the engine state in the vehicle label; trunk/cargo
      contents are the trunk inventory chain (`VehicleTrunkModel.Inventory` 0x20)
      and stay behind the plot-panel task.
- [x] 5.5 Vehicle distance under the outline.
- [x] 5.6 Local-vehicle suppression: `hide_local_vehicle` skips the car you sit in
      (id compared against the local player's `vehicle_id`).
- [x] 5.7 Nearest-plot: walks `_plots` (0xE8), position from
      `PlotDescription.Position` (Vector3 at 0x10), owner from
      `PlotData.OwnerPublicId` (0x28). Panel renders owner + distance.
- [x] 5.8 Bodybag markers dropped: no `BodyBagModel` in the dump; corpses are
      covered by the player death marker instead.

## 6. Camera & misc

- [x] 6.1 Camera ESP (model cameras found in the scan).
- [x] 6.2 Cameras and alarms carry state: `CameraModel._isBroken` (0x10) and
      `SecurityAlarmModel._isHacked` (0x20), shown as label + colour.
- [x] 6.3 Free camera: `freecam_on` + `freecam_speed` + `freecam_key`; WASD /
      Space / Ctrl move, Shift boosts, writes the camera model position.
- [x] 6.4 FOV changer: `fov_change` slider 0-160 deg, applied via `game_cam_fov()`
      (0 restores the game's own value); logged as `fov=` on change.
- [x] 6.5 Instant loot: walks `_containerInventories` (0x168) and clears the
      per-slot revealed flag; `instant_loot` toggle, logs `instant_loot=`.
- [x] 6.6 Door toggle: `game_door_toggle()` finds the nearest door within 6 m
      and writes `IsRequested` on its `OpenCloseRequestModel` (0x48). The paired
      `Request` singleton needs IL2CPP static resolution, so the first in-game
      run validates it.
- [x] 6.7 Player list: roster posted with telemetry (`roster[]`), floating window
      with filter, role/clan/party colouring; `show_player_list` + `player_list_key`.

## 7. Menu & UX

- [x] 7.1 Cycle controls replace native selects (host cannot deliver native
      popups) — 9 converted.
- [x] 7.2 RCS page moved out of Risky.
- [x] 7.3 Page order: Aim, Players, Labels, Loot, World, Radar, Colors,
      Environment, RCS, Risky; Aim is the default tab and matches the visible
      section.
- [x] 7.4 Presets: PvP / Farm / Quiet in the header, verified applying 14 keys
      in one click.
- [x] 7.5 Menu weight: dropped two unused embedded font weights (-243 KB of HTML,
      overlay 3.81 MB -> 3.57 MB, loader 4.53 MB -> 4.29 MB).

## 2c. v2 core fixes (current wave)

- [x] v2.1 Toggle paint: explicit `row.on` class (no deferred `:has()`), set on
      every path that changes `checked`.
- [x] v2.2 Click-chain repair: TDZ crash in the trace line removed; every click
      now logs `dbg:resolve` naming what it landed on.
- [x] v2.3 `state!` wire format fixed (separator colon), page accepts both.
- [x] v2.4 Renderer crash recovery: `Wv2FailCb` reloads the page.
- [x] v2.5 Game validation: detach + clean state on exit, `game exited - waiting`
      in the console, auto re-attach when the game returns.

## 8. Stability

- [x] 8.1 Frame budget: the render loop measures its own frame time (8-sample
      average) and widens the sleep when frames exceed 14/24 ms, and when the
      compositor is not ready.
- [x] 8.2 WebView crash recovery: `Wv2FailCb` reloads the page and logs it.
- [x] 8.3 Crash reporting: `crash.log` beside the other logs (module + RVA +
      symbolized stack), and one `client_crash` report per fault with the module
      and RVA in the detail string.

## Shipped so far

Vehicle outline ESP (1.4 partial), warning fixes (1.1), RCS closed loop (2.1),
aim lock release (2.3), extended world categories (5.1).

## Definition of done (per task)

1. `build_port.bat` and `build_loader.bat` → `BUILD_OK`, warnings-only diff is
   empty for the files touched.
2. The feature has a visible effect on the live game or a unit-style probe.
3. `C:\Nexus\logs\` shows the expected counts/values.
4. Menu row exists, key bound, default sane, and survives `Nexus.ini` missing.
