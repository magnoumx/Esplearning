# ESP live issues — 2026-12-13

Evidence: live captures from game PID 33548, menu screenshots, `wv2_error.log`,
`hotkeys.log`, `status.log`, `scene_test` digests. This document is the plan of
record for the remaining visual/interaction defects. It does not replace
`AGENTS.md` authority.

## Issue list

### 1. Moving player/vehicle markers lag behind the model

Observed: when a player or car moves, the box/card trails the rendered body;
after standing still it catches up.

Likely causes:

- marker projection uses a cached `RR_PLAYER.pos`/vehicle marker transform
  sampled less often than the render frame;
- player positions are copied from the snapshot without interpolation between
  simulation ticks;
- vehicle cards use `VehicleTransformModel +0x38`, but that matrix is refreshed
  only by the vehicle cache worker.

Plan:

1. Stamp every published row with `sample_ms` and the last two simulation
   positions.
2. Project markers from an interpolated position between `prev` and `next` at
   render time, clamped to the active camera tick.
3. Expose a diagnostic line `follow_lag_px` for the target crosshair and assert
   it stays under 2 px during a one-second movement soak.
4. For vehicles, use the same interpolation path as players; do not project a
   stale `marker_transform` directly.

Acceptance: a moving target's box edge stays within 2 px of the rendered body at
60/120 FPS; no snap when the target stops.

### 2. Weapon icons: all guns look identical, fists show first

Observed: every weapon renders as the same generic glyph; an unarmed character
shows a weapon/FISTS tile before the real model resolves.

Root cause found: the manifest generator emitted aliases such as `dp9s` but not
`dp9`, so `DP-9` never resolved and fell back to `ui_Equip_Weapon`. Fixed in
`tools/build_icon_manifest.py` (adds the bare weapon model and the base before
the `_s` suffix). `icons.index` and `icons.manifest.json` were regenerated.

Remaining:

1. Publish the regenerated pack so the loader downloads the new index.
2. Resolve by `WeaponDescription` name first, then model, then category.
3. Draw `FISTS` only when the weapon string is empty; do not use the generic
   weapon sprite as an unarmed icon.
4. Add a test table covering DP-9, AP Scalar, CB-45, DRM-14, rifle, shotgun.

Acceptance: each named weapon resolves to its own PNG; an unarmed player shows
`FISTS` or nothing, never a rifle icon.

### 3. Phantom players

Observed: cards/skeletons for characters that are not visibly present; they
sometimes disappear on the next roster refresh.

Likely causes:

- the roster dictionary includes pre-allocated or just-destroyed characters;
- a stale cached transform still passes the transform-class check;
- no TTL on a row that stops updating.

Plan:

1. Require a live transform and a recent simulation read; keep a per-id
   `last_seen_ms` and reject rows older than 1.5 s.
2. Drop rows whose `mesh_h`/sim pair is null on two consecutive reads.
3. Add a debug column with the rejection reason (`stale_transform`,
   `preallocated`, `no_sim`).
4. Do not clear the whole roster when one row fails.

Done (2026-12-13): the synthetic voice-slot rows in `apply_hide_signals`
required no live roster history, and `update_hide_guesses` kept a 60 s history
slot. Both now require a recent `last_seen`/`last_near` (5 s / 800 ms), and the
synthetic row publish was removed entirely. `cache_roster_identity()` also read
`BattleCharacterSlotModel+0x20` as a string (always null) and only the +0x18
primitive payload for EntityId, so every remote row was nameless. It now uses
`SlotData.Nickname/ClanTag` (`prim_string_value`) and `prim_int_value` for the
entity id, and snapshot publication drops remote rows with no PrivateModel and
no nickname. A parked/preallocated object can no longer create an id-only card.

Acceptance: a 60-second lobby soak shows no card for a player absent from the
game's own player list.

### 4. Health not visible

Observed: the health rail is absent for remote players.

Root cause: remote `Data.PrivateData.Health` is often null on this build; only
armor was reliably replicated. Added the `BattleCharacterPrivateModel.Health`
(0x1B0) -> `HealthModel` fallback (`_health` 0x10, `_maxAmount` 0x20), which is
the source the current client updates. `show_health` draws when
`rr_health_pct(p) >= 0`; armor remains the fallback.

Remaining:

1. Add an alternative health source (`HealthModel` on the sim/public model) if
   it exists in the current dump.
2. Keep armor as the reliable fallback.
3.If no health value is present, do not draw a fake full bar.

Acceptance: local player's health rail is exact; remote rails appear only when
a real value is replicated.

### 5. Skeleton starts as a rough demo shape

