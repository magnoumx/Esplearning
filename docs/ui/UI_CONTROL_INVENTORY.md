# UI Control Inventory — production menu vs `menu_bridge.h`

**Phase:** UI-01 (inventory only; production menu unchanged)
**Source branch:** `qa/phase00-baseline` @ `24e9166` (design branch `design/nexus-visual-system-v2` fetched read-only)
**Files read:** `2_src_port/menu.html` (905,920 bytes), `2_src_port/menu_bridge.h` (181 settings), `2_src_port/menu_webview.cpp`, `2_src_port/config_table.c`
**Evidence commands:** see §9; counts reproducible with `python tools/ui_inventory.py`

## 1. Headline numbers (measured)

| Item | Count | How measured |
|---|---|---|
| Settings in `BR_SETTINGS` | **181** | `menu_bridge.h`, `X(...)` entries, hex defaults included |
| Keyed DOM elements in `menu.html` | **151** | `<input data-key>` 139, `<button class="cycle" data-key>` 12 |
| Unique keys bound in the page | **148** | 3 keys duplicated: `aa_target_clan`, `aa_target_police`, `radar_on` |
| Keys with **no** control and **no** bind button | **27** | §7 |
| Keys reachable only through a key-bind button | **6** | `aa_key`, `hk_overlay`, `hk_menu`, `hk_panic`, `trigger_key`, `plot_key` |
| Color channels | **21** | `data-color` 0–20, `col:<idx>:r,g,b` |
| Key-bind buttons | **6** | 5 with `data-bind`, plus `#bind` special-cased for `aa_key` |
| Global action controls | **6** | Save, Load, Close, Roster close, Search filter, Clean everything |
| Embedded fonts | **6 @font-face, 807 KB base64** | `menu.html` (`Chakra Petch`, `Barlow`) |

Static mapping claim: `scene_test.exe --ui-test` → `keys=181 clamped_checks=362 roundtrip_checks=181 unknown=1 propagated=6/6 drift=0` (run 2026-12-01, exit 0). That test proves the C table clamps and round-trips; it does **not** exercise the WebView2 host or the page's ack path.

## 2. Page ↔ host protocol (as implemented)

`menu_webview.cpp` `msg_cb()` accepts one string per message, split at the first `:`.

| Direction | Message | Meaning | Evidence |
|---|---|---|---|
| page → host | `set:<key>:<value>:<seq>` | write one integer setting, clamped host-side; reply ack + full state | `menu_webview.cpp:352-374`; page `commitKey()` |
| page → host | `col:<index>:<r>,<g>,<b>` | live colour channel (0–20), no ack | `menu_webview.cpp:377-385` |
| page → host | `act:save` / `act:load` | persist / reload `CoreRR.cfg`; save replies toast on a thread | `:424-447` |
| page → host | `act:reinstall`, `act:paste` | host paths exist; **page never sends them** | `:426-433`, `:388-403` |
| page → host | `clean:auto` | environment cleaner thread, report + toast | `:449-493` |
| page → host | `hello:` | page ready; host arms mouse hook, replies `state:` + `telem:` | `:524-535` |
| page → host | `get:` | polling fallback, replies `state!` | `:512-519` |
| page → host | `close:` | hide menu | `:520-522` |
| page → host | `drag:<sx>,<sy>,<dx>,<dy>` / `dragend:` | window move from header drag | `:495-511` |
| page → host | `friend:add|<remove>:<name>` | whitelist file write; reply `ack:friend:...` | `:395-400`; **page never sends it** |
| page → host | `auth:<key>` / `auth:report` | licence key entry; **page never sends it** | `:421-426` |
| host → page | `state:<json>` | full config snapshot; pending keys are preserved for 1.5 s | `build_state_json()`; page `applyState()` |
| host → page | `state!:<json>` | same snapshot, applied immediately (after ack) | page `applyState(isAckPush)` |
| host → page | `ack:<key>:<ok>:<stored>:<seq>` | commit result; stale `seq` is ignored; failure shows toast and reverts | page `dispatch()` ack branch |
| host → page | `telem:<json>` | pid/targets/los + roster (id, name, role, dist, hp, dead, clan, party) | `build_telem_json()` |
| host → page | `toast:<kind>|<text>`, `clean:`, `roster:<0|1>`, `hitf:<fx>,<fy>` | notifications, cleaner output, roster toggle, synthetic hit | page `dispatch()` |

**Ack semantics the new UI must keep:** the page applies the click optimistically (`commitKey` → `pendingSet`), then the host's `ack` with the authoritative stored value wins; a newer click (`seq`) supersedes an older ack; `state:` frames younger than 1.5 s do not overwrite a pending key; a failed write reverts to `stored` or the previous value and toasts. No success is shown before `ack`.

**Why `hitf:` exists:** WebView2 in a topmost tool window sometimes eats pointer events; the host hit-tests and posts fractional coordinates, and the page re-dispatches them (tabs, checkboxes, ranges) with a 120 ms de-duplication window.

## 3. Per-tab controls

The tables below are generated from the DOM, cross-checked against `BR_SETTINGS`. Each row is static-source verification: key exists, default/range exist, markup exists. Host execution of these rows is **NOT TESTED** (no WebView2 host session in UI-01).

### Players — Master

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Player ESP | `master_player` | checkbox | 1 [0..1] | checked | — | — | `set:master_player:<v>:<seq>` | ack:master_player:<ok>:<stored>:<seq> |
| Look & chams | `master_look` | checkbox | 1 [0..1] | checked | — | — | `set:master_look:<v>:<seq>` | ack:master_look:<ok>:<stored>:<seq> |
| Fight mode | `fight_mode` | checkbox | 0 [0..1] | unchecked | — | suppresses master_world/loot/radar in draw | `set:fight_mode:<v>:<seq>` | ack:fight_mode:<ok>:<stored>:<seq> |

