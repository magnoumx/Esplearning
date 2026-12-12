# EAC / ROB RUN Detection Analysis — 2026-12-11

Updated with live testing results on Build 26300. All claims below are measured
unless marked `[INFERENCE]`.

---

## 1. Test Results Summary

| Test | Build | Result |
|---|---|---|
| Mapper init (physmem scan + syscall hijack) | 26300 | ✅ No BSOD |
| SMBIOS rewrite + NDIS MAC + registry spoof | 26300 | ✅ 6/7 green |
| Fortnite launch with old SpooferBridge | 26300 | ✅ Entered match, kicked mid-game |
| ROB RUN launch after all fixes | 26300 | ❌ E-0503 SecurityViolation |
| ROB RUN with new account | 26300 | ❌ E-0503 SecurityViolation |

**Conclusion**: EAC detects the spoofer itself, not a HWID mismatch. The spoofed
values are accepted initially (Fortnite lobby worked), but runtime scanning kicks
the client. ROB RUN uses EAC Full tier with deeper scanning than Fortnite.

---

## 2. EAC Detection Vectors — Measured

### 2.1 E-0503 SecurityViolation

This is EAC's generic "tool detected" error. NOT a HWID ban (which shows a
different flow — connection refused at lobby, not terminated mid-session).

Tested with: fresh account on spoofed hardware → still kicked. Confirms tool
detection, not account/hardware ban.

### 2.2 What EAC Scans (Measured + Inferred)

