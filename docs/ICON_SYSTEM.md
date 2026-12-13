# The Nexus — Icon System

Goal: every item, weapon, vehicle and container is identified by an **icon**, not by a text name.
Icons must resolve from game data, never from a hardcoded list of cheats/strings.

## 1. Resolution chain

```
entity -> Description (offset per class) -> Id / Name / StringId
       -> icon id  (stable, generated from the dump)
       -> atlas cell
```

- Weapon: `BattleCharacterModel.Weapon 0x150` → Description.
- Loot/container: `0x4A0 / 0x490 / 0x560 / 0x578 / 0x500` values → Description.
- Vehicle: `CarModel.Description 0x78`, `VehicleModel.Description 0x118`, `HelicopterModel.Description 0x48`.
- If the description does not resolve, fall back to the **category glyph** (loot, weapon, ammo, med,
  key, cash, container, door, workbench, vehicle). Never draw a raw class name.

## 2. Atlas format

- One PNG per version: `icons.atlas.png`, 1024×1024, RGBA, 32 px cells (32×32 = 1024 slots).
- `icons.atlas.json`: `{ "cell": 32, "version": 1, "icons": { "<icon_id>": <index> } }`.
- Icons are white silhouettes on transparent; tint at draw time with the category/rarity color.
- Point sampling, no mipmaps; DPI scale 1.0/1.25/1.5 renders at 16/20/24 px.
- Ship the atlas **encrypted** with the payload; decode in memory.

## 3. Icon id generation (build-time)

1. Read `dumps/current/dump.cs` + `stringliteral.json` (31,994 entries available).
2. For each `*Description` class: capture `Id`, `Name`, `StringId`, and the icon-relevant fields
   (`Rarity`, `Category`, `Damage`, `Caliber`, `Slot`).
3. Emit `icons.map.json`: `icon_id -> { name, class, category, rarity, cell }`.
4. Match art by slug (`weapon_ak`, `ammo_545`, `med_bandage`, `key_red`, `cash_stack`, `car_sedan`,
   `car_police`, `van`, `heli_2`). Unmatched ids fall back to the category glyph.
5. The generator is part of the build; a new game update regenerates ids without touching code.

## 4. Coverage (minimum shipping set)

| Group | Examples |
|---|---|
| Weapons | pistol, smg, rifle, shotgun, sniper, launcher, melee |
| Ammo | by caliber |
| Medicine | bandage, medkit, pills, stim |
| Equipment | armor, helmet, backpack, rig, plate |
| Keys / tools | key card, bolt cutter, lockpick, drill |
| Valuables | gold bar, jewelry, cash stack, crypto chip |
| World | container, safe, workbench, ATM, cargo, door, hide spot |
| Vehicles | sedan, sports, van, truck, police car, helicopter |
| Markers | knocked, dead, body bag, alarm, off-screen arrow |

## 5. Draw API

```
icon_draw(cell, x, y, size, color, alpha)
```

- Batched: one vertex buffer, one texture, one draw call per frame.
- Cache `icon_id -> cell` in a hash map; resolve description → icon id at most once per entity per
  snapshot.
- Weapon icon only when the player actually holds one (`Weapon 0x150` non-null and description resolves).
- Counters: cluster ≥3 identical icons within 12 px → one icon + `×N`.

## 6. Acceptance
- Every loot/vehicle/weapon category renders an icon; zero raw class names on screen.
- Unknown ids render the category glyph, never nothing.
- Atlas is not readable outside the loader (encrypted at rest).

## 6. Current PNG pack delivery (2026-12-13)

- Preferred sprites are per-entity PNGs, not the old atlas. The overlay resolves a model name to `car_*`, `weapon_*`, `ui_*` or a category fallback through `icons.index`.
- `C:\Nexus\assets\icons\<sha256>\` is the canonical install; when that volume is not writable the loader uses `%LOCALAPPDATA%\Nexus\assets\icons\<sha256>\`.
- `current.txt` records `schema`, `sha256`, resolved `dir` and `count`; the overlay reads it before scanning.
- The loader downloads `/api/assets/icons/manifest`, verifies SHA-256, downloads the immutable zip, extracts it atomically, and keeps the previous pack for rollback.
- Images are decoded lazily by path and released on shutdown/device-generation change. Missing entries fall back to the category sprite, then the vector glyph, then text.
- `NX_ICON_DIR` overrides the directory for diagnostics and the offline harness.
- Encrypted/memory-only pack mode is planned but not shipped; the current UD posture is hash-named install directories, no `%TEMP%` zip, no `tar.exe` child, and owner ACLs.

## 7. Endpoints and rollback

- `GET /api/assets/icons/manifest` — public manifest: `schema`, `version`, `sha256`, `size`, `count`, `zip`, `sig`.
- `GET|HEAD /api/assets/icons/pack/<sha>.zip` — immutable archive; `X-File-SHA256` must match the manifest.
- `POST /api/admin/assets/icons` — owner-only upload (`Authorization: Bearer <ADMIN_KEY>`); the worker stores the archive in `AUTH_KV` and writes the manifest only after the archive exists.
- Installed layout: `<root>\assets\icons\<sha>\` plus `current.txt` (`schema`, `sha256`, `dir`, `count`).
- Rollback: keep the previous `<sha>` directory; on a failed verify/extract, do not move `current.txt`. Delete only temporary staging after success. The embedded `icons.enc` remains the offline fallback.