### Players — Visibility

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Enable overlay | `enabled` | checkbox | 1 [0..1] | checked | — | — | `set:enabled:<v>:<seq>` | ack:enabled:<ok>:<stored>:<seq> |
| Show own character | `show_self` | checkbox | 0 [0..1] | unchecked | — | — | `set:show_self:<v>:<seq>` | ack:show_self:<ok>:<stored>:<seq> |
| Clan members | `show_clan` | checkbox | 1 [0..1] | checked | — | — | `set:show_clan:<v>:<seq>` | ack:show_clan:<ok>:<stored>:<seq> |
| Police coworkers | `show_police` | checkbox | 1 [0..1] | checked | — | — | `set:show_police:<v>:<seq>` | ack:show_police:<ok>:<stored>:<seq> |
| Party members | `show_party` | checkbox | 1 [0..1] | checked | — | — | `set:show_party:<v>:<seq>` | ack:show_party:<ok>:<stored>:<seq> |

### Players — Rendering

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Boxes | `show_box` | checkbox | 1 [0..1] | checked | — | enable ⇒ master_player=1 (config_table.c) | `set:show_box:<v>:<seq>` | ack:show_box:<ok>:<stored>:<seq> |
| Skeleton | `show_skeleton` | checkbox | 0 [0..1] | checked | — | enable ⇒ master_look=1 (config_table.c) | `set:show_skeleton:<v>:<seq>` | ack:show_skeleton:<ok>:<stored>:<seq> |
| Head marker | `show_head` | checkbox | 1 [0..1] | checked | — | enable ⇒ master_player=1 (config_table.c) | `set:show_head:<v>:<seq>` | ack:show_head:<ok>:<stored>:<seq> |
| Chams | `cham_on` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_look=1 (config_table.c) | `set:cham_on:<v>:<seq>` | ack:cham_on:<ok>:<stored>:<seq> |
| Cham opacity | `cham_alpha` | range | 30 [5..100] | 30 % |  % | enable ⇒ master_look=1 (config_table.c) | `set:cham_alpha:<v>:<seq>` | ack:cham_alpha:<ok>:<stored>:<seq> |

### Players — Vehicles

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Vehicle chams | `vehicle_chams` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:vehicle_chams:<v>:<seq>` | ack:vehicle_chams:<ok>:<stored>:<seq> |
| Vehicle markers | `show_vehicle_markers` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_vehicle_markers:<v>:<seq>` | ack:show_vehicle_markers:<ok>:<stored>:<seq> |
| Vehicle occupants | `show_vehicle_occupants` | checkbox | 0 [0..1] | unchecked | — | — | `set:show_vehicle_occupants:<v>:<seq>` | ack:show_vehicle_occupants:<ok>:<stored>:<seq> |
| Vehicle owner + speed | `car_owner` | checkbox | 1 [0..1] | unchecked | — | — | `set:car_owner:<v>:<seq>` | ack:car_owner:<ok>:<stored>:<seq> |
| Hide my vehicle | `hide_local_vehicle` | checkbox | 1 [0..1] | checked | — | — | `set:hide_local_vehicle:<v>:<seq>` | ack:hide_local_vehicle:<ok>:<stored>:<seq> |
| Free camera | `freecam_on` | checkbox | 0 [0..1] | unchecked | — | — | `set:freecam_on:<v>:<seq>` | ack:freecam_on:<ok>:<stored>:<seq> |
| Free cam speed | `freecam_speed` | range | 40 [5..400] | 40 | — | — | `set:freecam_speed:<v>:<seq>` | ack:freecam_speed:<ok>:<stored>:<seq> |
| Body silhouettes | `vehicle_icons` | checkbox | 1 [0..1] | unchecked | — | only drawn with show_vehicle_markers; label mode vehicle_label | `set:vehicle_icons:<v>:<seq>` | ack:vehicle_icons:<ok>:<stored>:<seq> |
| Vehicle shape | `vehicle_shape` | cycle | 1 [0..2] | Outline | — | — | `set:vehicle_shape:<v>:<seq>` | ack:vehicle_shape:<ok>:<stored>:<seq> |
| Vehicle label | `vehicle_label` | cycle | 0 [0..2] | Icon + name | — | enable ⇒ master_world=1 (config_table.c) | `set:vehicle_label:<v>:<seq>` | ack:vehicle_label:<ok>:<stored>:<seq> |

