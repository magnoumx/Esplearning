# ARCHITECTURE — producer → consumer map

**Status:** initial, Phase 00-A. Line numbers are from the working tree at
`fa7c5f7` (base `ad19362` + today's refactor). Re-check if the file moved.

## Layers

```
                    ┌─────────────────────────────────────────────┐
  target process →  │ rr_game.c   reader: discovery, snapshots    │
  (or rr_scene.c    │             camera, projection (rr_project) │
   fixtures)        └───────────────┬─────────────────────────────┘
                                    │ RR_PLAYER[] + RR_CAMERA
                                    ▼
                    ┌─────────────────────────────────────────────┐
                    │ rr_esp.c    app lifecycle, input, double-   │
                    │             buffer publication, WM_PAINT    │
                    └───────┬──────────────────────┬──────────────┘
                            │ paint snapshot        │ config
                            ▼                       ▼
              ┌──────────────────────┐   ┌──────────────────────────┐
              │ rr_draw.c            │   │ menu_webview.cpp         │
              │  + render/* modules  │   │  WebView2 host, menu.html│
              │  draw_esp()          │   │  br_get() config         │
              └──────────┬───────────┘   └──────────────────────────┘
                         │ primitives
                         ▼
              ┌──────────────────────┐
              │ gpu.cpp/.h           │  D3D11 + D2D + DComp swapchain
              │  digest + text cache │
              └──────────┬───────────┘
                         │ present
                         ▼
                    compositor
```

## Verified data flow (file:line at this commit)

| Producer | Consumer | Evidence |
|---|---|---|
| `rr_game.c:game_snapshot()` | `rr_esp.c` reader loop | `rr_esp.c` calls `game_snapshot(tmp, …)` |
| `rr_esp.c:1115-1124` double buffer `g_buf[2]`, `g_front` | `WM_PAINT` at `rr_esp.c:1699` | `draw_esp(paint_players, …)` under `EnterCriticalSection(&g_cs)` |
| `frame_publish()` in `rr_esp.c:1122` | `frame_render()` on paint | `rr_frame.c` counters printed by `rr_game.c:game_status` via `rr_frame_timing()` |
| `menu_webview.cpp:br_get()` (config, line 1046) | `rr_draw.c`, `render/*` | `BR_Config*` read on every frame |
| `draw_esp()` | `gpu.cpp` primitives | `gpu_begin()` at `rr_esp.c:1698`, `gpu_present()` at 1713 |
| `rr_scene.c:scene_build()` | `--demo` and `scene_test` | pure function of (scene, tick) |
| `rr_replay.c` delivery plans | `--demo`, harness | `replay_frame()` |

## Modules (purpose, size)

| File | Purpose | Lines |
|---|---|---|
| `rr_esp.c` | Win32 app shell, hotkeys, snapshot publication, paint, offline modes | ~3 900 |
| `rr_game.c` | Target discovery and reads, camera, `rr_project`, pose cache | ~8 000 |
| `rr_draw.c` | Orchestrates one frame: contacts, boxes, health, aim lines | 336 |
| `render/rr_skin.c` | Chams, skeleton, rig diagnostics | 300 |
| `render/rr_radar.c` | Minimap, world-prop visibility | 154 |
| `render/rr_vehicles.c` | Hull outline, class glyph, vehicle chams | 147 |
| `render/rr_plates.c` | Name/weapon/range/state text | 165 |
| `render/rr_boxes.c` | Box, snapline, health styles, head dot, corpse cross | 130 |
| `render/rr_loot.c` | Loot and container markers | 50 |
| `render/rr_oof.c` | Off-screen chevrons | 44 |
| `render/rr_render_internal.h` | The only coupling between the above | 88 |
| `render/rr_test_config.c` | Shared test config, isolation, digest case runner | 148 |
| `rr_frame.c/.h` | Acquisition/age/render/interval, pose windows, clock guard | 139 |
| `rr_render.c/.h` | `rr_project` (the single projection), labels, palette, geometry | 253 |
| `rr_scene.c/.h` | 14 deterministic scenes | 259 |
| `rr_replay.c/.h` | identity/delayed/missing/repeated/reorder delivery | 94 |
| `gpu.cpp/.h` | D3D11/D2D/DComp, text cache, digest/tally/dump | ~1 000 |
| `menu_webview.cpp`, `menu.html` | Settings UI and host | n/a |
| `5_src_loader/loader.cpp` | Packaging, embedded payload, hash stamp | n/a |
| `3_src_driver`, `4_src_mapper` | **Privileged, read-only inventory** | n/a |

## Threads and shared state

- Reader thread publishes snapshots under `g_cs` (critical section) into
  `g_buf[back]`, then flips `g_front`.
- Paint runs on the window thread, copies the front buffer under the same lock,
  then draws without holding it.
- `g_frame`/`g_frame_stats` are written by the reader and read by the painter;
  counters are plain integers today (not atomic) — *SUSPECTED* data race, not
  reproduced.
- Config (`br_get()->…`) is read by the reader and written by the WebView
  thread; fields are plain integers — same suspicion.

## Known gaps in this map

- `rr_aim.c` is *not* drawn here; it is targeting logic and belongs to the
  owned-arena phase. It is linked into the overlay.
- `rr_auth.c` (licence) gates `draw_esp`; the harness and self-test bypass it
  explicitly (`draw_set_license_bypass`).

## Frame contract (Phase 02)

A published frame carries, and the painter asserts:

| Field | Meaning | Invariant |
|---|---|---|
| `seq` | publication counter, monotonic for the process lifetime | never reset on detach, so the painter's repeat/gap logic stays valid |
| `tick` | reader tick the scene was sampled at | strictly increases while attached |
| `acquire_ms` | how long the snapshot took | 0 when the demo path synthesises it |
| `publish_ms` | `timeGetTime()` at publication | used for sample age |
| `camera_tick` | tick the camera was refreshed at | equal to `tick` in a consistent frame; older = skew |
| `generation` | world identity (`game_world_addr()`) | changes only when the world does; 0 = unknown |
| `entities`, `camera_valid` | payload shape | `entities > 0` and `camera_valid` for a drawable frame |

Counters that prove a violation are in `FRAME_STATS`:

- `generation_mismatch` — a frame whose generation differs from the previous
  one (entities and camera from two worlds).
- `repeated`, `missing`, `reordered` — painter saw the same, skipped or older
  `seq`.
- `camera_skew` — painted with a camera sampled before the entities.
- `stale` — painted later than `frame_stale_budget()` allows.

All five are produced by one function, `frame_paint_seq()` / `frame_publish()`,
and are checked by `scene_test --frame-test` (six cases) inside the build gate.

### Detach behaviour

On game exit the reader calls `game_clear()` and zeroes `generation` and
`camera_tick` but **not** `seq`. Rationale: a reattach to a different world must
not be reported as a mixed frame, and a reset `seq` would make the painter count
the first new frame as reordered.

## Coordinate conventions (Phase 03)

| Convention | Value | Where enforced |
|---|---|---|
| World handedness | right-handed, +Y up, +Z forward into the screen | camera basis in `rr_project` |
| Units | metres for positions, centimetres in the settings file (divided by 100 before use) | `rr_game.c`, `rr_draw.c` |
| FOV | **vertical**, degrees; horizontal is derived from the aspect ratio | `rr_project`: `tan_half = tan(fov/2)`, `ndc_x /= aspect` |
| Screen space | pixels, origin top-left, +X right, +Y down | `rr_project` |
| Cull | behind camera when `cz <= 0.05`; off-screen when `|ndc| > 1.2` | `rr_project` returns 0 |
| DPI | projection is in device pixels; DPI scaling happens in window placement, not in the maths | none needed |

### Measured conformance

`scene_test --proj-suite` compares `rr_project` against an independent
double-precision reference built from the same camera basis, over 8 poses
(forward, yaw ±, pitch ±, roll ±, mixed) × 4 resolutions (16:9 1080p, 21:9
1080p, 4:3 1080p, 16:9 720p) × up to 600 points each:

- worst-case error **0.0003 px**, P95 **0.0002 px**, zero front/behind
  mismatches, zero NaN.
- target from `MASTER_PLAN.md` §6 is P95 ≤ 2 px at 1080p; the measured value is
  four orders of magnitude inside it.

The suite is part of `tools/verify_render.ps1`, so the build gate runs it.
