# PRIVILEGED INVENTORY — read-only, never executed

**Status:** Phase 00-D. No driver, mapper or `.sys` file was loaded, installed,
signed or run. Everything below is file inspection.

## Artefacts on disk

| File | Bytes | SHA-256 (first 32) | Role |
|---|---|---|---|
| `3_src_driver/driver.sys` | 20 480 | `195707cbc76565ee249700c29340db9d` | WmPort kernel driver build output |
| `1_run/driver.sys` | 20 480 | `195707cbc76565ee249700c29340db9d` | identical copy shipped in `1_run` |
| `1_run/kernel-mode.sys` | 20 480 | `195707cbc76565ee249700c29340db9d` | third copy, same bytes under a different name |
| `1_run/RTCore64.sys` | 40 688 | `a4f44e267698d47f6a905e96b356582b` | vulnerable third-party driver used as a mapping carrier |
| `1_run/kd2.exe` | 222 720 | `d82a3863449dd99813cab06b1a4d9a54` | mapper binary |
| `4_src_mapper/kd2_src/kdmapper/build/kdmapper.exe` | — | `d53fac05bb1d3ba77f7b07b27c0873e6` | mapper build output |

Three identical copies of the driver under three names (`driver.sys`,
`kernel-mode.sys`, and the source build) is a packaging smell: the loader picks
`1_run/driver.sys` by name, so the other two are dead weight or a fallback that
nothing documents.

## Driver wire surface (`3_src_driver/wm.h`)

| Item | Value |
|---|---|
| Device type | `0x29` (`WM_TYPE`) |
| Control code macro | `WM_CTL(fn) = (WM_TYPE << 16) | (fn << 2)` |
| Read | `WM_IO_READ` `fn 0x8A1` |
| Image base | `WM_IO_BASE` `0x8A2` |
| Unload | `WM_IO_UNLOAD` `0x8A3` |
| Write | `WM_IO_WRITE` `0x8A4` |
| PEB | `WM_IO_PEB` `0x8A5` |
| Region | `WM_IO_REGION` `0x8A6` |
| Batch read (≤64) | `WM_IO_BATCH` `0x8A7` |
| Process unlink/relink | `WM_IO_VEIL` `0x8A8` |
| Allocate in target | `WM_IO_ALLOC` `0x8A9` |
| Thread context | `WM_IO_CONTEXT` `0x8AD` |
| Mouse packet injection | `WM_IO_MOUSE` `0x8AE` |

`wm_drv.c` is 1 388 lines and registers `IRP_MJ_DEVICE_CONTROL` at line 1280.
The dispatcher body was not reviewed line-by-line in Phase 00 — that is Phase 11
(read-only security review).

## Mapper surface

`4_src_mapper/kd2_src/kdmapper/**` plus prebuilt `kdmapper.exe` /
`kdmapper2_rtcore.exe`. It maps the driver through `RTCore64.sys`. Build
artefacts (`.obj`, `.tlog`, `.iobj`, `.ipdb`) are checked in — 40+ files of
build output, which inflates the tree and can leak local paths.

## Risk classification

| Risk | Detail |
|---|---|
| Kernel execution | Loading `driver.sys` requires elevation and test-signing; not performed |
| Vulnerable driver | `RTCore64.sys` is a known CVE carrier (arbitrary physical memory write); mapping through it is defensive-review material only |
| Process veil | `WM_IO_VEIL` unlinks a process from the active list — the "stealth" surface named as excluded in `MASTER_PLAN.md` §1.5 |
| Mouse injection | `WM_IO_MOUSE` writes kernel mouse packets — input synthesis, excluded from new work |
| Signed binaries | Signing state not inspected (would need `signtool verify`, read-only) |

## What Phase 00 asserts

- Files exist and their hashes are recorded.
- The control-code surface is transcribed from the header, not guessed.
- **No execution, no installation, no signing operation.**

## Addendum — the mapper build tree

`4_src_mapper/kd2_src/kdmapper/build/` contains 40+ intermediate files
(`.obj`, `.tlog`, `.iobj`, `.ipdb`, `.recipe`, `.lastbuildstate`). They are
checked in, which both inflates the repository and embeds absolute local paths
inside `.tlog` files. Recorded as ISSUES I-018; cleanup belongs to Phase 11.