### Players — Ranges

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| ESP range | `max_distance` | range | 30000 [0..200000] | 30000 (300×100) m |  m | — | `set:max_distance:<v>:<seq>` | ack:max_distance:<ok>:<stored>:<seq> |
| Skeleton range | `skel_distance` | range | 15000 [0..200000] | 15000 (150×100) m |  m | — | `set:skel_distance:<v>:<seq>` | ack:skel_distance:<ok>:<stored>:<seq> |
| Name range | `name_distance` | range | 6000 [0..200000] | 6000 (60×100) m |  m | — | `set:name_distance:<v>:<seq>` | ack:name_distance:<ok>:<stored>:<seq> |
| Weapon range | `detail_distance` | range | 4000 [0..200000] | 4000 (40×100) m |  m | — | `set:detail_distance:<v>:<seq>` | ack:detail_distance:<ok>:<stored>:<seq> |
| Line width | `line_w` | range | 1 [1..4] | 1 px |  px | — | `set:line_w:<v>:<seq>` | ack:line_w:<ok>:<stored>:<seq> |
| 8-way text outline | `text_outline8` | checkbox | 1 [0..1] | checked | — | — | `set:text_outline8:<v>:<seq>` | ack:text_outline8:<ok>:<stored>:<seq> |
| No camera shake | `no_shake` | checkbox | 0 [0..1] | unchecked | — | — | `set:no_shake:<v>:<seq>` | ack:no_shake:<ok>:<stored>:<seq> |
| ESP priorities | `esp_priority` | cycle | 0 [0..7] | Default | — | annotation density; modes 1-7 change stacking | `set:esp_priority:<v>:<seq>` | ack:esp_priority:<ok>:<stored>:<seq> |
| Friend whitelist | `friends_on` | checkbox | 1 [0..1] | checked | — | — | `set:friends_on:<v>:<seq>` | ack:friends_on:<ok>:<stored>:<seq> |
| Hitboxes | `show_hitbox` | checkbox | 0 [0..1] | unchecked | — | opt-in layer; hitbox_style selects shape | `set:show_hitbox:<v>:<seq>` | ack:show_hitbox:<ok>:<stored>:<seq> |
| Hitbox style | `hitbox_style` | cycle | 0 [0..1] | Sphere | — | — | `set:hitbox_style:<v>:<seq>` | ack:hitbox_style:<ok>:<stored>:<seq> |
| Plot panel | `plot_panel` | checkbox | 0 [0..1] | unchecked | — | — | `set:plot_panel:<v>:<seq>` | ack:plot_panel:<ok>:<stored>:<seq> |
| Vehicle trunk | `show_vehicle_trunk` | checkbox | 1 [0..1] | checked | — | — | `set:show_vehicle_trunk:<v>:<seq>` | ack:show_vehicle_trunk:<ok>:<stored>:<seq> |
| Buyer cash | `show_buyer_cash` | checkbox | 1 [0..1] | checked | — | — | `set:show_buyer_cash:<v>:<seq>` | ack:show_buyer_cash:<ok>:<stored>:<seq> |

### Labels — Text lines

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Names | `show_name` | checkbox | 1 [0..1] | checked | — | enable ⇒ master_player=1 (config_table.c) | `set:show_name:<v>:<seq>` | ack:show_name:<ok>:<stored>:<seq> |
| Held weapon | `show_weapon` | checkbox | 1 [0..1] | checked | — | enable ⇒ master_player=1 (config_table.c) | `set:show_weapon:<v>:<seq>` | ack:show_weapon:<ok>:<stored>:<seq> |
| Distance | `show_distance` | checkbox | 1 [0..1] | checked | — | enable ⇒ master_player=1 (config_table.c) | `set:show_distance:<v>:<seq>` | ack:show_distance:<ok>:<stored>:<seq> |
| Armor | `show_armor` | checkbox | 1 [0..1] | checked | — | enable ⇒ master_player=1 (config_table.c) | `set:show_armor:<v>:<seq>` | ack:show_armor:<ok>:<stored>:<seq> |
| Crouching | `show_crouch` | checkbox | 0 [0..1] | unchecked | — | — | `set:show_crouch:<v>:<seq>` | ack:show_crouch:<ok>:<stored>:<seq> |
| Health | `show_health` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_player=1 (config_table.c) | `set:show_health:<v>:<seq>` | ack:show_health:<ok>:<stored>:<seq> |

### Labels — Roles

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Soldier | `show_soldier` | checkbox | 1 [0..1] | checked | — | — | `set:show_soldier:<v>:<seq>` | ack:show_soldier:<ok>:<stored>:<seq> |
| Prisoner | `show_prisoner` | checkbox | 1 [0..1] | checked | — | — | `set:show_prisoner:<v>:<seq>` | ack:show_prisoner:<ok>:<stored>:<seq> |
| Citizen | `show_citizen` | checkbox | 1 [0..1] | checked | — | — | `set:show_citizen:<v>:<seq>` | ack:show_citizen:<ok>:<stored>:<seq> |
| Robber | `show_robber` | checkbox | 1 [0..1] | checked | — | — | `set:show_robber:<v>:<seq>` | ack:show_robber:<ok>:<stored>:<seq> |
| Cop | `show_cop` | checkbox | 1 [0..1] | checked | — | — | `set:show_cop:<v>:<seq>` | ack:show_cop:<ok>:<stored>:<seq> |

### Labels — Off-screen arrows

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Out-of-view arrows | `show_oof` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_player=1 (config_table.c) | `set:show_oof:<v>:<seq>` | ack:show_oof:<ok>:<stored>:<seq> |
| Arrow range | `oof_range` | range | 40000 [500..200000] | 40000 (400×100) m |  m | — | `set:oof_range:<v>:<seq>` | ack:oof_range:<ok>:<stored>:<seq> |
| Arrow size | `arrow_size` | range | 22 [8..64] | 22 px |  px | — | `set:arrow_size:<v>:<seq>` | ack:arrow_size:<ok>:<stored>:<seq> |
| Edge inset | `arrow_inset` | range | 40 [0..200] | 40 px |  px | — | `set:arrow_inset:<v>:<seq>` | ack:arrow_inset:<ok>:<stored>:<seq> |

