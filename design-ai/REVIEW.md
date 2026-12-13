# Review of the returned design

Files: `RETURN_HERE/index.html`, `RETURN_HERE/Nexus-FPS.html`,
`RETURN_HERE/Nexus-FPS-Preview.jpg`.

## Verdict

**Visual quality: high.** The composition is suitable for the overlay: compact
cards, real sprites, a calm compass, a restrained palette, readable distance
text, vehicle categories with icons, player/loot/container cards that share one
anatomy. It is a good target style.

**Suitable as the live settings menu right now: no.** It is a standalone HUD
prototype. It manages its own JavaScript `settings` object; it does not send
the native bridge messages (`set:<key>:<value>`, `col:<index>:r,g,b`,
`act:save`, `act:load`, `hello:`) and does not consume the host `state:<json>`
or `telem:<json>` messages. Dropping it in as `NxMenu.html` would look good but
every toggle/color would be cosmetic.

## Recommended path

1. Keep the current native menu working.
2. Feed `PROMPT_V2.md` to the design AI; it asks for the same visual system
   with the exact native bridge contract, one self-contained file.
3. When the returned file passes the bridge checklist, replace `NxMenu.html`.
4. Keep `Nexus-FPS.html` as the visual reference/preview.

## What to keep from the returned design

- Card anatomy: icon + short label + distance, one accent per state.
- Vehicle cards: sprite + category chip + distance, no raw model keys.
- Compass and bottom-center compact/detailed control.
- Bottom-left health/armor cluster and radar ring.
- Palette variables; they map almost 1:1 to `BR_COLOR_COUNT` slots.
- Gallery view for all vehicle sprites and fallback vectors.

## What not to copy blindly

- The eight-digit raw model names in the vehicle gallery are fine in a gallery,
  not in the in-game card.
- The prototype's local `settings` object; replace it with bridge state.
- The giant inline base64 asset blob is acceptable for a single-file preview,
  but the shipped menu is packed and decoded by `pack_menu.py`; keep the same
  one-file contract.
