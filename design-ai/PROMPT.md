# Prompt — Nexus Tactical HUD / Card & Icon Redesign

You are a senior game-UI engineer and visual designer. Build a complete, production-quality
HTML/CSS/JS design and working prototype for a **Windows game session overlay** called
**Nexus**. Do not call it a cheat, trainer, hack, or mod. Call it a **game HUD / tactical
overlay / session assistant**.

## Inputs

- `assets/game-icons/` — 539 real in-game item/vehicle/UI sprite PNGs.
- `assets/car-icons/` — the vehicle sprites extracted from the game pack (59 PNGs).
- Use these images directly where they help. Do not invent brand logos or copy unrelated art.

## What to design

One cohesive visual language for:

1. **Player cards** — compact, readable at 1080p/1440p/4K. Name, role tag, distance,
   health/armor rails, status chips (downed, arrested, in vehicle), clan/party marks.
2. **Vehicle cards** — short category label (`CAR`, `POL`, `SUV`, `PU`, `VAN`, `TRUCK`,
   `SPORT`, `BIKE`, `BOAT`, `HELI`), real model icon from the pack, optional speed and
   occupant count. Never print long raw model keys.
3. **Loot / container / world cards** — item sprite, rarity border/chip, name, distance,
   value. Compact enough that a dense scene stays readable.
4. **Icon system** — one family for vehicles, weapons, loot, world fixtures. Use the game
   sprites first; provide clean vector fallbacks when a sprite is missing.
5. **Radar / minimap markers** — role colors, vehicle glyphs, loot dots, off-screen arrows.
6. **Menu / settings surface** — compact dark panel, tabs, toggles, sliders, color pickers,
   keybind rows, live preview. No horizontal scrollbar, no clipped labels.

## Visual direction

- Dark charcoal/slate surfaces with a green/cyan Nexus accent. **Not pure black.**
- Clear hierarchy: 14–16 px primary labels, 11–12 px secondary text, 2 px strokes,
  6 px bars. One accent per state, not rainbow soup.
- Role palette: neutral contact, hostile/robber, police, civilian, clan/party, local player,
  downed. Provide separate visible/occluded variants.
- Health ramp: green > 60%, amber 25–60%, red < 25%. Armor rail distinct.
- Rarity ramp: none/common/uncommon/rare/epic/legendary/exotic.
- Cards should feel like one system: same corner radius, border, spacing, label baseline,
  icon box, and shadow.
- Everything must stay readable over bright sand, dark interiors, and motion.

## Technical requirements

- Single self-contained HTML file is preferred (`index.html` + optional `style.css`/`app.js`).
- No external network requests, no CDN, no frameworks required. Vanilla JS + CSS + inline SVG.
- Responsive to a 4480×1440 overlay area; also works at 1920×1080.
- 60 FPS friendly: no layout thrash, no per-frame DOM creation for static cards.
- Use CSS variables for every color, size, radius, and spacing token.
- Include a **live demo state** with realistic sample players, vehicles, loot, and radar.
- Include a **theme editor** that changes CSS variables live and exports a JSON theme.
- Include a **card gallery** page/section showing every card type and every vehicle icon.
- Use the car sprites from `assets/car-icons/` in the vehicle gallery and cards.
- Accessibility: focus states, keyboard navigation, reduced-motion media query, DPI-safe text.

## Deliverable format

Return:
1. The full code for every file you create (paths + contents).
2. A short design rationale (tokens, hierarchy, card anatomy, icon rules).
3. A checklist of what is interactive in the prototype.
4. Any asset that is missing, so it can be extracted later.

Do not return a plan only. Return working code that can be opened directly in a browser.