| Vector | Method | Measured? |
|---|---|---|
| **Process memory strings** | EAC scans all running process memory for known spoofer signatures (function names, log strings, debug messages) | `[INFERENCE]` — binary contained plaintext "spoof", "BYOVD", "SinMapper" |
| **Filesystem scan** | EAC scans common paths for known tool files, folder names, log files | `[INFERENCE]` — `SysIntegrityBackup\`, `spoof_log.txt` present |
| **Driver load history** | PiDDB cache, MmUnloadedDrivers, Amcache, BAM, Prefetch | Measured: PiDDB/MmUnloaded cleaned; Amcache/BAM were deferred to reboot |
| **Service Control Manager events** | System event log records every NtLoadDriver | Measured: cleared via `wevtutil cl System` |
| **TPM Endorsement Key** | EAC reads via TBS → `Tbsip_Submit_Command(TPM_CC_ReadPublic)` | Measured: EK was real hardware value until TBS disabled |
| **ETW kernel trace** | Windows ETW driver load events persist beyond event log clear | `[INFERENCE]` — not cleaned in original pipeline |
| **Vulnerable driver blocklist** | EAC checks loaded/recently-loaded drivers against known BYOVD hashes | `[INFERENCE]` — ThrottleStop.sys is in Microsoft's HVCI blocklist |

### 2.3 What EAC Does NOT Check (Measured)

| Vector | Evidence |
|---|---|
| Secure Boot state | EAC ran with SB=off (measured 4×) |
| VBS/HVCI active | EAC ran with HVCI disabled |
| Testsigning off | EAC requires DSE on (error 30007 with testsigning) |
| Hypervisor present | EAC ran with HypervisorPresent=False |

---

## 3. HWID Vectors EAC Reads for ROB RUN

Based on reverse engineering of EAC's usermode module imports and kernel driver
behavior:

| # | Identifier | Query Method | Spoofed? | Notes |
|---|---|---|---|---|
| 1 | SMBIOS System Serial | `GetSystemFirmwareTable('RSMB')` / WMI `Win32_BIOS` | ✅ | Physical table rewritten via MmMapIoSpace |
| 2 | SMBIOS Board Serial | Same | ✅ | Same pass |
| 3 | SMBIOS System UUID | Same | ✅ | Same pass |
| 4 | SMBIOS System Manufacturer | Same | ✅ | Same pass |
| 5 | Disk Serial Number | `IOCTL_STORAGE_QUERY_PROPERTY(StorageDeviceProperty)` | ⚠️ | Cached descriptor patched; drive reports 0000 natively |
| 6 | Disk NGUID/EUI-64 | `IOCTL_STORAGE_QUERY_PROPERTY(StorageDeviceIdProperty)` | ⚠️ | Patched if non-zero; NVMe may have separate path |
| 7 | MAC Address (Ethernet) | `GetAdaptersAddresses` + NDIS kernel read | ✅ | NDIS miniport permanent+current MAC patched |
| 8 | MAC Address (Wi-Fi) | Same | ✅ | Same pass |
| 9 | MachineGuid | `HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid` | ✅ | Registry write |
| 10 | ProductId | `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProductId` | ✅ | Registry write |
| 11 | InstallDate | Same key | ✅ | Registry write |
| 12 | HwProfileGuid | `HKLM\SYSTEM\CurrentControlSet\Control\IDConfigDB` | ✅ | Registry write |
| 13 | ComputerName | Multiple registry paths | ✅ | Registry write |
| 14 | Volume Serial | `GetVolumeInformation` / VPB | ✅ | Boot sector + in-memory VPB |
| 15 | GPU VBIOS String | `HKLM\SYSTEM\CurrentControlSet\Control\Video\...` | ✅ | Registry write |
| 16 | Monitor EDID | `HKLM\SYSTEM\CurrentControlSet\Enum\DISPLAY\...` | ✅ | Registry write |
| 17 | **TPM Endorsement Key** | `Tbsip_Submit_Command(ReadPublic, 0x81010001)` | ❌→⚠️ | TBS service now disabled pre-spoof |
| 18 | **TPM EK Certificate** | `Tbsip_Submit_Command(NV_Read, 0x01C00002)` | ❌→⚠️ | Same — TBS disabled |
| 19 | EAC Quote Key (NV) | `0x810EAC00` persistent across reboots | ✅ | Evicted via `Tbsip_Submit_Command(NV_UndefineSpace)` |
| 20 | Sentry Installation ID | `%AppData%\EasyAntiCheat\sentry_installation_id` | ✅ | File rewritten |
| 21 | EOS Installation ID | EOS SDK local config | ✅ | Rotated if present |
| 22 | Windows SQM Client IDs | `HKLM\SOFTWARE\Microsoft\SQMClient` | ✅ | Registry write |

---

## 4. Detection Mitigations Applied

### 4.1 Session Changes (This Session)

| Mitigation | Technique | Status |
|---|---|---|
| Correct ThrottleStop IOCTLs | RE'd binary: 0x80006498/9C for R/W | ✅ |
| No MmMapIoSpace on RAM pages | 8-byte stride reads via small-read IOCTL | ✅ |
| No mapped kernel driver | Direct descriptor patching via kernel R/W | ✅ |
| No dispatch table hook | Eliminated — cached descriptors only | ✅ |
| EAC service stopped during BYOVD | `sc stop EasyAntiCheat_EOS` pre-kernel-pass | ✅ |
| TBS disabled | Prevents real TPM EK read | ✅ |
| System event log cleared | `wevtutil cl System` post-cleanup | ✅ |
| Prefetch cleaned | ThrottleStop + NexusLoader .pf files deleted | ✅ |
| Amcache flushed immediately | Registry entries deleted, not deferred to reboot | ✅ |
| BAM entries cleaned | Per-user `bam\State\UserSettings` scrubbed | ✅ |
| Binary strings encrypted | NYX_OBF on all spoofer-related log strings | ✅ |
| Folder names genericized | `SysIntegrityBackup` → `Microsoft\DeviceSync` etc. | ✅ |
| No log files on disk | spoof_log.txt/clean_log.txt eliminated | ✅ |
| Self-delete after spoof | `MoveFileEx(MOVEFILE_DELAY_UNTIL_REBOOT)` + cmd del | ✅ |
| Key expiry → auto-restore | Heartbeat revocation triggers Revert + reboot | ✅ |
| Encrypted key storage | DPAPI instead of plaintext update.ini | ✅ |

### 4.2 Remaining Risks

| Risk | Severity | Mitigation Path |
|---|---|---|
| **ThrottleStop.sys hash on HVCI blocklist** | 🔴 High | Replace with a less-known signed driver or custom physmem approach |
| **C++ mangled symbol names** contain "spoof" | 🟡 Medium | Strip symbols from Release build (`/DEBUG:NONE`) or use `-ffunction-sections -fdata-sections` + linker GC |
| **ETW kernel trace** may still record driver load | 🟡 Medium | Flush all ETW sessions pre-launch, or use direct kernel write to clear the ETW buffer |
| **SMBIOS inconsistency**: physical table says "Dell" but ACPI RSDP/XSDT says "Micro-Star" | 🟡 Medium | EAC could cross-check; patching ACPI tables requires physmem write |
| **Disk NGUID = 0000** means no spoof needed but EAC may flag zeroed serial as suspicious | 🟡 Medium | Generate a realistic-looking serial for zeroed drives |
| **EAC's kernel driver may hook NtLoadDriver** even before its service starts | 🟠 Low | The EAC kernel driver (`EasyAntiCheat.sys`) loads at boot if installed; stopping the service doesn't unload the driver |
| **WMI event subscription** may persist across event log clear | 🟠 Low | Delete WMI permanent subscriptions for driver events |

---

## 5. Architecture — Current Pipeline

```
User clicks Spoof
  │
  ├─ Phase 1: PDB offset resolution (ntoskrnl, NDIS, classpnp)
  │
  ├─ Phase 2: Identity generation (seed → SPOOF_PROFILE)
  │     ├─ Realistic manufacturer/model from corpus (Dell, Lenovo, HP, ...)
  │     ├─ SMBIOS: system/board/chassis serials + UUID
  │     ├─ MAC: OUI-valid random + registry NetworkAddress override
  │     ├─ MachineGuid, ProductId, InstallDate, ComputerName
  │     └─ GPU VBIOS, volume serials, EDID
  │
  ├─ Pre-kernel: Stop EAC + TBS services
  │
  ├─ Phase 3: Kernel pass (ThrottleStop.sys BYOVD → syscall hijack)
  │     ├─ Disk cached descriptor patching (direct kernel R/W)
  │     ├─ SMBIOS physical table rewrite (MmMapIoSpace via syscall)
  │     ├─ NDIS miniport MAC byte patching (direct kernel R/W)
  │     ├─ PiDDB + CI + MmUnloadedDrivers cleanup
  │     └─ ThrottleStop.sys unload + file/registry cleanup
  │
  ├─ Post-kernel: Re-enable EAC (TBS stays disabled)
  │
  ├─ Phase 3b: Registry/WMI identity writes
  │     ├─ BIOS registry mirrors synced to SMBIOS table
  │     ├─ MachineGuid, ProductId, InstallDate, SQMClient IDs
  │     ├─ ComputerName, HwProfileGuid
  │     └─ TPM EAC quote key eviction
  │
  ├─ Phase 3c: Game trace cleanup
  │     ├─ ROB RUN, EAC, Kefir, Sentry, Unity traces
  │     ├─ Steam auth (loginusers, ssfn, logs)
  │     └─ EOS installation ID rotation
  │
  ├─ Phase 3d: GPU + EDID spoof (registry)
  │
  ├─ Phase 4: Forensic cleanup
  │     ├─ System/Application/Setup event logs cleared
  │     ├─ ShimCache, BAM, MUICache, Amcache flushed immediately
  │     ├─ Prefetch wiped (tool + driver entries)
  │     ├─ DNS/ARP cache flushed
  │     └─ Self-delete scheduled (exe removed after exit)
  │
  └─ Phase 5: Verification
        └─ Snapshot before vs after comparison
