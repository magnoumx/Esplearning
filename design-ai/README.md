# Nexus design workspace

Purpose: hand a clean, self-contained brief and the real game art to an external AI/designer
so it can return a better overlay/card/icon design and working HTML/CSS/JS code.

Everything in this folder is **design material**, not the shipped overlay.

## Contents

| Path | What |
|---|---|
| `PROMPT.md` | Paste this into the design AI |
| `assets/game-icons/` | 539 extracted game sprites (items, vehicles, UI) |
| `assets/car-icons/` | The 59 vehicle sprites, easy to browse |
| `SPEC.md` | Current card/icon/color contract the overlay already knows |
| `RETURN_HERE.md` | Drop the AI's returned code here |

## How to use

1. Give the AI `PROMPT.md` and the two asset folders.
2. Ask for one self-contained HTML prototype first (card gallery + theme editor).
3. Put the returned files under `RETURN_HERE/`.
4. The overlay integration step maps the returned tokens/components to
   `2_src_port/NxMenu.html` and the native draw modules.

## Wording

Use **Nexus Tactical HUD**, **game session overlay**, **tactical display**, or
**game assistant**. Avoid words the design model may reject.
