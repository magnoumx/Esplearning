# Nexus card / icon / color contract

Source of truth: `2_src_port/menu_bridge.h`, `2_src_port/rr_draw.c`,
`2_src_port/render/rr_plates.c`, `2_src_port/render/rr_vehicles.c`,
`2_src_port/rr_icons.c`.

## Player card fields

- `name` (real nickname), `role` (`CIVILIAN`, `POLICE`, `ROBBER`, `SWAT`, `ARMY`,
  `MEDIC`, `MECHANIC`, `GANGSTER`)
- `dist` metres; `health`/`max_health`; `armor` 0/1; `dead`; `knocked`;
  `inveh`; `veh` name; `weapon` description; `clan`; `party`; `local`
- Toggles: box, skeleton, name, role tag, health, armor, weapon, distance,
  clan, head dot, snapline, off-screen arrows, radar.

## Vehicle card fields

- `is_vehicle`: 1 = car, 2 = helicopter, 3 = van/truck (`VehicleModel`)
- Short categories: `CAR`, `POL`, `SUV`, `PU`, `VAN`, `TRUCK`, `SPORT`, `BIKE`,
  `BOAT`, `HELI`
- Raw model key remains available for the sprite lookup.
- Optional: speed, occupant count, trunk count, owner role (`POL` tag).
- Current label modes: 0 = name only, 1 = icon only, 2 = icon + name.
  Default is 2.

## Color slots (`BR_COLOR_COUNT` = 21)

| Index | Meaning |
|---:|---|
| 0 | default marker |
| 1 | hostile / robber |
| 2 | police |
| 3 | civilian |
| 4 | own character / clan |
| 5 | downed |
| 6 | name |
| 7 | weapon |
| 8 | distance |
| 9 | armor |
| 10 | vehicles |
| 11 | loot |
| 12 | containers / doors |
| 13 | skeleton |
| 14 | aim circle |
| 15–17 | health high / medium / low |
| 18–20 | radar hostile / friendly / object |

## Icon rules

1. Game sprite from the extracted pack wins when the normalized model name matches.
2. Otherwise use the vector category glyph.
3. Vehicle categories: sedan, SUV, pickup, truck, sport, bike, helicopter, boat,
   armored, police.
4. Loot/fixture categories: weapon, melee, armor, medical, money, crate, keycard,
   jewel, ammo, container, door, ATM, garage, workbench, grow table, crypto,
   alarm, camera, body.
5. Never show a raw class name on screen. Unknown → category glyph.

## Visual tokens

- Surfaces: charcoal/slate, not `#000`.
- Accent: green/cyan Nexus.
- Primary label 14–16 px; secondary 11–12 px; stroke 2 px; health rail 6 px.
- Health ramp: green > 60, amber 25–60, red < 25.
- Rarity: none, common, uncommon, rare, epic, legendary, exotic.
- Rounded corners, 1 px border, restrained shadow, one accent per state.
