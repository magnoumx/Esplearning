# Phase 3 — Renderer split into components

Status: **done on the extracted surface**. Measurements from runs on this machine.

## What was split

`rr_draw.c` held projection, geometry, label placement, the palette and every
per-feature drawing routine in one file. Four of those five had no dependency on
a game, a driver or a window, so they now live where they can be tested:

| Moved to `rr_render.c` | Was | Now |
|---|---|---|
| projection | `game_w2s()` called per point, focal length recomputed | `projection_init()` once per frame + `projection_point()` |
| bounding-box geometry | inline min/max in three draw routines | `screen_rect_from_points()` |
| label de-confliction | `label_place()` with a 15 px upward push | same contract, fan-out left/right so clusters do not climb off-screen |
| palette | `slot_color` / `role_color` / `player_color` / `loot_color` / `world_kind_color` | `style_slot` / `style_role` / `style_player` / `style_loot` / `style_world_kind` |

`rr_draw.c` kept every drawing routine and now calls the extracted functions.
No file was moved blindly: the drawing code needs GPU state, a config and a
window; the extracted code needs none of them.

## Acceptance test 1 — projection equivalence

The split is only legitimate if it produces the same pixels. 4000 random points
through both paths:

```
projection_agree=4000 disagree=0 worst_px=0.000000
RESULT OK
```

Zero disagreement includes the front/behind-camera classification, which is the
part that silently breaks when a projection is re-derived. `--proj-test` is now a
permanent harness mode.

## Acceptance test 2 — component isolation

`--only=<component>` switches every layer off, then re-enables exactly one. Each
run is deterministic across repeats:

| component | draw_ms avg | draw_ms max | commands |
|---|---|---|---|
| all | 6.769 | 20.528 | 24516 |
| boxes | 1.097 | 8.410 | 9492 |
| skeleton | 0.684 | 6.332 | 6102 |
| labels | 6.749 | 20.210 | 5754 |
| head | 0.757 | 5.030 | 678 |
| oof | 1.259 | 12.556 | 1200 |
| radar | 1.271 | 5.625 | 2490 |
| loot | 0.995 | 12.077 | 60 |
| world | 1.433 | 11.030 | 420 |
| vehicles | 2.437 | 12.453 | 480 |

30 ticks, 1920x1080; `crowd` for the player layers, `world` for loot and props,
`vehicles` for the hull layer.

> **Correction, added in Phase 6.** The first version of this table was
> measured while `draw_esp` returned at the licence gate: `rr_auth_live()` is
> false in the harness, so every "component" measured only `gpu_begin`/`present`
> and the early return. The digest test exposed it (`commands=0`). The numbers
> above are the re-measured ones, and they reverse the earlier conclusion.

Three facts worth naming:

- **`labels` is the most expensive layer at 6.75 ms**, not radar. Text layout
  dominates: 5754 commands for 30 ticks is ~190 DWrite runs per frame, and
  `r_text_width` creates a `IDWriteTextLayout` per label to measure it.
- **`all` (6.77 ms) is almost exactly the `labels` cost.** The other layers hide
  inside the same frame because the GPU work overlaps; the CPU-side text
  measurement does not.
- **Sum still exceeds the whole** (14.4 ms of parts vs 6.77 ms together) because
  per-layer state and font binding are shared once per frame.

## Closed

- Duplicate palette: `rr_draw.c` had its own `slot_color`; the extraction deleted
  it and rewired 26 call sites, so one owner remains.
- Duplicate label state: `g_labels` existed in both files; now only `rr_render.c`.
- `LABEL_RECT` redefinition found by the compiler on first link, which is the
  check working as intended.

## Remaining, named rather than deferred silently

1. **The drawing routines still call `game_w2s()` directly**, not
   `projection_point()`. They now agree exactly (test 1), so switching them is a
   mechanical change with a proved oracle - but it is 40+ call sites and belongs
   in the pass that also removes `game_w2s` from the public header.
2. **`rr_draw.c` is still ~1100 lines** holding nine draw routines. Splitting it
   per feature (`draw_boxes`, `draw_radar`, `draw_loot`, ...) into `render/` is
   the next structural step; the isolation harness already exercises each one, so
   that split can be verified component by component.
3. **No PNG capture yet.** The isolation suite proves determinism of statistics,
   not of pixels. `--only` plus a screenshot per component is the natural
   completion, and it needs the WIC capture path noted in Phase 1.
