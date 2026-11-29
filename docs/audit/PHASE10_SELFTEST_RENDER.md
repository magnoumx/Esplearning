# Phase 10 — The binary verifies itself

Status: **done**, with one measured discrepancy left open and named at the end.

## What this phase set out to do

Phase 9 left one item: `--selftest` did not exercise the renderer, because a
digest needs a real window and a D2D device. That is now done: the shipped
binary draws ten scenes through its own draw path and checks the command stream.

## 1. One configuration, one scene, two binaries

The harness and the overlay had separate ideas of what a test frame is: the
harness built its config in `rr_esp_stub.c`, the overlay would have had to
duplicate it. Both now call the same functions:

| function | file | used by |
|---|---|---|
| `br_render_test_defaults(BR_Config*)` | `render/rr_test_config.c` | harness stub, `--selftest` |
| `br_render_test_isolate(BR_Config*, const char*)` | same | harness `--only=`, `--selftest` |
| `br_render_digest_case(...)` | same | `scene_test --digest`, `--selftest` |

`br_render_digest_case` owns the buffers (static, not stack), the scene ticks,
the surface size and the camera, so neither caller can drift in any of them.

That extraction is itself verified: the harness digests were re-measured after
it and still match the Phase 6 table exactly (`all` `0xf0c6aa34200cf549` /
7988, `boxes` `0x4d041f9d0bd5b319` / 3080, `labels` `0x804c4bd36f287386` / 1878).

## 2. The self-test draws

```
[PASS] render digest all      2412232ac13f499b cmds=7864 entities=40
[PASS] render digest boxes    09a6cb719953c8a7 cmds=3024 entities=40
[PASS] render digest skeleton 759430683ff7b551 cmds=1944 entities=40
[PASS] render digest labels   98449ad59ec19c5f cmds=1850 entities=40
[PASS] render digest head     ee17f28ff90425bd cmds=216  entities=40
[PASS] render digest oof      02d43fad569f120d cmds=400  entities=40
[PASS] render digest radar    3e986487f7af09c9 cmds=830  entities=40
[PASS] render digest loot     1db39f3168e7e46f cmds=20   entities=10
[PASS] render digest world    0abe0bcebd955c47 cmds=140  entities=10
[PASS] render digest vehicles b098c948d994977d cmds=160  entities=5
SELFTEST OK (0 failures)
```

Each case runs **twice in the same process** and must produce the same digest,
count and entity total. That is the failure mode a single run cannot see: a
renderer reading a static buffer, a stale cache or an uninitialised field draws
a different scene the second time. It does not, in any of the ten cases.

## 3. What the self-test does not claim

The self-test does **not** compare against `render_digests.txt`. It compares a
case with itself. The golden table stays with the harness, which owns the claim
"the pixels have not changed since Phase 6".

The reason is a measured discrepancy, not a preference:

| case | harness | overlay | entities |
|---|---|---|---|
| all | `f0c6aa34…` 7988 | `2412232a…` 7864 | 40 = 40 |
| boxes | `4d041f9d…` 3080 | `09a6cb71…` 3024 | 40 = 40 |
| labels | `804c4bd3…` 1878 | `98449ad5…` 1850 | 40 = 40 |
| radar | `3e986487…` 830 | `3e986487…` 830 | **match** |
| oof | `273bdf1b…` 400 | `02d43fad…` 400 | 40 = 40 |

Same source, same shared config, same shared case runner, same scene, same
entity counts - and different command streams except for radar. Since the
inputs agree, something in the two binaries reads differently. Named candidates,
in order of likelihood:

1. **Draw state initialised before the case runs.** The overlay has already
   created its window, D2D device and text formats by the time the self-test
   starts; the harness creates them immediately before the first case. The
   Phase 7 text caches are cleared per frame, but `g_fmt_px` and the font
   metrics could already differ by one quantisation step.
2. **A static inside the renderer that survives startup.** `label_place`
   state is reset per frame, but `plates_drawn` and the aim statics are not.
3. **Float contraction.** The overlay compiles `.c` files without
   `/std:c++17`; the harness adds it. Both use `/O2`, so FMA contraction could
   differ on the same expression.

This is exactly the class of defect the digest was built to expose: identical
inputs, different output, and no screenshot would have said which.

### What the command-stream diff showed

Both binaries now dump their stream (`--dump=<name>` on the self-test,
`RR_DIGEST_DUMP=<name>` on the harness), one file per component. Diffing the
`boxes` case:

```
< line 1150.748 538.894 1155.579 538.894 00000000     harness
> line 1150.748 538.894 1155.578 538.894 00000000     overlay
< line 1505.539 538.928 1525.058 538.928 00000000     harness: a whole box
```

Two distinct effects, in order:

1. **A 0.001 px difference on the right edge of a box** while its left edge and
   top are identical. The box is `bw = bh * 0.52 + |hx - fx|`, so the differing
   input is the projected head, not the feet or the camera position. That is a
   last-bit float difference in one projected coordinate - one ulp at ~1155 px.
2. **A whole box present in one stream and absent in the other**, 48 lines and
   2 pens across the run. A contact whose projected box sits on a culling
   boundary (`bx < -200 || bx > vw + 200`) crosses it in one binary and not the
   other. Effect 1 is the cause of effect 2.