### Labels — Box & bars

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Box style | `box_style` | cycle | 1 [0..3] | Corners + frame | — | — | `set:box_style:<v>:<seq>` | ack:box_style:<ok>:<stored>:<seq> |
| Box fill | `show_box_fill` | checkbox | 0 [0..1] | unchecked | — | — | `set:show_box_fill:<v>:<seq>` | ack:show_box_fill:<ok>:<stored>:<seq> |
| Distance fade | `box_fade` | checkbox | 1 [0..1] | checked | — | — | `set:box_fade:<v>:<seq>` | ack:box_fade:<ok>:<stored>:<seq> |
| Snaplines | `show_snapline` | checkbox | 0 [0..1] | unchecked | — | — | `set:show_snapline:<v>:<seq>` | ack:show_snapline:<ok>:<stored>:<seq> |
| Snapline radius | `snapline_radius` | range | 90 [0..900] | 90 px |  px | — | `set:snapline_radius:<v>:<seq>` | ack:snapline_radius:<ok>:<stored>:<seq> |
| Fade starts at | `fade_start` | range | 2500 [0..200000] | 2500 (25×100) m |  m | — | `set:fade_start:<v>:<seq>` | ack:fade_start:<ok>:<stored>:<seq> |
| Health style | `health_style` | cycle | 1 [0..2] | Under bar | — | — | `set:health_style:<v>:<seq>` | ack:health_style:<ok>:<stored>:<seq> |
| Health numbers | `health_numbers` | checkbox | 0 [0..1] | checked | — | — | `set:health_numbers:<v>:<seq>` | ack:health_numbers:<ok>:<stored>:<seq> |
| Marker dot | `show_marker_dot` | checkbox | 1 [0..1] | checked | — | — | `set:show_marker_dot:<v>:<seq>` | ack:show_marker_dot:<ok>:<stored>:<seq> |

### Labels — Skeleton

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Skeleton style | `skel_style` | cycle | 1 [0..2] | Weighted | — | — | `set:skel_style:<v>:<seq>` | ack:skel_style:<ok>:<stored>:<seq> |
| Joint dots | `skel_joints` | checkbox | 0 [0..1] | checked | — | — | `set:skel_joints:<v>:<seq>` | ack:skel_joints:<ok>:<stored>:<seq> |
| Name plate | `name_plate` | checkbox | 1 [0..1] | checked | — | — | `set:name_plate:<v>:<seq>` | ack:name_plate:<ok>:<stored>:<seq> |
| Role tag | `show_role_tag` | checkbox | 1 [0..1] | checked | — | — | `set:show_role_tag:<v>:<seq>` | ack:show_role_tag:<ok>:<stored>:<seq> |
| Weapon | `weapon_label` | cycle | 2 [0..2] | Name + glyph | — | — | `set:weapon_label:<v>:<seq>` | ack:weapon_label:<ok>:<stored>:<seq> |
| Weapon glyph | `weapon_icons` | checkbox | 1 [0..1] | checked | — | — | `set:weapon_icons:<v>:<seq>` | ack:weapon_icons:<ok>:<stored>:<seq> |

### Loot — Master

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Loot ESP | `master_loot` | checkbox | 0 [0..1] | unchecked | — | — | `set:master_loot:<v>:<seq>` | ack:master_loot:<ok>:<stored>:<seq> |

### Loot — Sources

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Loose items | `show_loot` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_loot=1 (config_table.c) | `set:show_loot:<v>:<seq>` | ack:show_loot:<ok>:<stored>:<seq> |
| Loot nodes | `show_loot_nodes` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_loot=1 (config_table.c) | `set:show_loot_nodes:<v>:<seq>` | ack:show_loot_nodes:<ok>:<stored>:<seq> |
| Loot label | `loot_label` | cycle | 0 [0..2] | Icon + name | — | enable ⇒ master_loot=1 (config_table.c) | `set:loot_label:<v>:<seq>` | ack:loot_label:<ok>:<stored>:<seq> |
| Containers | `show_containers` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_containers:<v>:<seq>` | ack:show_containers:<ok>:<stored>:<seq> |
| Hide empty containers | `hide_empty_containers` | checkbox | 0 [0..1] | unchecked | — | — | `set:hide_empty_containers:<v>:<seq>` | ack:hide_empty_containers:<ok>:<stored>:<seq> |
| Doors | `show_doors` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_doors:<v>:<seq>` | ack:show_doors:<ok>:<stored>:<seq> |
| Dropped loot | `show_dropped_loot` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_dropped_loot:<v>:<seq>` | ack:show_dropped_loot:<ok>:<stored>:<seq> |
| Vehicle loot | `show_vehicle_loot` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_vehicle_loot:<v>:<seq>` | ack:show_vehicle_loot:<ok>:<stored>:<seq> |
| Minimum value | `loot_min_value` | range | 0 [0..100000] | 0 $ |  $ | enable ⇒ master_loot=1 (config_table.c) | `set:loot_min_value:<v>:<seq>` | ack:loot_min_value:<ok>:<stored>:<seq> |
| Show value | `show_loot_value` | checkbox | 1 [0..1] | checked | — | enable ⇒ master_loot=1 (config_table.c) | `set:show_loot_value:<v>:<seq>` | ack:show_loot_value:<ok>:<stored>:<seq> |
| Instant loot | `instant_loot` | checkbox | 0 [0..1] | unchecked | — | — | `set:instant_loot:<v>:<seq>` | ack:instant_loot:<ok>:<stored>:<seq> |

