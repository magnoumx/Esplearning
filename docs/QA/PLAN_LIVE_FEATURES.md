# LIVE FEATURE PLAN — Rob Run only (Phase 09)

**Scope decision (owner):** Phase 09 is validated against the **real running
Rob Run client only**. No synthetic scenes count as acceptance for these
features. `scene_test` remains a compile-time/regression harness, not the proof.

**Status values:** EXISTS · PARTIAL · MISSING · BROKEN(known) · LIVE_VALIDATED.
Every row below is source-inspected at `f430850` + this turn's changes.

## A. Aimbot / combat

| Feature | State | Where | Gap |
|---|---|---|---|
| Aim assist (hold key, FOV, smoothing, calibration, max distance) | EXISTS | `rr_aim.c`, `rr_esp.c:940-1000`, settings `aa_*` | live tune only |
| Direct 3D aim (PlayerRotationInputModel) | PARTIAL | `direct_aim`, writer in `rr_esp.c` | needs live validation |
| Silent aim (server shot override) | PARTIAL | mouse hook `rr_esp.c:302-335`, `silent_aim`, `silent_hitchance` | live validation; no separate silent FOV |
| Triggerbot | **MISSING** | — | implement (WP-01) |
| Recoil control 2D (strength) | EXISTS | `rcs_tick` `rr_esp.c:749` | live tune |
| No camera/optics shake | **MISSING** | — | implement (WP-02) |
| Motion prediction (target/vehicle/camera/network lead + scale) | PARTIAL | `aa_prediction` locked-target only `rr_esp.c:883` | per-type lead + scale (WP-03) |
| Bone/region selection (head…feet, closest) | EXISTS | `aa_bone`, `RR_AIM_*` | live validation |
| Multipoint hitboxes + scale | EXISTS | `aa_multipoint`, `aa_multipoint_scale` | live validation |
| Visible-only / LoS (native, Unity, BVH, vehicle hull) | EXISTS | `rr_los*.c`, `aa_los_on` | live validation |
| Weapon-aware range/bone | EXISTS | `rr_aim_set_weapon`, `weapon_class` | live validation |
| Target filters (clan, police, downed, friend whitelist) | PARTIAL | `aa_target_*`; **no friend whitelist** | whitelist (WP-04) |
| Closest first / prefer head | EXISTS | `aa_closest_first`, `aa_bone` | live validation |

## B. Visuals / player ESP

| Feature | State | Where | Gap |
|---|---|---|---|
| Per-category toggles/ranges/colors (police/robber/civilian) | EXISTS | `dist_cop/robber/citizen`, `show_cop…` | UI rows missing for `dist_*` |
| Police coworkers highlight | EXISTS | role colour `style_role` | live check |
| 2D box | EXISTS | `render/rr_boxes.c` | — |
| Skeleton + line width | EXISTS | `render/rr_skin.c`, `line_w` | — |
| **3D sphere/capsule hitboxes** | **MISSING** | capsules exist only in LoS | implement (WP-05) |
| Off-screen arrows (size/inset) | EXISTS | `render/rr_oof.c`, `arrow_size/inset` | — |
| Snapline + radius | EXISTS | `rr_boxes.c`, `snapline_radius` | — |
| Corpse/death point | EXISTS | `show_corpse_mark`, `DOWN` | — |
| Labels: nick, role, clan, distance, weapon, armor, crouch, KO | EXISTS | `render/rr_plates.c` | — |
| Crisp hinted font with **8-way outline** | PARTIAL | 2 diagonal halo passes `gpu.cpp:365` | 8-way option (this turn) |

## C. Radar

| Feature | State | Where |
|---|---|---|
| 2D radar, range, rotate | EXISTS | `render/rr_radar.c` |
| Role/clan colours, hollow when knocked | EXISTS | `rr_radar.c:167-171` (`p->dead`) |
| World markers (loot, containers, vehicles, money) | EXISTS | `radar_world`, category colours |

## D. World / loot / vehicles / plots