So the divergence is one float bit in a projection, amplified into a visible
structural difference by a threshold.

### Root cause, found and fixed

The harness owned a **second projection**. `rr_esp_stub.c` defined its own
`game_w2s()`:

| | shipped `game_w2s` (`rr_game.c`) | harness `game_w2s` (stub) |
|---|---|---|
| arithmetic | NDC in x and y, then map with `w`, `h` | `w/2 + cx*f/cz` with `f = (h/2)/tan(fov/2)` |
| basis | normalises `right`/`up`, rebuilds them if degenerate | uses them raw |
| cull | returns 0 outside ±1.2 NDC | returns 1 whenever in front |

Mathematically the same image, computationally a different order - hence the
last-bit difference - and a different cull rule, hence the whole missing box.
The harness was measuring a renderer that did not exist.

Fix: one function, `rr_project()` in `rr_render.c`, owns the arithmetic. The
reader's `game_w2s`, the harness's `game_w2s` and `projection_point` all call
it, so the three cannot drift again.

After the fix, the two binaries produce **identical** digests:

```
                         harness            overlay
all       crowd          2412232a… 7864     2412232ac13f499b 7864
boxes     crowd          09a6cb71… 3024     09a6cb719953c8a7 3024
skeleton  crowd          75943068… 1944     759430683ff7b551 1944
labels    crowd          98449ad5… 1850     98449ad59ec19c5f 1850
head      crowd          ee17f28f…  216     ee17f28ff90425bd  216
oof       crowd          02d43fad…  400     02d43fad569f120d  400
radar     crowd          3e986487…  830     3e986487f7af09c9  830
loot      world          9ca77bb6…   30     9ca77bb6b69b4503   30
world     world          e154190b…  170     e154190bfd3ca693  170
vehicles  vehicles       f2a0861f…  270     f2a0861fadb4c3c3  270
```

`render_digests.txt` was regenerated once (the harness now culls like the
renderer, so its numbers moved). The self-test now compares against the *same*
table - not a private one - and repeats each case to catch instability.

Both tools stay in the build: `gpu_digest_dump` (stream to file) and
`gpu_digest_tally` (per-kind counts) are what turned "digest differs" into the
two lines above.

## 4. Two bugs found by making the self-test draw

- **Stack overflow.** `RR_PLAYER players[RR_MAX_PLAYERS]` on a GUI-thread stack
  killed the process with `0xC00000FD` before the first case. It is static now,
  shared by both callers.
- **Licence gate.** `draw_esp` returned at `rr_auth_live()` - the same early
  return that had invalidated Phase 3's measurements. The self-test now sets an
  explicit `draw_set_license_bypass(1)` for its run and clears it afterwards, so
  shipping behaviour is unchanged.

## State

```
build_port     BUILD_OK   0 errors   3 pre-existing warnings
build_loader   BUILD_OK
1_run\RobRunPort.exe == 2_src_port                (21:38, 3 964 928 B)
1_run\Nexus.exe == 5_src_loader == dist\release   (21:40, 4 722 176 B)
selftest       SELFTEST OK (0 failures), 10 render cases deterministic
render gate    GATE_PASS: 10/10 digests + proj-test + pose-test
```

## Remaining

1. ~~The harness/overlay digest divergence~~ - **fixed**: one projection owns
   the maths, and both binaries now agree on all ten cases. The self-test checks
   the same table the build gate checks.
2. **`gpu_digest_tally`** was added to chase the divergence. The harness uses
   it to print a per-primitive breakdown; the shipping binary compiles it and
   never calls it. It is the right first step when the divergence is chased, so
   it stays until then.
3. **The self-test costs ~2 s and 80 MB** (window + D2D + ten scenes twice).
   Acceptable for `--selftest`, but it should not run on the overlay's normal
   start path; it does not.

## Addendum — two icon switches that did nothing

Reported from a live session: *"the car icons don't work and no other icon
works"*, with **Body silhouettes** on and **Vehicle shape = Outline**.

Both glyph paths were gated by a *label* cycle instead of by their own switch:

```c
/* vehicles, before */
if (mode != 0 && b->vehicle_icons && (shape == 0 || shape == 2)) icon(...);
/* loot, before */
if (!cfg->loot_icons) mode = 0;
if (mode != 0) icon(...);
```

With `shape == 1` (Outline) the vehicle glyph was suppressed no matter what the
silhouette switch said, and with `loot_label == 0` (Name only) the loot glyph
was suppressed no matter what the icon switch said. In both cases the user turned
something on and nothing changed - the worst kind of setting.

Fixed: the glyph follows its own switch in both paths. The shape cycle now only
decides the outline; the label cycle only decides the text. A fallback dot is
drawn when neither a glyph nor an outline is on screen, so a marker is never
invisible.

Verified visually in the shipped binary (`--demo --scene=vehicles`,
`--demo --scene=world`):

- `docs/audit/vehicle_icon.png` - a truck silhouette (trailer, cab, wheels) next
  to "TRUCK police 36km/h".
- `docs/audit/loot_icon_generic.png` - the generic loot ring for an item whose
  name has no glyph mapping, which is the correct fallback rather than nothing.

Command counts moved with the change, which is the proof it took effect:
`vehicles` 160 -> 270, `loot` 20 -> 30, `world` 140 -> 170.
