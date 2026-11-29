# PHASE 05 — golden images and GPU capture

**Status:** 05-A/05-B done for the synthetic renderer. Device-lost and resize
cases are not covered yet (they need a live swapchain).

## 05-A — capture path

`gpu_capture(path)` copies the current back buffer into a staging texture and
encodes PNG through WIC. Added to `gpu.cpp`, linked with `windowscodecs.lib`.

Two bugs found while building it, both caught by the image itself:

1. **Empty images.** The first capture happened before `EndDraw()`, so the D2D
   batch was still queued and every PNG hashed the same blank surface
   (`53e84da6…` for 8 of 10 cases). Fixed by flushing the batch inside
   `gpu_capture`.
2. **No COM.** WIC needs `CoInitializeEx` on the calling thread. The overlay
   gets it from WebView2; the offline harness had none, so `CoCreateInstance`
   failed silently. Added to `gpu_init`.

## 05-B — goldens

| Case | File | SHA-256 (first 12) |
|---|---|---|
| all | `all-crowd.png` | `f2c76a1c49f4` |
| boxes | `boxes-crowd.png` | `2264de2f5346` |
| skeleton | `skeleton-crowd.png` | `58cbd2d4765b` |
| labels | `labels-crowd.png` | `cdb7db989980` |
| head | `head-crowd.png` | `5dd584a7db32` |
| oof | `oof-crowd.png` | `fb8e29121ae7` |
| radar | `radar-crowd.png` | `9d588ec2b6a9` |
| loot | `loot-world.png` | `ff9b6edabe00` |
| world | `world-world.png` | `b2f3bca27dc2` |
| vehicles | `vehicles-vehicles.png` | `9d7660287d65` |

All ten are distinct (the earlier duplicate hashes were the empty-frame bug).
Capture is deterministic: `boxes-crowd.png` hashed identically across two
separate runs.

Manifest: `docs/QA/VISUAL_BASELINES/golden.sha256`. `tools/verify_render.ps1`
regenerates all ten into a temp directory, compares SHA-256, and fails the
build on any mismatch. Failure path proven by corrupting one hash → gate exit 1.

**Digest vs golden:** the digest proves the *command stream*; the golden proves
the *rasterised result*. A change that keeps the same primitives but alters
blending or clipping passes the digest and fails the golden.

## Not covered

| Item | Why |
|---|---|
| Device lost / resize | needs an interactive swapchain; the harness renders offscreen |
| Multi-monitor DPI | capture is 1920×1080 at 96 DPI; the machine runs 125 % scaling |
| Transparency against a real desktop | PNG has alpha; compositing over a background is not asserted |
| Real-game screenshots | needs an authorised live run (Phase 09) |
