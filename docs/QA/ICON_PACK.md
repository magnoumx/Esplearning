# ICON PACK — game sprites for the ESP

The ESP used vector glyphs only. The game's own UI sprites are now extracted
from its addressable bundles, shipped inside `Nexus.exe`, installed to
`<home>\icons`, and drawn for vehicles, weapons and the item categories the
atlas covers. Vector glyphs remain the fallback.

## Where the sprites come from

Unity SpriteAtlas bundles in
`ROB RUN_Data\StreamingAssets\aa\StandaloneWindows64`:

| bundle | sprites | used for |
|---|---|---|
| `ui-spriteatlas_assets_carsspriteatlas_hd` | 59 | vehicle model icons (`car_*`) |
| `ui-spriteatlas_assets_weaponsspriteatlas_hd` | 110 | weapon icons (`weapon_*`) |
| `ui-spriteatlas_assets__fullspriteatlas` | 374 | money, medical, armor, ATM, cargo, markers (`ui_*`) |

`tools/extract_icons.py <game_dir>` reads the atlas rects
(`SpriteAtlas.m_RenderDataMap`) and the texture, crops each sprite, trims the
alpha box, rescales to 96 px, and writes `2_src_port/icons/<name>.png`.
UnityPy is only needed to regenerate the pack; the repo carries the result.

## Runtime

- `rr_icon_pack.c` scans `<home>\icons\*.png` once.
- Entity names are normalised to lowercase alphanumerics and matched against
  sprite keys; the longest match wins (`longhornwildpolice01` →
  `car_longhorn_wild`). Numeric suffixes (`_1`…`_9`) are livery variants and
  are ignored for matching.
- No model match → category sprite (`ui_Car`, `ui_LootMoney`, `ui_Syringe`,
  `ui_ArmorPlate`, `ui_ATM`, `ui_Equip_Weapon`, `ui_ManyCargo`,
  `ui_PoliceEquipmentBox`).
- Still no match → the vector glyph in `rr_icons.c`.
- Drawing is one WIC decode per sprite at first use, cached for the process,
  drawn with Direct2D. `ICON_GENERIC` keeps the vector.

## Tests

The render harness forces the pack off (`icon_pack_enable(0)` in
`rr_test_config.c`): digests and goldens describe the vector build and must not
depend on files on disk. `NX_ICONS=1` re-enables it for a manual render:

```
NX_ICONS=1 scene_test.exe --digest --scene=vehicles --png=<dir>
```

## Shipping

`build_loader.bat` zips `2_src_port/icons` into `payload\icons.enc`.
`Nexus.exe` extracts the zip to `<home>\icons` when the probe file is absent
(`install_icons`), so a fresh machine gets the pack with no extra step. The
overlay only needs the directory; a missing pack degrades to vector glyphs.

## 2026-12-13 update

- Preferred pack: 374 entries, SHA-256 `735745ba92db8a5d1322c32ee16914fc35ccc06589d4de9a4ac1c200bd1d3059`, 912657 bytes.
- Live manifest and pack HEAD return 200 with a matching `X-File-SHA256`.
- Install root on this PC: `%LOCALAPPDATA%\Nexus\assets\icons`; `C:\Nexus` requires elevation.
- `scene_test.exe --assets-test --icon-dir=...` verifies exact sprite resolution, aspect, category fallback, missing pack, invalid PNG and cache hit.