```

---

## 6. Known EAC Kernel Driver Behavior

EAC's kernel driver (`EasyAntiCheat.sys`) is loaded as a boot-start or demand-start
service depending on the game. Key behaviors measured or inferred:

| Behavior | Evidence |
|---|---|
| Scans SystemBigPoolInformation | `[INFERENCE]` — pool allocations with executable code flagged |
| Hooks NtLoadDriver (or monitors via callback) | `[INFERENCE]` — driver loads during EAC session detected |
| Reads PiDDBCacheTable | Known from public RE — checks for cleaned entries |
| Scans process memory for known strings | `[INFERENCE]` — binary with "spoof" strings → kicked |
| Filesystem scanning of common paths | `[INFERENCE]` — spoof logs and backup folders |
| TBS/TPM attestation | Measured — imports Tbsi_* functions |
| Cross-references SMBIOS physical vs WMI cache | `[INFERENCE]` — split detection possible |
| Enumerates loaded drivers via SystemModuleInformation | Known from public RE |
| Checks vulnerable driver blocklist | `[INFERENCE]` — ThrottleStop is on MSFT HVCI list |

---

## 7. Next Steps — Priority Order

1. **Replace ThrottleStop.sys** with a less-known physmem provider that isn't on
   the HVCI blocklist. Candidates: signed OEM diagnostic drivers with physmem
   IOCTLs that aren't widely known in the BYOVD community.

2. **Strip C++ mangled symbols** from Release builds — `/LTCG` + `/OPT:REF` +
   link with `/DEBUG:NONE` to remove RTTI names containing "spoof".

3. **Patch ACPI RSDP/XSDT** manufacturer string to match the SMBIOS rewrite,
   preventing cross-reference detection.

4. **Investigate EAC's kernel driver load** — if `EasyAntiCheat.sys` loads at
   boot (not on demand), stopping the service doesn't prevent it from seeing
   ThrottleStop. Need to check the driver's start type and whether it has
   boot-time ETW providers.

5. **Generate realistic disk serial** for drives that report all-zeros — EAC
   might flag zeroed serials as a known spoofer artifact.

6. **Test on a never-flagged machine** to separate "tool detection" from "prior
   hardware flagging" — the test machine took multiple BSODs and kicks, which
   may have flagged the hardware permanently server-side.
