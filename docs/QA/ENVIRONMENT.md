# ENVIRONMENT — developer PC and toolchain

**Collected:** 2026-11-30, Phase 00-A.
**Method:** read-only Windows CIM/PowerShell queries and `--version` probes. No
privileged binary was executed.

## Machine

| Item | Value | Source |
|---|---|---|
| OS | Windows 11 Pro, build 26300, version 10.0.26300 | `Win32_OperatingSystem` |
| CPU | 11th Gen Intel Core i7-11800H @ 2.30 GHz, 8 cores / 16 threads | `Win32_Processor` |
| RAM | 39.7 GB | `Win32_ComputerSystem.TotalPhysicalMemory` |
| Free disk (C:) | 37.7 GB | `Get-PSDrive C` |
| GPU 0 | Intel UHD Graphics, driver 30.0.101.2079, 1920x1080 @ 144 Hz | `Win32_VideoController` |
| GPU 1 | NVIDIA GeForce RTX 3060 Laptop GPU, driver 32.0.16.1742, 2560x1440 @ 144 Hz | `Win32_VideoController` |
| Displays | 2 (34x19 cm and 60x34 cm panels) | `WmiMonitorBasicDisplayParams` |
| Display scaling | 120 DPI = 125 % | `HKCU\Control Panel\Desktop\WindowMetrics\AppliedDPI` |

Two GPUs on one machine means the *renderer device* can differ between runs
depending on which adapter Windows picks. Record the adapter in any future GPU
measurement.

## Toolchain

| Item | Value | Source |
|---|---|---|
| Visual Studio | 18.12.12405.243, Community, `C:\Program Files\Microsoft Visual Studio\18\Community` | `vswhere -latest` |
| MSVC compiler | 19.52.37029 for x64 | `cl` after `vcvars64.bat` |
| `cl` on PATH | **no** — build scripts call `vcvars64.bat` themselves | `where cl` |
| Windows SDK | 10.0.22621.0, 10.0.26100.0 (and `wdf`) | `Windows Kits\10\Include` |
| WebView2 runtime | 158.0.4370.45 | `EdgeWebView\Application` |
| WebView2 SDK | bundled in `2_src_port/WebView2SDK` (no version marker in tree) | directory listing |
| Node.js | v22.23.2 | `node --version` |
| Python | 3.12 at `C:\Users\hgjk\AppData\Local\Programs\Python\Python312\python.exe` | path probe |
| GitHub CLI | 2.104.0; accounts `omarmohelal` (credential helper) and `magnoumx` (repo owner) | `gh auth status` |

## Repository

| Item | Value | Source |
|---|---|---|
| Path | `C:\Users\hgjk\Downloads\podkladka\podkladka` | `git rev-parse --is-inside-work-tree` |
| Origin | `https://github.com/magnoumx/Esplearning.git` | `git remote -v` |
| Base commit | `ad193621a2797e773f42eb35550de0117b5281f8` | `git rev-parse HEAD` before work |
| Work branch | `qa/phase00-baseline` (created in 00-A, work preserved) | `git branch --show-current` |
| Tracked files at base | 144 | `git ls-files \| wc -l` |

## Facts that affect testing

1. **125 % scaling.** Any pixel-tolerance test must state DPI. A "2 px at 1080p"
   tolerance is not the same at 96 and 120 DPI.
2. **Two adapters.** Device-lost/resize tests must say which adapter produced the
   baseline capture.
3. **`cl` is not on PATH.** Every build command in this repo sources
   `vcvars64.bat` first; scripts not doing so will fail with `cl not found`.
4. **No driver or mapper was executed.** Neither was the game.

## Not collected (no authorised source)

- Installed driver signing state, test-signing mode, WDK version beyond the
  presence of a `wdf` folder.
- Exact WebView2 SDK build number inside `2_src_port/WebView2SDK`.
