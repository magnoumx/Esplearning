# SINGLE_BUILD — user-mode build and packaging (corrected)

**Verified against the source tree at `5a50bcd` (2026-11-30).** This document
replaces an older version that named a driver (`SmxRing`) and a device path
(`\Device\SmxRing*`) that do not exist in this repository.

## What actually gets built

| Component | File | Real size (2026-11-30) | What it is |
|---|---|---|---|
| Overlay | `2_src_port/RobRunPort.exe` | 3 966 976 B (3.78 MiB) | D3D11/D2D overlay + WebView2 menu. **Does not contain the mapper.** |
| Offline harness | `2_src_port/scene_test.exe` | ~616 KB | 14 deterministic scenes, digests, PNG capture, suites |
| Loader | `5_src_loader/Nexus.exe` | 4 724 224 B (4.51 MiB) | Packed overlay + mapper + driver + WebView2Loader |
| Kernel driver | `3_src_driver/driver.sys` | 20 480 B (20 KiB) | `WmPort` implementation, device `\Device\NxPort` |
| Mapper | `1_run/kd2.exe` | 222 720 B | kdmapper build; carries `RTCore64.sys` as the vulnerable driver |

The driver is **20 KiB**, not "~150 KB". Its name is `WmPort`
(`3_src_driver/wm_drv.c`), not `SmxRing`.

## Build order

```
2_src_port\build_port.bat      -> RobRunPort.exe, copies to ..\1_run, runs the
                                  render gate (digest + projection + pose + frame
                                  + motion + config + 10 golden images)
5_src_loader\build_loader.bat  -> packs payloads from ..\1_run:
                                  overlay.enc, mapper.enc, driver.enc, wv2.enc
                                  -> Nexus.exe, copied to ..\1_run and ..\dist\release
```

The loader reads its payloads from `..\1_run` **at build time**. A missing
payload fails the build with `pack: cannot read <path>`; a *stale* payload
(older overlay still lying in `1_run`) is embedded silently. Build the overlay
first, then the loader.

## Driver surface (from `3_src_driver/wm.h`)

| Direction | IOCTL | Function |
|---|---|---|
| read | `WM_IO_READ` | target memory |
| read | `WM_IO_BASE` | image base |
| read | `WM_IO_PEB` | target PEB |
| read | `WM_IO_REGION` | one region descriptor |
| read | `WM_IO_BATCH` | up to 64 reads per call |
| write | `WM_IO_WRITE` | target memory |
| write | `WM_IO_ALLOC` | allocate in target |
| control | `WM_IO_UNLOAD` | drop the DOS link |
| control | `WM_IO_VEIL` | unlink/relink a process (registry `SYSTEM\NxPort\Veil`) |
| control | `WM_IO_CONTEXT` | thread register snapshot |
| control | `WM_IO_MOUSE` | kernel mouse packet injection |

Device: `\Device\NxPort` (+ `\DosDevices\` alias unless
`SYSTEM\NxPort\Symlink = 0`). The client probes `\Device\NxPort*` first.

## Release artefacts

`dist/release/` contains `Nexus.exe`, `RobRunAIO.exe`, their `.ini` files,
`README.txt`, and `CHECKSUMS.sha256` generated at packaging time. Verify with:

```powershell
cd dist\release
Get-FileHash -Algorithm SHA256 Nexus.exe, RobRunAIO.exe | Format-List
```

## Troubleshooting (real causes)

| Symptom | Cause | Check |
|---|---|---|
| Build fails at step 10 | a renderer/case/golden changed | the gate prints the failing case; `tools/verify_render.ps1 -Update` only if intended |
| Loader build says `pack: cannot read …` | `1_run` payload missing | run `build_port.bat` first |
| Overlay runs but draws nothing | licence gate (`rr_auth_live()` false) | run `--selftest`; a live session needs a valid key |
| Driver device not found | driver not loaded, or symlink disabled | look for `\Device\NxPort`; check `SYSTEM\NxPort\Symlink` |
| Overlay refuses a build | `.text` hash stamp mismatch | rebuild with `build_port.bat` |

## Privileged note

Loading `driver.sys` or running `kd2.exe` needs elevation and, for
`RTCore64.sys`, a machine where a known-vulnerable driver is acceptable. Neither
is part of the user-mode build or the automated tests. See
`docs/QA/PRIVILEGED.md`.
