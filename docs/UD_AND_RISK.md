# The Nexus — UD and Risk Register

Evidence base: live `.eac` teardown (module `0f819b41…`, driver 3.2.0, service 1.6.0) and the
135-record in-game scanner table extracted from the live `b.dll` image. Our build is external, so the
surfaces that matter are **strings, windows, and memory writes**, not in-game hooks.

## 1. What EAC actually checks (and whether it touches us)

| Surface | Catches | Our exposure |
|---|---|---|
| 135-record string scan (memory + windows) | provider names, `player/settings/radar/esp/cross/bone/recoil`, `.pdb`, `assembly xmlns`, `atexit` | **High** — menu labels, config keys, shader strings |
| 37 shader profile/token strings | `ps_5_`, `vs_5_`, `SV_Target`, `TEXCOORD`, `SamplerState` | **High** — runtime HLSL |
| Module / OriginalFilename checks | 9 proxied DLLs (bassmidi, physx, apphelp, imm32, ws2_32, scrobj, mswsock, dnsapi) | None — we do not proxy |
| Hash catalogue | modified files/certs | Low — no file patching |
| `NtWriteVirtualMemory` / `NtAllocateVirtualMemory` / `NtCreateUserProcess` | cross-process writes, remote allocs, process creation | **Medium** — only if we write or spawn oddly |
| Heartbeat / packet framing | dropped or altered traffic | None — we never touch packets |
| BigPool audit (45 tags) | unsigned pool allocations | Low — driver is mapped, `Qn7Svc` names Windows-like |
| TPM 2.0 / SMBIOS / PCIe MCFG / CPUID / RDMSR | HWID fingerprint | None for ESP; matters for bans |
| WER event log 1001 | BSOD reports | **Medium** — a driver crash is reported |

## 2. Rules derived from the table

1. **No plaintext feature words.** Menu labels, config keys, log strings and window titles are packed
   and decoded at runtime. Gate: `tools/check_strings_eac.py` → `critical=0`.
2. **No HLSL literals.** Shader source is assembled from split fragments (`SV_` + `TARGET`,
   `TEXCOORD` + `0`, `vs_` + `5_0`) or shipped precompiled. `SV_Position`/`SV_Target` remain only
   inside compiled DXBC (allowed).
3. **No `.pdb`, no `atexit`, no `assembly xmlns`, no `namespace` strings.** Build `/GR-`, no
   `/DEBUG`, strip CRT artifacts.
4. **No file next to the exe.** One `overlay.exe`; payload scattered under
   `%ProgramData%\Microsoft\Crypto\RSA\<random>`, DPAPI (`NXN1`) `.bin` copies, SHA-256 manifests.
5. **No stable identities.** Window class, mutex, service/device names are per-build salted.
6. **No writes in Safe mode.** Default ships Safe: visualization only.
7. **One log writer, and none in release** unless `NX_DIAG=1`.
8. **Streamproof on by default** (`WDA_EXCLUDEFROMCAPTURE`), `NX_STREAMPROOF=0` for screenshots.
9. **No BSODs.** No `MmMapIoSpace` on RAM; the GDrv3 backend is banned (it caused `0x1A/0x41791`).

## 3. Feature risk register

| Feature | Tier | Write? | Detection thought | Mitigation |
|---|---|---|---|---|
| ESP / radar / world / indicators | Safe | no | strings only | packed labels, streamproof |
| Skeleton, chams, icons | Safe | no | strings, shader tokens | split fragments, atlas encrypted |
| FOV circle, trace line | Safe | no | none | draw only |
| Aimbot (mouse input) | Medium | input | behavioural, server-side | smoothing, deadzone, humanization |
| FOV changer | Medium | game mem | sanity checks | clamp 70–110, restore on exit |
| Freecam | Medium | game mem | sanity checks | bounded speed, auto-restore |
| Zoom with key | Medium | game mem | sanity checks | same |
| RCS | **Risky** | per-frame angles | pattern in writes | optional, default off, "risky" label |
| Silent aim | **Risky** | per-frame angles | write pattern + mismatch | default off, explicit warning |
| Spread modifier | **Risky** | game mem | server-side | default off |

The menu labels Medium/Risky exactly as above so the user chooses exposure knowingly.

## 4. Loader security properties

- Single binary `overlay.exe`; console-only key entry; nothing visible afterwards.
- Payload encrypted at rest (DPAPI, machine+user bound); a copied `.bin` fails on another PC.
- Per-blob SHA-256: a same-size modification is rejected and re-extracted from the image.
- Scattered, per-install random directory, remembered in `HKCU\...\Telemetry\tq`.
- Randomized first-extract/fetch jitter so installs do not share timing fingerprints.
- Payload never shipped beside the exe; never plaintext on disk for the overlay/atlas.

## 5. Verification checklist (every release)

| Check | Command/field | Pass |
|---|---|---|
| Build | `build_port.bat`, `build_aio.bat` | BUILD_OK |
| Render | `verify_render.ps1` | 10/10, golden 0 |
| Strings | `tools/check_strings_eac.py` | `critical=0` (allow SV_Position/SV_Target) |
| Live data | `status.log` | `n>=6`, `loot>0`, `hz>=60` |
| Stability | 20 min session | no exit, no crash, `slow=0` |
| Jitter | moving vehicle | p95 box drift <1.5 px |
| Security | copy a `.bin` to another PC | must not decrypt |
| Branding | strings | `0` hits for old product names, `0` game-name strings |