### Loot — Rarity filter

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| loot_tier_none | `loot_tier_none` | checkbox | 1 [0..1] | checked | — | — | `set:loot_tier_none:<v>:<seq>` | ack:loot_tier_none:<ok>:<stored>:<seq> |
| loot_tier_common | `loot_tier_common` | checkbox | 1 [0..1] | checked | — | — | `set:loot_tier_common:<v>:<seq>` | ack:loot_tier_common:<ok>:<stored>:<seq> |
| loot_tier_uncommon | `loot_tier_uncommon` | checkbox | 1 [0..1] | checked | — | — | `set:loot_tier_uncommon:<v>:<seq>` | ack:loot_tier_uncommon:<ok>:<stored>:<seq> |
| loot_tier_rare | `loot_tier_rare` | checkbox | 1 [0..1] | checked | — | — | `set:loot_tier_rare:<v>:<seq>` | ack:loot_tier_rare:<ok>:<stored>:<seq> |
| loot_tier_epic | `loot_tier_epic` | checkbox | 1 [0..1] | checked | — | — | `set:loot_tier_epic:<v>:<seq>` | ack:loot_tier_epic:<ok>:<stored>:<seq> |
| loot_tier_legendary | `loot_tier_legendary` | checkbox | 1 [0..1] | checked | — | — | `set:loot_tier_legendary:<v>:<seq>` | ack:loot_tier_legendary:<ok>:<stored>:<seq> |
| loot_tier_exotic | `loot_tier_exotic` | checkbox | 1 [0..1] | checked | — | — | `set:loot_tier_exotic:<v>:<seq>` | ack:loot_tier_exotic:<ok>:<stored>:<seq> |

### World — Master

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| World ESP | `master_world` | checkbox | 0 [0..1] | unchecked | — | — | `set:master_world:<v>:<seq>` | ack:master_world:<ok>:<stored>:<seq> |

### World — Prop kinds

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Cameras | `show_cameras` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_cameras:<v>:<seq>` | ack:show_cameras:<ok>:<stored>:<seq> |
| Alarms | `show_alarms` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_alarms:<v>:<seq>` | ack:show_alarms:<ok>:<stored>:<seq> |
| Bases | `show_bases` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_bases:<v>:<seq>` | ack:show_bases:<ok>:<stored>:<seq> |
| Workbenches | `show_workbenches` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_workbenches:<v>:<seq>` | ack:show_workbenches:<ok>:<stored>:<seq> |
| ATMs | `show_atms` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_atms:<v>:<seq>` | ack:show_atms:<ok>:<stored>:<seq> |
| Body bags | `show_bodybags` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_bodybags:<v>:<seq>` | ack:show_bodybags:<ok>:<stored>:<seq> |
| Utility props | `show_misc_world` | checkbox | 1 [0..1] | unchecked | — | — | `set:show_misc_world:<v>:<seq>` | ack:show_misc_world:<ok>:<stored>:<seq> |
| Storage | `show_storage` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_storage:<v>:<seq>` | ack:show_storage:<ok>:<stored>:<seq> |
| Defences | `show_defences` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_defences:<v>:<seq>` | ack:show_defences:<ok>:<stored>:<seq> |
| Garages | `show_garages` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_garages:<v>:<seq>` | ack:show_garages:<ok>:<stored>:<seq> |
| Grow tables | `show_growtables` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_growtables:<v>:<seq>` | ack:show_growtables:<ok>:<stored>:<seq> |
| Crypto farms | `show_crypto` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_world=1 (config_table.c) | `set:show_crypto:<v>:<seq>` | ack:show_crypto:<ok>:<stored>:<seq> |
| World range | `world_range` | range | 30000 [500..200000] | 30000 (300×100) m |  m | enable ⇒ master_world=1 (config_table.c) | `set:world_range:<v>:<seq>` | ack:world_range:<ok>:<stored>:<seq> |

### Aim — Master

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Aim assist | `master_aim` | checkbox | 0 [0..1] | unchecked | — | — | `set:master_aim:<v>:<seq>` | ack:master_aim:<ok>:<stored>:<seq> |

### Aim — Targeting

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Aim assist | `aa_on` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_aim=1 (config_table.c) | `set:aa_on:<v>:<seq>` | ack:aa_on:<ok>:<stored>:<seq> |
| Draw FOV circle | `aa_show_fov` | checkbox | 1 [0..1] | checked | — | — | `set:aa_show_fov:<v>:<seq>` | ack:aa_show_fov:<ok>:<stored>:<seq> |
| Camera FOV | `fov_change` | range | 0 [0..160] | 0 deg |  deg | — | `set:fov_change:<v>:<seq>` | ack:fov_change:<ok>:<stored>:<seq> |
| Visible only | `aa_los_on` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_los_on:<v>:<seq>` | ack:aa_los_on:<ok>:<stored>:<seq> |
| Closest target first | `aa_closest_first` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_closest_first:<v>:<seq>` | ack:aa_closest_first:<ok>:<stored>:<seq> |
| Multipoint hitbox | `aa_multipoint` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_multipoint:<v>:<seq>` | ack:aa_multipoint:<ok>:<stored>:<seq> |
| Humanization | `aa_humanize` | range | 0 [0..100] | 0 % |  % | — | `set:aa_humanize:<v>:<seq>` | ack:aa_humanize:<ok>:<stored>:<seq> |
| Target line | `show_target_line` | checkbox | 0 [0..1] | unchecked | — | — | `set:show_target_line:<v>:<seq>` | ack:show_target_line:<ok>:<stored>:<seq> |
| Multipoint size | `aa_multipoint_scale` | range | 100 [20..300] | 100 % |  % | — | `set:aa_multipoint_scale:<v>:<seq>` | ack:aa_multipoint_scale:<ok>:<stored>:<seq> |
| Target clan members | `aa_target_clan` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_target_clan:<v>:<seq>` | ack:aa_target_clan:<ok>:<stored>:<seq> |
| Target police coworkers | `aa_target_police` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_target_police:<v>:<seq>` | ack:aa_target_police:<ok>:<stored>:<seq> |
| Target party | `aa_target_party` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_target_party:<v>:<seq>` | ack:aa_target_party:<ok>:<stored>:<seq> |

