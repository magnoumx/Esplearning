# The Nexus — ESP Visual Spec

Quality target: readable at a glance, stable while moving, never heavier than the game itself.
All numbers are defaults; every one is a config key.

## 1. Design tokens

| Token | Value | Use |
|---|---|---|
| `bg.ink` | #0B0F14 | nameplate, bar backplate |
| `accent` | #E6E8EC | primary stroke |
| `accent.dim` | rgba(230,232,236,0.35) | fill, secondary |
| `police` | #4C8DFF | role + radar |
| `robber` | #FF5A5F | role + radar |
| `civilian` | #C9CED6 | role + radar |
| `dead` | #6B7280 | dead / body bag |
| `knocked` | #FFC24B | knocked marker |
| `vehicle` | #7BE0C3 | cars |
| `vehicle.police` | #4C8DFF | police cars |
| `vehicle.van` | #B08BFF | vans/trucks |
| `heli` | #FFD166 | helicopters |
| `loot.common` | #C9CED6 | |
| `loot.rare` | #4CC2FF | |
| `loot.epic` | #B98CFF | |
| `loot.legend` | #FFB020 | |

Typography: one face, two sizes only — 12 px label, 11 px secondary. 1 px dark outline under light
text (or light outline under dark text) so labels survive any background. No drop shadows.

## 2. Player box

- Cornered box: 4 segments per corner, 22 % of box height, 2 px stroke, `accent`.
- Outline pass: 4 px stroke at 25 % alpha under the main stroke (2-tone readability on bright scenes).
- Fill: 6 % alpha of role color.
- Geometry: height from `head` to `feet` projected; width = height × 0.38 (per-model override).
- Source: `Transform 0x58` position + capsule height. **Never** derive the box from bones alone —
  an empty rig must not degenerate into ticks.
- Stability: interpolate between snapshots (position lerp, rotation slerp) before projecting.
- Clamp: if any corner is behind the camera, hide the box instead of drawing a stretched trapezoid.

## 3. Skeleton

Joint set (drawn only when all required joints of a chain exist):

```
head - neck - spine1 - spine2 - spine3 - hip
hip - thigh_l - calf_l - foot_l
hip - thigh_r - calf_r - foot_r
spine2 - upperarm_l - forearm_l - hand_l
spine2 - upperarm_r - forearm_r - hand_r
```

- Source: `SkeletonAnimation 0x130` → `Skeleton 0x138` → bone array (`+0x18` len, `+0x20` data),
  joints mapped by bone name in `rr_rig_map.h`.
- Style: 1.5 px line, 85 % role color; joints 2 px dots only when the chain is complete.
- No fallback shapes. If the rig is partial, draw the chains that are complete and nothing else.
- Occupants: when `InVehicle 0x1D0` is set, apply the seat transform so the skeleton sits in the car.
- `full_rig` flag is set only when head/neck/spine/hip/both legs exist.

## 4. Bars and text

- Health: right of the box, 3 px wide, height = box height; fill = hp %, red→green gradient by value.
- Armor: second column when `HasArmor 0x1B8`.
- Name: above the box, 12 px, role color, backplate `bg.ink` at 70 % with 4 px padding, 2 px radius.
- Distance: below the box, 11 px, `accent.dim`.
- Weapon icon: right of the health bar, 16 px cell, only when the weapon id resolves.
- Flags: knocked marker left of the nameplate; in-vehicle glyph replaces the distance prefix.

## 5. World and vehicle markers

- One ESP range (`max_distance`, default 350 m) gates players, skeletons, names, weapons, loot, containers and vehicles.
- Icon + label + distance, distance-scaled: at <25 m the label shows, above it only the icon.
- Rarity filters color the icon and the label.
- Vehicles: the real per-model PNG, original alpha and aspect; distance-scaled height, no square cell, cards below the projection. Card content is independently switchable: label (name / icon / both), name, distance, speed, occupants, owner.
- Skeleton: the native rig when a full pose is available; a box-derived articulated fallback keeps the layer visible during the first pose reads instead of showing an empty box.
- Health: left rail by default (`health_style=0`), under-bar or segmented pips optional; remote values are shown only when the replicated HealthModel is present. Armor uses a second rail.
- Weapons: PNG/glyph above the head, sized from `weapon_icon_size` (default 22 px); unarmed players show `FISTS` instead of a fake weapon icon.
- Loot density: cluster within 12 px, draw one icon with an `×N` counter.
- Off-screen arrows: circle at radius (default 115 px), triangle size 24, role colors optional.

## 6. Radar

120–220 px square, clipped, drag position stored. Dot size 3–6 px, rotate with camera optional.
Rings every 50 m, distance stick on the local player. Role colors shared with ESP.

## 7. Menu

- Compact rows, 20 px search field, tabs: Players / World / Bases / Indicators / Aim / Radar / Misc.
- Pill toggles, sliders with numeric field, color swatch per category.
- Packed labels (decoded at runtime) and packed config keys — see `UD_AND_RISK.md`.
- Streamproof switch in Misc; `NX_STREAMPROOF=0` overrides for capture.

## 8. Quality gates

| Gate | Measure |
|---|---|
| Render digest | `verify_render.ps1` 10/10 |
| Readability | box visible on bright/white and dark backgrounds |
| Stability | p95 box-center delta <1.5 px while a car drives past |
| Skeleton | `rig_ambiguous=0` and every drawn limb reaches the body |
| Density | 10 players + 20 loot markers at 60 Hz with render ≤2 ms |
