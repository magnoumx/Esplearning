# Nexus HUD layout editor (owned game-development fixture)

**Status:** working standalone prototype in `ui/hud-editor/index.html`.
**Not embedded** in the overlay, loader or protected-game runtime; it opens as a local
HTML tool for the owned development fixture. No game memory, input automation or network
access is used.

## Reused Nexus tokens

Green ramp (`#00B501` / `#5CE86A` / `#A6F5AD`), deep green-black glass, `--font-display`
Chakra Petch stack, `--font-text` Barlow stack, compact 10–13 px UI text, 1 px green
hairlines, 5–10 px radii and the same focus ring/tooltip/toast treatment as Classic.
No blue or grey SaaS palette, no oversized cards.

## Implemented surface

- **Horizontal category tabs:** Layout, Labels, Typography, Colour, Presets.
- **Left property inspector:** 200 px column at ≥640 px; stacks above the preview below.
- **Right character preview:** owned SVG sample character, not game data, with an explicit
  “Owned fixture · sample character” note.
- **Draggable annotation labels:** name, distance, weapon and role tag; pointer drag with
  optional snapping to thirds/centre and visible snap guides.
- **Typography controls:** size, weight, tracking; live CSS variables.
- **Colour controls:** name, distance, weapon, tag and accent colour wells.
- **Layout controls:** reset layout, optional grid, optional snap guides, selected-label
  arrow-key nudging, Delete resets the selected label.
- **Undo/redo:** bounded history for drag, type, colour, preset and nudge actions.
- **Presets:** Compact, Classic, Minimal; saved profile via localStorage plus explicit
  Save/Load profile actions.
- **Background contrast previews:** Dark, Night, Light, Green stage backgrounds.
- **Filtering:** compact property filter in the inspector.
- **Compact status/toasts:** sample-character status pill and transient toast messages.
- **Responsive:** no horizontal page overflow at 600, 420 or 980 CSS px; below 640 px the
  inspector stacks and the stage keeps a minimum height.
- **Reduced motion:** ambient animation disabled under `prefers-reduced-motion`.

## Verification

| Check | Result | Evidence |
|---|---|---|
| Load at 600×840 | 5 tabs, 4 labels, scrollWidth 600 = clientWidth | `docs/ui/evidence/hud-editor/hud_600.png` |
| 420×700 | scrollWidth 420 = clientWidth; tabs remain usable | `hud_420.png` |
| 980×840 | side-by-side inspector/preview, no page overflow | `hud_980.png` |
| Drag + snap | name label moved to 43.15 % / 25 %, undo enabled | headless Chrome interaction |
| Typography | size changed to 17 px live | headless Chrome interaction |
| Preset + undo | Minimal applied (Night), undo restored Dark | headless Chrome interaction |
| Filter | `snap` shows only “Snap guides” row | headless Chrome interaction |
| Keyboard | Arrow keys nudge selected label; Ctrl+Z/Ctrl+Y undo/redo; Delete resets | code + interaction |

## Limits / next integration steps

- Preview uses a fixed SVG sample character; a real owned-game render target is not wired.
- Profile Save/Load is local to the page; no shared appearance codec with Classic yet.
- Snap guides are placement guides only; no grid quantization for export.
- No HUD element list beyond name/distance/weapon/tag yet (health, armour, party markers
  can be added as another label role).
- Not embedded in `RobRunPort.exe`; opening the tool is manual and developer-only.