### Aim — Control

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Target group | `aa_bone` | cycle | 0 [0..9] | Head | — | enable ⇒ master_aim=1 (config_table.c) | `set:aa_bone:<v>:<seq>` | ack:aa_bone:<ok>:<stored>:<seq> |
| FOV radius | `aa_fov_px` | range | 150 [30..600] | 150 px |  px | enable ⇒ master_aim=1 (config_table.c) | `set:aa_fov_px:<v>:<seq>` | ack:aa_fov_px:<ok>:<stored>:<seq> |
| Smoothing | `aa_smooth` | range | 5 [1..10] | 5 | — | enable ⇒ master_aim=1 (config_table.c) | `set:aa_smooth:<v>:<seq>` | ack:aa_smooth:<ok>:<stored>:<seq> |
| Strength Mouse counts per pixel of error. Tune until it lands. | `aa_aim_cal` | range | 100 [10..2000] | 100 | — | — | `set:aa_aim_cal:<v>:<seq>` | ack:aa_aim_cal:<ok>:<stored>:<seq> |
| Aim range | `aa_dist` | range | 0 [0..1000] | 0 m |  m | — | `set:aa_dist:<v>:<seq>` | ack:aa_dist:<ok>:<stored>:<seq> |
| Mode | `aa_mode` | cycle | 0 [0..2] | Normal | — | enable ⇒ master_aim=1 (config_table.c) | `set:aa_mode:<v>:<seq>` | ack:aa_mode:<ok>:<stored>:<seq> |
| Deadzone Rest inside this radius | `aa_deadzone` | range | 2 [0..40] | 2 px |  px | enable ⇒ master_aim=1 (config_table.c) | `set:aa_deadzone:<v>:<seq>` | ack:aa_deadzone:<ok>:<stored>:<seq> |
| Prediction | `aa_prediction` | checkbox | 1 [0..1] | checked | — | — | `set:aa_prediction:<v>:<seq>` | ack:aa_prediction:<ok>:<stored>:<seq> |
| Lead vehicles | `pred_vehicle` | checkbox | 1 [0..1] | checked | — | — | `set:pred_vehicle:<v>:<seq>` | ack:pred_vehicle:<ok>:<stored>:<seq> |
| Lead with sample age | `pred_camera` | checkbox | 1 [0..1] | checked | — | — | `set:pred_camera:<v>:<seq>` | ack:pred_camera:<ok>:<stored>:<seq> |
| Network buffer | `pred_network_ms` | range | 0 [0..300] | 0 ms |  ms | — | `set:pred_network_ms:<v>:<seq>` | ack:pred_network_ms:<ok>:<stored>:<seq> |
| Lead scale | `pred_scale` | range | 100 [10..300] | 100 % |  % | — | `set:pred_scale:<v>:<seq>` | ack:pred_scale:<ok>:<stored>:<seq> |
| Target line | `show_aim_line` | checkbox | 1 [0..1] | checked | — | — | `set:show_aim_line:<v>:<seq>` | ack:show_aim_line:<ok>:<stored>:<seq> |
| Triggerbot | `triggerbot_on` | checkbox | 0 [0..1] | unchecked | — | independent of master_aim | `set:triggerbot_on:<v>:<seq>` | ack:triggerbot_on:<ok>:<stored>:<seq> |
| Trigger delay | `trigger_delay_ms` | range | 60 [0..500] | 60 ms |  ms | — | `set:trigger_delay_ms:<v>:<seq>` | ack:trigger_delay_ms:<ok>:<stored>:<seq> |
| Trigger FOV | `trigger_fov_px` | range | 60 [4..800] | 60 px |  px | — | `set:trigger_fov_px:<v>:<seq>` | ack:trigger_fov_px:<ok>:<stored>:<seq> |
| Trigger hit chance | `trigger_hit_chance` | range | 100 [1..100] | 100 % |  % | — | `set:trigger_hit_chance:<v>:<seq>` | ack:trigger_hit_chance:<ok>:<stored>:<seq> |
| Trigger hold | `trigger_hold` | checkbox | 0 [0..1] | unchecked | — | — | `set:trigger_hold:<v>:<seq>` | ack:trigger_hold:<ok>:<stored>:<seq> |

