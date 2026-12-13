# Prompt v2 — make the returned Nexus Tactical HUD bridge-ready

You already produced `RETURN_HERE/index.html` and `Nexus-FPS.html`. Keep the
visual system: compact cards, real sprites, calm palette, compass, radar,
health/armor cluster, vehicle categories and icon-first cards.

Now make it the **in-game settings menu** for the Nexus overlay. The native
host is a WebView2 window. It sends and receives plain strings. Do not rename
the visual design; only wire the controls.

## Native bridge contract

Host → page:

```
state:<json>
telem:<json>
```

`state:<json>` is a flat object of current setting values, for example:

```json
{"show_box":1,"show_skeleton":1,"show_name":1,"show_health":1,
 "show_armor":1,"show_weapon":1,"show_distance":1,"show_clan":1,
 "master_player":1,"master_loot":1,"master_world":1,
 "show_loot":1,"show_containers":1,"show_doors":1,
 "show_vehicle_markers":1,"vehicle_icons":1,"vehicle_label":2,
 "vehicle_shape":1,"show_oof":0,"radar_on":1,"radar_range":150,
 "line_w":2,"box_style":1,"health_style":0,
 "colors":{"0":[86,168,255],"1":[255,86,86], "...":"[r,g,b]"},
 "auth_state":1,"auth_live":1,"auth_msg":"...","auth_plan":"..."}
```

Page → host:

```
hello:
set:<key>:<integer>
col:<index>:<r>,<g>,<b>
act:save
act:load
copy:<text>
drag:<x>,<y>,<dx>,<dy>
dragend:
close:
```

- `set:` must use the exact native key from the state object.
- Sliders send integers in the native unit: distances are centimetres, FOV is
  pixels, opacity/scale are percentages, booleans are 0/1.
- `col:` index is `0..20`, matching the native color slots below.
- `act:save` / `act:load` are explicit buttons.
- Send `hello:` once when the page is ready.
- On startup, wait for `state:`; do not render stale defaults as authoritative.
- Apply `state:` to every control immediately; do not debounce the visual state.

## Color slots

0 default marker, 1 hostile, 2 police, 3 civilian, 4 own/clan, 5 downed,
6 name, 7 weapon, 8 distance, 9 armor, 10 vehicles, 11 loot, 12 containers/doors,
13 skeleton, 14 aim circle, 15 health high, 16 health medium, 17 health low,
18 radar hostile, 19 radar friendly, 20 radar object.

## Required controls (map to native keys)

Players: `master_player`, `show_box`, `show_skeleton`, `show_name`,
`show_role_tag`, `show_health`, `show_armor`, `show_weapon`, `show_distance`,
`show_clan`, `show_head`, `show_self`, `show_snapline`, `box_style`,
`show_box_fill`, `health_style`, `health_numbers`, `skel_distance`,
`max_distance`, `line_w`.

Loot/world: `master_loot`, `master_world`, `show_loot`, `show_loot_nodes`,
`show_containers`, `show_doors`, `show_dropped_loot`, `show_vehicle_loot`,
`show_vehicle_markers`, `show_vehicle_occupants`, `vehicle_icons`, `vehicle_label`,
`vehicle_shape`, `world_range`, `loot_min_value`, `loot_tier_*`.

Radar: `master_radar`, `radar_on`, `radar_range`, `radar_rotate`, `radar_world`,
`radar_cone`, `radar_bg`, `radar_blips`, `radar_marker_size`.

Aim/misc: `master_aim`, `aa_on`, `aa_fov_px`, `aa_smooth`, `aa_bone`,
`aa_prediction`, `aa_los_on`, `rcs_on`, `rcs_strength`, `show_target_line`,
`freecam_on`, `freecam_speed`, `instant_loot`, `show_player_list`.

Colors: all 21 slots above. Keybinds: `hk_menu`, `hk_overlay`, `hk_panic`,
`hk_fight`, `aa_key`, `freecam_key`, `player_list_key` — show the key name,
send the integer virtual-key code.

## Visual requirements

- Preserve the returned look: dark charcoal/slate, not black; one accent per
  state; 14–16 px primary, 11–12 px secondary; 2 px strokes; 6 px health rail.
- No horizontal scrollbar; no clipped labels; tabs must not overflow.
- Use the real vehicle sprites where available; vector fallback otherwise.
- The vehicle card must never print a raw model key; use short categories.
- The card preview must update immediately from `state:`.
- Include a live health/armor preview that works even when data is unknown:
  show a neutral track plus a small `?` for unknown, not a fake value.
- Include a gallery/preview mode for all car sprites, but the default screen is
  the compact settings menu.

## Deliverable

One self-contained `NxMenu.html` (inline CSS/JS/assets acceptable) that:
1. Preserves the returned visual design.
2. Implements the bridge contract above.
3. Shows live state from `state:` and sends `set:`/`col:` on every change.
4. Includes a `data-setting`/`data-color` mapping table in a comment.
5. Opens directly in a browser with a mock `state:` for local preview.

Also return a short mapping table: design control → native key.
