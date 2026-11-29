# Phase 7 — Text pipeline and the last renderer modules

Status: **done**. Every number is from a run on this machine.

## The cost that Phase 6 exposed

After the digest made the earlier numbers falsifiable, `labels` measured 6.75 ms -
the single most expensive layer, five times radar. The cause was structural:
`r_text_width()` built an `IDWriteTextLayout` to measure a string, and
`text_run()` built **another** for the same string to draw it. Every label paid
twice, and every constant string ("ARMOR", "CRCH", "FISTS") paid again for each
player.

## The fix

Two caches, one switch, both cleared by `gpu_begin()`:

| cache | key | serves |
|---|---|---|
| layout | font px + string bytes | both measuring and drawing |
| width | font px + string bytes | repeated measurements of a constant |

`layout_for()` returns one DWrite layout with a ref-count for the cache and one
for the caller, so measure-then-draw is a single layout creation.

Measured as a median of five runs at 40 ticks, `--no-text-cache` as the control:

| component | cache on | cache off | speed-up |
|---|---|---|---|
| labels | 2.836 ms | 5.213 ms | **1.84x** |
| all | 5.347 ms | 9.157 ms | **1.71x** |

The A/B switch exists so the claim is measurable in one binary rather than
asserted across two builds.

## Output unchanged, proved

An optimisation that alters the command stream is a rewrite. All ten baseline
digests from Phase 6 still match:

```
all       digest=0xf0c6aa34200cf549 commands=7988
boxes     digest=0x4d041f9d0bd5b319 commands=3080
skeleton  digest=0x4ec3f3732f05d60c commands=1980
labels    digest=0x804c4bd36f287386 commands=1878
head      digest=0x51341570c358ab01 commands=220
oof       digest=0x273bdf1b068faf16 commands=400
radar     digest=0x3e986487f7af09c9 commands=830
loot      digest=0xea582f3752d17dcb commands=20
world     digest=0xb0986889d308799b commands=140
vehicles  digest=0x480f839af16bbc3d commands=160
```

Cache on and cache off also produce the same digest, which is the property that
makes the cache legitimate: it changes when the layout is built, never what is
drawn.

## The last two modules

| module | contents |
|---|---|
| `render/rr_boxes.c` | `draw_box`, snapline, health (rail / bar / pips), head dot, corpse cross |
| `render/rr_plates.c` | name plate, role tag, weapon, range, hiding/in-vehicle/crouch/armor/down tags |

The per-contact body was a 480-line loop. It is now a `CONTACT` struct resolved
once per player - feet, head, box rectangle, colour, line width - then three
calls in the original order:

```c
boxes_draw(&ct, vw, vh);
skin_draw_skeleton(...);      /* still inline in rr_draw.c */
plates_draw(&ct, &plates_drawn);
```

`rr_draw.c` went from 1226 lines (Phase 5) to 420.

## The bug the digest caught in this very refactor

First compile of `rr_plates.c` produced

```
render\rr_plates.c(51): warning C4047: '<': 'int *' differs in levels of indirection from 'int'
```

`plates_drawn` arrived as `int*` but the moved code still tested it as a value:

```c
if (b->show_name && plates_drawn < 14 && ...)   /* pointer < 14 */
++plates_drawn;                                  /* pointer++ */
```

Both compile. Both are wrong: the plate budget never fired, so no plates were
drawn at all. The digest showed it immediately (`labels` dropped from 1878 to
1390 commands), and after `*plates_drawn` the count returned to 1878 exactly.

A C4047 warning is easy to scroll past. A 488-command deficit is not.

## State

```
build_port     BUILD_OK   0 errors   3 pre-existing warnings
build_loader   BUILD_OK
1_run\Nexus.exe == 5_src_loader
1_run\RobRunPort.exe == 2_src_port   (19:41, 3 957 760 B)
scene_test     BUILD_OK, 10/10 digests match
```

## Remaining

1. **Text layout is still built once per string per frame**, not reused across
   frames. Across-frame reuse would need eviction and invalidation on font
   change; the per-frame cache is the safe half and it is already 1.84x.
2. **The skeleton block is the last inline drawing in `rr_draw.c`** (~45 lines
   with joint dots and the torso fallback). It belongs in `rr_skin.c`; the
   digest makes that move safe.
3. **The digest suite is still not in CI.** One command per component, ten
   components, four seconds total - it is cheap enough to run on every build and
   it has now caught two real regressions.