### Aim — Who to target

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Soldier | `aa_target_soldier` | checkbox | 1 [0..1] | checked | — | — | `set:aa_target_soldier:<v>:<seq>` | ack:aa_target_soldier:<ok>:<stored>:<seq> |
| Prisoner | `aa_target_prisoner` | checkbox | 1 [0..1] | checked | — | — | `set:aa_target_prisoner:<v>:<seq>` | ack:aa_target_prisoner:<ok>:<stored>:<seq> |
| Citizen | `aa_target_citizen` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_target_citizen:<v>:<seq>` | ack:aa_target_citizen:<ok>:<stored>:<seq> |
| Robber | `aa_target_robber` | checkbox | 1 [0..1] | checked | — | — | `set:aa_target_robber:<v>:<seq>` | ack:aa_target_robber:<ok>:<stored>:<seq> |
| Cop | `aa_target_cop` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_target_cop:<v>:<seq>` | ack:aa_target_cop:<ok>:<stored>:<seq> |
| Clan mates | `aa_target_clan` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_target_clan:<v>:<seq>` | ack:aa_target_clan:<ok>:<stored>:<seq> |
| Police coworkers | `aa_target_police` | checkbox | 0 [0..1] | unchecked | — | — | `set:aa_target_police:<v>:<seq>` | ack:aa_target_police:<ok>:<stored>:<seq> |

### Radar — Master

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Radar | `master_radar` | checkbox | 0 [0..1] | unchecked | — | — | `set:master_radar:<v>:<seq>` | ack:master_radar:<ok>:<stored>:<seq> |
| Radar enabled | `radar_on` | checkbox | 0 [0..1] | unchecked | — | enable ⇒ master_radar=1, fight_mode=0 | `set:radar_on:<v>:<seq>` | ack:radar_on:<ok>:<stored>:<seq> |

### Radar — Settings

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Show radar | `radar_on` | checkbox | 0 [0..1] | checked | — | enable ⇒ master_radar=1, fight_mode=0 | `set:radar_on:<v>:<seq>` | ack:radar_on:<ok>:<stored>:<seq> |
| Include world markers | `radar_world` | checkbox | 0 [0..1] | unchecked | — | — | `set:radar_world:<v>:<seq>` | ack:radar_world:<ok>:<stored>:<seq> |
| Radar range | `radar_range` | range | 150 [25..500] | 150 m |  m | — | `set:radar_range:<v>:<seq>` | ack:radar_range:<ok>:<stored>:<seq> |
| Marker size | `radar_marker_size` | range | 3 [1..8] | 3 px |  px | — | `set:radar_marker_size:<v>:<seq>` | ack:radar_marker_size:<ok>:<stored>:<seq> |

### RCS — Recoil control

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| RCS | `rcs_on` | checkbox | 0 [0..1] | unchecked | — | — | `set:rcs_on:<v>:<seq>` | ack:rcs_on:<ok>:<stored>:<seq> |
| RCS strength | `rcs_strength` | range | 45 [5..100] | 45 % |  % | — | `set:rcs_strength:<v>:<seq>` | ack:rcs_strength:<ok>:<stored>:<seq> |

### Risky — Read-only helpers

| Control | Key | Type | Default [min..max] | Static HTML seed | Unit | Dependency / gate | Host command | Ack |
|---|---|---|---|---|---|---|---|---|
| Radar rotate | `radar_rotate` | checkbox | 1 [0..1] | checked | — | — | `set:radar_rotate:<v>:<seq>` | ack:radar_rotate:<ok>:<stored>:<seq> |
| Radar blips | `radar_blips` | cycle | 1 [0..2] | Contacts, small | — | — | `set:radar_blips:<v>:<seq>` | ack:radar_blips:<ok>:<stored>:<seq> |
| Own radar marker | `show_radar_local` | checkbox | 1 [0..1] | checked | — | — | `set:show_radar_local:<v>:<seq>` | ack:show_radar_local:<ok>:<stored>:<seq> |
| View cone | `radar_cone` | checkbox | 1 [0..1] | checked | — | — | `set:radar_cone:<v>:<seq>` | ack:radar_cone:<ok>:<stored>:<seq> |
| Loot glyphs | `loot_icons` | checkbox | 1 [0..1] | checked | — | — | `set:loot_icons:<v>:<seq>` | ack:loot_icons:<ok>:<stored>:<seq> |

## 4. Colours (21 channels)

`data-color="i"` swatches update live via `col:i:r,g,b` (no ack, no persistence until Save). Names come from the `BR_COLOR_COUNT` comment in `menu_bridge.h:7-10`:

| Index | Channel | Host field |
|---|---|---|
| 0 | default | `b->color[0].rgb` |
| 1 | hostile | `b->color[1].rgb` |
| 2 | police | `b->color[2].rgb` |
| 3 | civilian | `b->color[3].rgb` |
| 4 | self | `b->color[4].rgb` |
| 5 | downed | `b->color[5].rgb` |
| 6 | name | `b->color[6].rgb` |
| 7 | weapon | `b->color[7].rgb` |
| 8 | distance | `b->color[8].rgb` |
| 9 | armor | `b->color[9].rgb` |
| 10 | vehicle | `b->color[10].rgb` |
| 11 | loot | `b->color[11].rgb` |
| 12 | container/door | `b->color[12].rgb` |
| 13 | skeleton | `b->color[13].rgb` |
| 14 | reticle | `b->color[14].rgb` |
| 15 | hp ok | `b->color[15].rgb` |
| 16 | hp warn | `b->color[16].rgb` |
| 17 | hp low | `b->color[17].rgb` |
| 18 | radar hostile | `b->color[18].rgb` |
| 19 | radar friendly | `b->color[19].rgb` |
| 20 | radar object | `b->color[20].rgb` |

## 5. Key binds

| Button selector | Config key | Default | Capture behaviour |
|---|---|---|---|
| `button#bind` (Aim → Control) | `aa_key` | `0x12` (Alt) | special-cased in page JS; click arms, next key captured, Esc cancels |
| `[data-bind="trigger_key"]` | `trigger_key` | `0x05` (Mouse 4) | generic binder; mouse buttons 1/4/2/5/6 map to 1/4/2/5/6 |
| `[data-bind="plot_key"]` | `plot_key` | `0x4B` (K) | same |
| `[data-bind="hk_overlay"]` | `hk_overlay` | `0x2D` (Insert) | same |
| `[data-bind="hk_menu"]` | `hk_menu` | `0x70` (F1) | same |
| `[data-bind="hk_panic"]` | `hk_panic` | `0x23` (End) | same |

Bound keys are sent as `set:<key>:<vk>:<seq>` and refreshed from `state` (`bindValues` + `aimKey`). `freecam_key`, `hk_fight`, `hk_silent`, `player_list_key` have **no** binder in the page.

