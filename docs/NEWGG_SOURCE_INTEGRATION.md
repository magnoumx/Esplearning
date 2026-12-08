# Working internal source — import and port plan

Imported from `newgg-source_[unknowncheats.me]_` into `vendor/robrun-internal/`.

## What it is

- Complete in-process `RobRunInternal.dll` with ImGui menu, ESP, aim, visibility, chams, silent aim, no-recoil/no-spread and world markers.
- `RR-Injector.exe` + `Driver.sys` (binary-only dependency) from the same source.
- It runs inside `ROB RUN.exe`, so `il2cpp_*` API and class lookups work there. This explains most of our external overlay's `0 players` problem.

## Build

```bat
cd vendor\robrun-internal
build.bat
```

Outputs in `vendor\robrun-internal\dist\`: `RobRunInternal.dll`, `RR-Injector.exe`, `Driver.sys`.

Use `tools\build_robrun_internal.ps1` to build and copy them to `1_run\`.

## What to port into Nexus

Priority 1 — class/entity discovery:
- `Internal/game/rr_game.c` in-process `resolve_class_api` + `il2cpp_thread_attach`; reference for a mapped helper in our loader.
- `Internal/internal/rr_int_mem.c` read transport and preload path.

Priority 2 — ESP visual style:
- `Internal/features/esp/rr_draw.c`: corner boxes, gradient fill, health ramp, role/status labels, weapon icons, skeleton validation, radar, OOF arrows, loot cards.
- Port into our split renderer: boxes → `2_src_port/render/rr_boxes.c`; labels/health/weapon → `render/rr_plates.c`; skeleton → `render/rr_skin.c`; radar → `render/rr_radar.c`; OOF → `render/rr_oof.c`; loot/world → `render/rr_loot.c`.

Priority 3 — aim:
- `Internal/features/aim/rr_aim.c`: target selection, visibility, prediction, FOV normalization.
- `Internal/internal/rr_enhancements.cpp`: silent aim, no recoil, no spread, no flash.
- `Internal/game/rr_weapon_patch.h` and `rr_enhancements.h` for save/restore semantics.

Priority 4 — menu/features:
- `Internal/ui/amphetaminehaxx/src/ui/tab/*` for complete toggle layout and defaults.
- Copy labels/defaults; switch host only if needed.

## UD rules for the port

- Never LoadLibrary an unsigned DLL. Manual-map and erase headers.
- Do not reuse a detected driver binary; rebuild/mutate driver and IOCTL layout.
- No predictable temp files, no chatty logs, no named mutex/class that identifies the cheat.
- Use in-process class resolution via a mapped helper, not external API calls.
- Verify module unlink/handle hiding with `--probe` and a live game session.

## Fallback runtime

The vendor DLL is a working reference/fallback. Do not replace our loader/menu until the ported features build and are live-verified.
