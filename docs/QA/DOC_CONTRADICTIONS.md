# DOCUMENTATION CONTRADICTIONS — claims vs source

**Status:** Phase 00-E. Each row names the claim, the source fact and what Phase
11 must reconcile. No document was rewritten yet (that is explicitly Phase 11).

| # | Claim | Where | Source fact | Verdict |
|---|---|---|---|---|
| D-1 | `esp_font` slider (8-18 px) drives player labels, vehicle labels, loot pills and arrow distances | `PLAN.md:72-73` | `esp_font` is read only by `render/rr_loot.c:61` and `render/rr_oof.c:61`. Player labels hardcode 12 / 13.5 / 15 (`render/rr_plates.c`); vehicle labels hardcode 11 / 10.5 (`rr_draw.c`). No `esp_font` control exists in `menu.html` or `NxMenu.html` | **claim false for 3 of 4 surfaces, and the UI control is missing** |
| D-2 | Kernel driver is `driver.sys ~150 KB`, "SmxRing transport" | `SINGLE_BUILD.md:68` | `driver.sys` is 20 480 B; the driver is `WmPort` (`3_src_driver/wm_drv.c`, `wm.h`) | size and name both wrong |
| D-3 | `RobRunPort.exe` is `~2-3 MB`, "Mapper + Overlay combined" | `SINGLE_BUILD.md:67` | 3 966 976 B (3.78 MiB); the mapper (`kd2.exe`) is a separate payload packed by `5_src_loader`, not linked into the overlay | size and composition both wrong |
| D-4 | `5_src_loader` embeds payloads; loader is self-contained | `BUILD.md`, `5_src_loader/README.md` | `build_loader.bat:28-45` reads `..\1_run\RobRunPort.exe`, `kd2.exe`, `driver.sys`, `WebView2Loader.dll` at build time | true, but means a stale `1_run` silently ships (ISSUES I-013) |
| D-5 | "Vehicle outline ESP ... (Cars page → Vehicle shape: Icon/Outline/Both)" | `PLAN.md` §0 | The outline is drawn for `vehicle_shape >= 1`; the *glyph* now follows `vehicle_icons` independently (fixed 2026-11-29). With Outline selected, the glyph also draws | PLAN describes the old coupling |
| D-6 | `SINGLE_BUILD.md` tree lists `build_driver.bat (existing)` and a unified build | `SINGLE_BUILD.md:16-44` | `build_driver.bat` exists in `3_src_driver/`; the nested tree in the document does not match the current root layout | stale document |
| D-7 | `README.md` folder map lists `4_src_mapper/kd2_src/` as the mapper | `README.md` | correct, but omits the checked-in build artefacts (40+ files) that dominate the directory | incomplete, not false |

## Cross-document rule for later phases

`PLAN.md` checkboxes are **claims**, not evidence (`MASTER_PLAN.md` §0 says so
explicitly). Any checkbox that Phase 00–12 cannot back with a test or log must
be demoted, not copied forward.

## What Phase 11 must do

1. Rewrite `SINGLE_BUILD.md` from the actual tree and actual artefact sizes.
2. Remove or correct the `esp_font` claim, or implement the slider (Phase 06).
3. Decide the canonical menu page (`menu.html` vs `NxMenu.html`, ISSUES I-012).
4. Document the `1_run` → loader embedding dependency and its staleness risk.