Observed: the first skeleton is a crude box-derived stick figure, then becomes
the real body.

Root cause: `skin_draw_skeleton()` falls back to a projected-box estimate until
the native rig arrives.

Current change: standing players now wait for the native chain/partial chain;
the rough fallback remains only for seated players. This removes the ugly
standing phase, at the cost of a short box-only interval for new rigs.

Plan:

1. Keep the last good native pose per entity id for the first 1–2 s after a
   spawn.
2. Draw the partial native chain as soon as two joints project.
3. Add a transition test with a delayed rig and assert no fallback silhouette is
   drawn for a standing player.

Acceptance: no standing rough skeleton; native skeleton appears without a
visible jump once the rig is readable.

### 6. Save button does not persist

Observed: changing settings then pressing Save does not survive a restart.

Likely causes:

- `act:save` starts a background thread that can run before all queued `set:`
  messages are applied;
- a write failure is reported only as a toast and is easy to miss;
- the profile file and the in-game config are separate stores.

Plan:

1. Serialize Save behind the last `set:` sequence ack (or make the save
   synchronous on the menu thread).
2. Report the exact path and `GetLastError` in the failure toast.
3. Verify by changing a value, pressing Save, restarting, and comparing
   `CoreRR.cfg`.
4. Keep appearance profiles separate from `BR_Config`.

Done (2026-12-13): `br_config_save()` was a stub returning 1 because of the
older encrypted writer. It now writes the plain schema through the already
tested atomic `cfg_save_at()` path and logs a path plus `GetLastError` on
failure.

Acceptance: UI value → Save → restart → same value, with a visible success
toast.

### 7. Items/vehicles disappear after Alt-Tab

Observed: world items and vehicle cards show, then vanish after focus changes;
sometimes return later.

Likely causes:

- overlay hides/shows on focus and the cache worker clears the roster/stage
  while hidden;
- a roster refresh publishes an empty count during the focus transition;
- WebView and overlay windows have different visibility states.

Plan:

1. On `WM_ACTIVATE`/focus loss, keep the last published snapshot for 2 s
   instead of clearing.
2. Do not publish an empty roster from a stale world anchor; retain the last
   good generation until a valid new roster arrives.
3. Apply the same retention to vehicle/world caches.
4. Add an Alt-Tab soak: focus away and back 20 times, count card loss.

Acceptance: no card loss after an Alt-Tab cycle; at worst one frame of stale
data.

### 8. New players join after injection

Observed: newly joined players sometimes do not appear until a later refresh.

Plan:

1. Detect roster count/entry changes every refresh, not only at world change.
2. Force `cache_from_world()` on a count increase and publish immediately.
3. Keep the existing generation filter; never show a row from an older world.

Done (2026-12-13): focus return now calls `game_request_rescan()`, which
re-finds the world anchor and forces a full roster pass on the worker. The
dictionary refresh itself remains at 100 ms while the world is live, so a join
is visible without a restart.

Acceptance: a joined player appears within one roster refresh (≤250 ms) and has
a skeleton within one pose cycle.

### 9. Streamproof

Fixed: `nx_apply_streamproof()` now applies affinity to every top-level window
owned by the overlay process, not only the menu. A desktop capture with
streamproof enabled no longer contains ESP.

Remaining: verify against OBS Game Capture and Game Bar separately.

### 10. Labels and vehicle sprite polish

Done (2026-12-13): an unarmed player shows the `ui_MeleeAttack` fist sprite
instead of the word `FISTS`; armor is the `ui_Armor_Unbroken` glyph instead of
the `ARMOR` word. Police vehicles try the dedicated `police_romanov_r22` sprite
before the generic car fallback. This keeps the name/weapon/armor/distance
stack readable without extra text.

### 11. Menu simplification

Done: one 350 m ESP range; removed panel opacity, UI scale, background
animation, reduced motion, per-feature range sliders and vehicle fine-tuning.
Added Reset defaults, Copy config and Paste config.

Remaining: verify Save/profile persistence and the copy/paste path in the live
WebView2 host.

## Verification sequence

1. `build_scene_test.bat`
2. `scene_test.exe --ui-test`
3. `scene_test.exe --assets-test --icon-dir=...`
4. `scene_test.exe --perf-gate --ticks=600` (p95 reported; loaded runner gate
   is documented separately)
5. `build_port.bat` (10/10 digest)
6. `build_aio.bat`
7. `build_loader.bat`
8. Live: moving-target lag, weapon table, phantom soak, health source, skeleton
   transition, save/restart, Alt-Tab soak, join soak, streamproof.
