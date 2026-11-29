# Phase 6 — Renderer modules and a proof that nothing changed

Status: **done**. Every number below is from a run on this machine.

## The instrument that made the split safe

A refactor of 500 lines of drawing code is only as safe as the check behind it.
Statistics were too weak (Phase 3 compared averages), so this phase added a
**draw-command digest**: an FNV-1a hash over every primitive the renderer issues,
in order, including text bytes and font size.

```c
void     gpu_digest_reset(void);   /* enable and clear  */
uint64_t gpu_digest_value(void);   /* the hash           */
uint32_t gpu_digest_commands(void);/* how many primitives */
```

Off by default: the shipping overlay pays one predictable branch per primitive.
If the command stream is identical, the image is identical - that is a stronger
claim than any screenshot diff, and it needs no GPU capture.

## What the digest found before the split

```
digest=0x14650fb0739d0383 commands=0
```

`0x14650fb0739d0383` is the FNV offset basis: **not one primitive was issued**
for any component. `draw_esp` returns at

```c
int licensed = rr_auth_live() ? 1 : 0;
if (!licensed) return;
```

and the harness has no licence cookie. Every render measurement in Phase 3 was
measuring an early return. Two consequences:

- Phase 3's table was noise; it has been corrected in place with re-measured
  numbers.
- The harness now provides `int rr_auth_live(void) { return 1; }` and links
  without `rr_auth.c`.

The digest found, in one line, a defect that four phases of timing data hid.

## The split

| module | lines | contents |
|---|---|---|
| `render/rr_skin.c` | 219 | chams, skeletal overlay, rig diagnostics, held visual pose |
| `render/rr_radar.c` | 154 | minimap contacts, world-prop visibility, local-vehicle lookup |
| `render/rr_vehicles.c` | 147 | hull outline, class glyph, vehicle chams |
| `render/rr_loot.c` | 50 | carryable and container markers |
| `render/rr_oof.c` | 44 | off-screen chevrons |
| `render/rr_render_internal.h` | 56 | the only coupling between modules |
| `rr_draw.c` | 614 (was 1226) | contact resolution, boxes, health, plates, aim lines, dispatch |

The header declares the seven cross-module entry points plus the shared
`CHAM_VISUAL_POSE` type, which had been private to `rr_draw.c` and had to move
with the code that owns it.

## Verification

Ten scenarios, before and after the split, byte-for-byte:

| component | scene | digest | commands |
|---|---|---|---|
| all | crowd | `0xf0c6aa34200cf549` | 7988 |
| boxes | crowd | `0x4d041f9d0bd5b319` | 3080 |
| skeleton | crowd | `0x4ec3f3732f05d60c` | 1980 |
| labels | crowd | `0x804c4bd36f287386` | 1878 |
| head | crowd | `0x51341570c358ab01` | 220 |
| oof | crowd | `0x273bdf1b068faf16` | 400 |
| radar | crowd | `0x3e986487f7af09c9` | 830 |
| loot | world | `0xea582f3752d17dcb` | 20 |
| world | world | `0xb0986889d308799b` | 140 |
| vehicles | vehicles | `0x480f839af16bbc3d` | 160 |

`MATCH` on all ten. Identical command stream, identical order, identical
parameters - the split moved code and changed nothing else. Repeated runs of the
same scenario also produce the same digest (`0x2f90a68e4c82d530`, 16200 commands
twice), so the check itself is deterministic.

## Re-measured cost, now that drawing actually happens

| component | draw_ms avg | draw_ms max |
|---|---|---|
| all | 6.769 | 20.528 |
| **labels** | **6.749** | 20.210 |
| vehicles | 2.437 | 12.453 |
| world | 1.433 | 11.030 |
| radar | 1.271 | 5.625 |
| oof | 1.259 | 12.556 |
| boxes | 1.097 | 8.410 |
| loot | 0.995 | 12.077 |
| head | 0.757 | 5.030 |
| skeleton | 0.684 | 6.332 |

`labels` is the whole frame. 5754 primitives for 30 ticks is ~190 DWrite runs
per frame, and `r_text_width` builds an `IDWriteTextLayout` to measure every
label before drawing it. That is the next performance target, and it is now
visible because the digest made the previous numbers falsifiable.

## Two findings recorded, not fixed

1. **`show_containers` and `show_doors` are world props gated by `master_loot`.**
   Kinds 1-6 are routed to the loot master, but 3 (containers) and 4 (doors) are
   props. The harness had to enable both masters to make the world layer draw at
   all, which is how the mismatch surfaced.
2. **`rr_hiding` / world-prop categories are spread across two switches each.**
   `world_marker_visible()` has 25 cases and the master routing has one `if`;
   the two disagree for exactly the kinds in point 1.

## Remaining

1. **Text measurement is uncached.** The same label string is measured once for
   the plate and again for the outline pass; caching `r_text_width` per string
   per frame is the obvious fix.
2. **The digest is not in CI.** It is a one-command check (`scene_test
   --only=X --digest`) but nothing runs it automatically before a build.
3. **`rr_draw.c` still holds the per-contact body** - box, health, head dot and
   plates are inline in a 480-line loop. They are the next module, and the digest
   makes that move safe too.