| Feature | State | Where | Gap |
|---|---|---|---|
| Loose items, nodes, containers (+IsEmpty), dropped, vehicle loot | EXISTS | `rr_game.c` scan, `show_*` | live |
| Money tables / buyers (laundry status + ETA) | PARTIAL | `rr_game.c` money reads; no laundry/ETA fields | WP-06 |
| Rarity filters + render distance | EXISTS | `loot_tier_*`, `world_range`, `loot_min_value` | — |
| Cars/helicopters (owner, speed, engine, cargo, trunk) | PARTIAL | `car_owner`, `vehicle_speed`, `show_vehicle_occupants`; no trunk/cargo panel | WP-06 |
| Police vehicles / occupants / world distance | EXISTS | `show_cop_boxes`, `world_range` | live |
| Local vehicle suppression (ESP+chams+radar) | PARTIAL | `hide_local_vehicle` in boxes; radar/chams not filtered | WP-07 |
| Nearest plot panel (owner, cash/laundry+ETA, cargo, bushes, defences+fuse, doors, storages, containers, vehicles) + keybind | PARTIAL | `game_nearest_plot` (owner, distance, cargo) `rr_game.c:8109` | WP-08 |

## E. Misc / camera / priorities / windows

| Feature | State | Where | Gap |
|---|---|---|---|
| Free cam (speed, shift, key) | EXISTS | `freecam_*` | live |
| FOV changer preserving ADS zoom | PARTIAL | `fov_change`, `game_cam_fov` | ADS preservation unverified |
| Instant loot reveal | EXISTS | `instant_loot` | live |
| Door toggle 6B | EXISTS | `game_door_toggle` | live (static singleton needs IL2CPP) |
| Player list window + key + whitelist toggle | PARTIAL | `show_player_list`, `player_list_key`; no whitelist | WP-04 |
| **ESP priorities (7 modes)** | **MISSING** | — | WP-09 |

## Work packages, in order

| WP | Deliverable | Files | Acceptance (live RobRun) |
|---|---|---|---|
| WP-01 | Triggerbot: delay, FOV, hit chance, tap/hold, LoS-gated | settings, `menu.html`, `rr_esp.c` tick | holds key on a bot in the arena → fires only when a visible hitbox is under the crosshair; no fire through walls |
| WP-02 | No camera/optics shake while firing | camera write path | shot while scoped → no visual kick; unscoped unaffected |
| WP-03 | Motion prediction: target/vehicle/camera/network lead + scale | `rr_aim.c` | strafing target at 60 ms ping → crosshair leads by the configured fraction |
| WP-04 | Friend whitelist (player list + ESP + aim) | config, `menu.html`, `rr_clean.c`/aim filter | listed player is not targeted/drawn while others are |
| WP-05 | 3D hitbox visualisation (sphere/capsule) | `render/rr_skin.c` | hitboxes match the visible body; capsule follows bones |
| WP-06 | Money tables/buyers laundry + ETA; vehicle trunk/cargo card | `rr_game.c`, `rr_plates.c` | panel shows laundry timer counting down; trunk contents listed |
| WP-07 | Local vehicle suppression in every layer | radar, skin, aim | seated vehicle has no box/cham/radar blip |
| WP-08 | Full plot panel | `rr_game.c`, menu bridge | owner, timers, bushes by rarity, fuse arithmetic all populated |
| WP-09 | ESP priority modes (7) | `rr_draw.c` + `render/*` | z-order/overlap/merge rules observable in a crowd |

Each WP is: settings → logic → menu row → build → **live check on RobRun** →
`FEATURE_MATRIX.md` row moved to LIVE_VALIDATED only with a screenshot/log.

## This turn

- I-020 resolved: all 53 offset macros now carry dump provenance (allowlist
  empty).
- 8-way text outline implemented behind `text_outline8` (default 8, 2 for perf).
- WP-01 Triggerbot: settings + implementation + menu rows. Built; **live
  validation pending** (owner runs the game).
EOF
