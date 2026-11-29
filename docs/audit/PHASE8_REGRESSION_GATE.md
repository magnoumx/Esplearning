# Phase 8 — The gate, and the last inline drawing

Status: **done**. Every claim below was produced by a run on this machine.

## 1. The digest suite is now a build gate

Phase 6 and 7 both ended with "the digest suite is not in CI". There is no CI
here, so the gate lives where a build actually happens.

| file | role |
|---|---|
| `2_src_port/render_digests.txt` | the expected table: component, scene, digest, command count |
| `tools/verify_render.ps1` | runs every row, compares, exits 1 on a mismatch |
| `2_src_port/build_port.bat` step 10 | rebuilds the harness and runs the gate; failure is `BUILD_FAIL -> render digest gate` |
| `BUILD.md` | documents the gate, `-Update`, and `SKIP_VERIFY=1` |

A real build:

```
[9/9] resources + link
stamped text=0x400 size=0x84217 at 0x111908

[10/10] render digest gate
all       crowd     PASS  f0c6aa34200cf549 cmds=7988
boxes     crowd     PASS  4d041f9d0bd5b319 cmds=3080
skeleton  crowd     PASS  4ec3f3732f05d60c cmds=1980
labels    crowd     PASS  804c4bd36f287386 cmds=1878
head      crowd     PASS  51341570c358ab01 cmds=220
oof       crowd     PASS  273bdf1b068faf16 cmds=400
radar     crowd     PASS  3e986487f7af09c9 cmds=830
loot      world     PASS  ea582f3752d17dcb cmds=20
world     world     PASS  b0986889d308799b cmds=140
vehicles  vehicles  PASS  480f839af16bbc3d cmds=160

render digest: 10/10 cases match
BUILD_OK  ->  RobRunPort.exe  (copied to ..\1_run)
```

## 2. The gate was proved to fail

A passing check proves nothing unless it can fail. One expected digest was
corrupted to `deadbeefdeadbeef` and the gate run:

```
render digest: 1 of 10 cases FAILED
gate_exit=1
GATE_FAIL
```

Then the row was restored and the gate returned `GATE_PASS`. The exit code was
checked directly, not through a pipe: `| tail` had reported `0` earlier because
a pipeline returns the last command's status, which is exactly the kind of false
pass this phase exists to remove.

## 3. The last inline drawing moved

`rr_draw.c` still held the skeleton block (~45 lines: joint dots, rig branches,
torso fallback). It is now `skin_draw_skeleton()` in `render/rr_skin.c`, so the
whole skeletal layer - chams, bones, joints - has one owner.

| file | lines after Phase 8 |
|---|---|
| `rr_draw.c` | **336** (was 1226 in Phase 5) |
| `render/rr_skin.c` | 300 |
| `render/rr_radar.c` | 154 |
| `render/rr_vehicles.c` | 147 |
| `render/rr_plates.c` | 165 |
| `render/rr_boxes.c` | 130 |
| `render/rr_loot.c` | 50 |
| `render/rr_oof.c` | 44 |

All ten digests match after the move, so the extraction changed no pixels.

## 4. A stray build argument removed

```
cl : Command line warning D9027 : source file 'rr_render_test.obj' ignored
```

The harness compile line for `rr_frame.c` still carried an object file from an
earlier edit. It was harmless - the file was also built on its own line - but a
build that warns about ignored inputs invites the next real warning being
ignored too. Removed.

## State

```
build_port     BUILD_OK   0 errors   3 pre-existing warnings (rr_mem C4267 x2, gpu C4005)
build_loader   BUILD_OK   Nexus embeds the current overlay from ..\1_run
1_run\Nexus.exe == 5_src_loader == dist\release   (19:56)
1_run\RobRunPort.exe == 2_src_port                (19:53, 3 958 784 B)
render gate    10/10 cases match; failure path proved
```

## Remaining

1. **The gate runs only on this machine's tick rate.** The digest covers
   geometry and text, not the windows that depend on `g_tick_period` (pose reuse
   and hold windows). Those are covered by `--pose-test` arithmetic instead, but
   the two suites are separate commands.
2. **`--selftest` does not call the digest suite.** A user running
   `RobRunPort.exe --selftest` gets the older checks; the gate needs the harness.
   Folding the digest into `--selftest` would make one command cover both.
3. **Cross-frame text layout reuse is still unimplemented.** The per-frame cache
   is 1.84x; an LRU across frames would need font-change invalidation, and the
   per-frame cache already removes the duplicate that dominated.