## 6. Global actions and status surfaces

| Control | id | Sends | Ack / feedback | Keyboard |
|---|---|---|---|---|
| Save | `save` | `act:save` | toast via `WM_APP+8` (`Settings saved` / error) | — |
| Load | `load` | `act:load` | `state!` + toast; local failure toast if file unreadable | — |
| Close menu | `close` | `close:` | none | `Esc` sends `close:` |
| Roster close | `rclose` | none | hides roster | — |
| Roster filter | `rsearch` | none | filters `telem.roster` client-side | typing |
| Clean environment | `cleanAuto` | `clean:auto` | `clean:` stream + final toast | — |
| Header drag | `head` | `drag:` / `dragend:` | window moves; no ack | pointer drag |
| Status pill / game text / LOS | `pill`,`game`,`los` | — | driven by `telem:` every 2 s (`send("get:")`? page polls via host) | — |

## 7. Schema keys with no control in the page (33)

**Reachable only by key bind (6):** `aa_key`, `hk_overlay`, `hk_menu`, `hk_panic`, `trigger_key`, `plot_key`.

**Unreachable from the UI (27):**

| Key | Default [min..max] | Note |
|---|---|---|
| `direct_aim` | 0 [0..1] | |
| `dist_citizen` | 0 [0..2000] | |
| `dist_cop` | 0 [0..2000] | |
| `dist_robber` | 0 [0..2000] | |
| `esp_font` | 11 [8..18] | |
| `freecam_key` | 70 [1..254] | |
| `hk_fight` | 114 [1..254] | |
| `hk_silent` | 113 [1..254] | |
| `oof_size` | 14 [6..40] | |
| `player_list_key` | 76 [1..254] | |
| `player_list_range` | 200 [10..2000] | |
| `radar_bg` | 0 [0..80] | |
| `radar_x` | 0 [-2000..12000] | |
| `radar_y` | 0 [-2000..12000] | |
| `show_buyers` | 1 [0..1] | |
| `show_cargo` | 1 [0..1] | |
| `show_cash_nodes` | 1 [0..1] | |
| `show_cop_boxes` | 1 [0..1] | |
| `show_corpse_mark` | 0 [0..1] | |
| `show_fps_warn` | 1 [0..1] | |
| `show_knockout` | 1 [0..1] | |
| `show_medkits` | 1 [0..1] | |
| `show_player_list` | 0 [0..1] | |
| `show_points` | 1 [0..1] | |
| `show_static_loot` | 1 [0..1] | |
| `silent_aim` | 0 [0..1] | |
| `silent_hitchance` | 80 [5..100] | |

These are host-only today. The old `FEATURE_MATRIX.md` entry “31 settings without UI” predates the schema growth to 181; the current number is 27 unreachable (+6 bind-only).

## 8. Known static inconsistencies (source-verified)

1. **Duplicate bindings** — `aa_target_clan`, `aa_target_police`, `radar_on` appear twice. Both elements are kept in sync by `applyValueToKey`, but they live in different cards; the new design must decide which one owns it or keep both mirrored.
2. **Static seed vs schema default** (14 rows). The page re-renders from host `state` after `hello:`, so the seed is only the pre-host fallback, but these differ:

| Key | HTML seed | Schema default |
|---|---|---|
| `show_skeleton` | checked | 0 |
| `car_owner` | unchecked | 1 |
| `vehicle_icons` | unchecked | 1 |
| `max_distance` | 300 (×100 → 30000) | 30000 |
| `skel_distance` | 150 (×100 → 15000) | 15000 |
| `name_distance` | 60 (×100 → 6000) | 6000 |
| `detail_distance` | 40 (×100 → 4000) | 4000 |
| `oof_range` | 400 (×100 → 40000) | 40000 |
| `fade_start` | 25 (×100 → 2500) | 2500 |
| `health_numbers` | checked | 0 |
| `skel_joints` | checked | 0 |
| `show_misc_world` | unchecked | 1 |
| `world_range` | 300 (×100 → 30000) | 30000 |
| `radar_on` | checked | 0 |

3. **Dead host paths** — the page never sends `friend:add/remove`, `act:paste`, `act:reinstall`, `auth:*`; it also does not handle `clip:` or `ack:friend`. Host code exists for all of them.
4. **Range scaling** — metres-based rows use `data-scale="100"` (`max_distance`, `world_range`, `skel_distance`, `name_distance`, `detail_distance`, `fade_start`, `oof_range`); the protocol always carries the centimetre value. A new UI must not change the wire unit.

## 9. Commands run (UI-01)

| Command | Result |
|---|---|
| `git fetch … design/nexus-visual-system-v2` | new ref, 3 commits, no worktree change |
| `python - <<… BeautifulSoup …>>` over `menu.html` + `menu_bridge.h` | 151 keyed elements, 148 unique, 33 missing, 14 seed mismatches |
| `2_src_port/scene_test.exe --ui-test` | `RESULT OK`, `keys=181 … drift=0` (prior run, same tree) |
| Browser: prototype at 1440/980/420 | see `docs/ui/evidence/` and `UI_PROTOTYPE_REVIEW.md` |
| Browser: production `menu.html` offline | preview mode, 10 tabs, optimistic toggle confirmed |

## 10. Verification status vocabulary

- **Mapping VERIFIED (source)** — key/type/range/host command cross-checked in code (all 148 keyed rows, 21 colours, 6 binds).
- **Host integration NOT TESTED** — requires a WebView2 host run; UI-01 was presentation-only.
- **Live NOT TESTED** — protected game interaction out of scope for UI-01.
