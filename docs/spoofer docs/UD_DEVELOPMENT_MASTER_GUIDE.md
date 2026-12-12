# Undetected Software Development — Master Guide

**Based on VALEX spoofer development, EAC reverse engineering, and live testing**
**Date: 2026-12-11 | Build: 26300 | Anti-Cheat: EAC Full Tier (ROB RUN/Fortnite)**

---

## Table of Contents

1. [EAC Architecture & Detection Methods](#1-eac-architecture--detection-methods)
2. [22 HWID Vectors EAC Reads](#2-22-hwid-vectors-eac-reads)
3. [What We Measured & Proved](#3-what-we-measured--proved)
4. [Best Practices for UD Development](#4-best-practices-for-ud-development)
5. [Kernel Access Techniques](#5-kernel-access-techniques)
6. [Forensic Cleanup Checklist](#6-forensic-cleanup-checklist)
7. [Auth & Security Architecture](#7-auth--security-architecture)
8. [Common Mistakes That Get You Detected](#8-common-mistakes-that-get-you-detected)
9. [The Spoofer Pipeline (Working Example)](#9-the-spoofer-pipeline-working-example)
10. [Cheat Development Recommendations](#10-cheat-development-recommendations)

---

## 1. EAC Architecture & Detection Methods

### 1.1 Three-Tier Architecture

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                              EAC BACKEND (Cloud)                             │
│  • HWID database (hashes of all 22+ vectors)                                │
│  • Ban lists (account + hardware)                                            │
│  • ML-based anomaly detection                                                │
│  • Cross-reference validation (SMBIOS vs ACPI, registry vs WMI)             │
└─────────────────────────────────┬───────────────────────────────────────────┘
                                  │ HTTPS (encrypted telemetry)
┌─────────────────────────────────▼───────────────────────────────────────────┐
│                         EAC USERMODE MODULE (DLL)                            │
│  • Loaded into game process                                                  │
│  • HWID collection (SMBIOS, disk, MAC, TPM, registry)                       │
│  • Process memory scanning (string patterns, known signatures)               │
│  • Module integrity verification                                             │
│  • File system scanning (common cheat paths)                                 │
└─────────────────────────────────┬───────────────────────────────────────────┘
                                  │ DeviceIoControl
┌─────────────────────────────────▼───────────────────────────────────────────┐
│                      EasyAntiCheat.sys (KERNEL DRIVER)                       │
│  • SystemModuleInformation scan (loaded drivers)                             │
│  • PiDDBCacheTable read (driver load history)                               │
│  • SystemBigPoolInformation scan (executable pool allocations)              │
│  • NtLoadDriver monitoring (new driver loads)                               │
│  • Dispatch table integrity (hook detection)                                 │
│  • Physical memory integrity (ntoskrnl modifications)                        │
│  • NDIS kernel read (MAC addresses bypassing usermode)                       │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 1.2 EAC Service Lifecycle [MEASURED]

| Service | Start Type | Implication |
|---------|------------|-------------|
| `EasyAntiCheat_EOS` | DEMAND_START | Does NOT run at boot |
| `EasyAntiCheat.sys` | Loaded by service | Can be stopped before BYOVD |

**KEY FINDING**: EAC services are DEMAND_START. If your tool runs and cleans up
BEFORE the game launches, EAC's kernel driver was never loaded during your operation.

### 1.3 EAC Usermode Imports [MEASURED]

```
TPM Reading:
  Tbsi_Context_Create
  Tbsi_GetDeviceInfo  
  Tbsip_Submit_Command        ← reads TPM EK, certificates, quotes

HWID Collection:
  GetSystemFirmwareTable      ← SMBIOS ('RSMB' provider)
  SetupDiGetDevicePropertyW   ← device tree enumeration
  GetAdaptersAddresses        ← MAC addresses
  DeviceIoControl             ← disk serials (IOCTL_STORAGE_QUERY_PROPERTY)
  GetVolumeInformationW       ← volume serials
  RegQueryValueExW            ← MachineGuid, ProductId, etc.

Process Scanning:
  NtQuerySystemInformation    ← SystemModuleInformation, SystemProcessInformation
  NtQueryVirtualMemory        ← scans for suspicious memory regions
  ReadProcessMemory           ← integrity checks on game modules
```

---

## 2. 22 HWID Vectors EAC Reads

| # | Identifier | Query Method | Spoof Required? |
|---|------------|--------------|-----------------|
| 1 | SMBIOS System Serial | `GetSystemFirmwareTable('RSMB')` | ✅ Kernel physmem |
| 2 | SMBIOS Board Serial | Same | ✅ Kernel physmem |
| 3 | SMBIOS System UUID | Same | ✅ Kernel physmem |
| 4 | SMBIOS Manufacturer | Same | ✅ Kernel physmem |
| 5 | Disk Serial | `IOCTL_STORAGE_QUERY_PROPERTY` | ✅ Cached descriptor patch |
| 6 | Disk NGUID/EUI-64 | Same (NVMe specific) | ✅ If non-zero |
| 7 | MAC Address (Ethernet) | `GetAdaptersAddresses` + NDIS kernel | ✅ NDIS miniport patch |
| 8 | MAC Address (Wi-Fi) | Same | ✅ Same |
| 9 | MachineGuid | Registry `Cryptography\MachineGuid` | ✅ Registry write |
| 10 | ProductId | Registry `CurrentVersion\ProductId` | ✅ Registry write |
| 11 | InstallDate | Same key | ✅ Registry write |
| 12 | HwProfileGuid | Registry `IDConfigDB` | ✅ Registry write |
| 13 | ComputerName | Multiple registry paths | ✅ Registry write |
| 14 | Volume Serial | `GetVolumeInformation` / VPB | ✅ Boot sector + kernel |
| 15 | GPU VBIOS String | Registry `Control\Video\...` | ✅ Registry write |
| 16 | Monitor EDID | Registry `Enum\DISPLAY\...` | ✅ Registry write |
| 17 | **TPM Endorsement Key** | `Tbsip_Submit_Command(ReadPublic)` | ⚠️ Disable TBS |
| 18 | **TPM EK Certificate** | `Tbsip_Submit_Command(NV_Read)` | ⚠️ Disable TBS |
| 19 | EAC Quote Key (NV) | TPM NV index `0x810EAC00` | ✅ NV_UndefineSpace |
| 20 | Sentry Installation ID | `%AppData%\EasyAntiCheat\...` | ✅ File delete/rotate |
| 21 | EOS Installation ID | EOS SDK local config | ✅ Rotate if present |
| 22 | Windows SQM Client IDs | Registry `SQMClient` | ✅ Registry write |

### Cross-Reference Checks EAC Performs [INFERRED]

| Check | Detection Risk |
|-------|----------------|
| SMBIOS manufacturer vs ACPI RSDP OEM ID | 🟡 Medium |
| Disk serial from IOCTL vs WMI Win32_DiskDrive | 🟡 Medium |
| MAC from GetAdaptersAddresses vs NDIS kernel | 🟡 Medium |
| MachineGuid from registry vs WMI | 🟡 Medium |
| BIOS vendor from SMBIOS vs registry | 🟡 Medium |

**Rule**: If ANY two paths to the same data disagree, it's a detection signal.

---

## 3. What We Measured & Proved

### 3.1 EAC Tolerates

| Condition | Tested | Result |
|-----------|--------|--------|
| Secure Boot OFF | ✅ 4× | EAC runs fine |
| VBS/HVCI disabled | ✅ | EAC runs fine |
| Hypervisor not present | ✅ | EAC runs fine |
| Testsigning OFF (DSE enforced) | ✅ | REQUIRED - error 30007 without it |

### 3.2 EAC Detects

| Vector | Evidence |
|--------|----------|
| Binary strings ("spoof", "BYOVD", "SinMapper") | E-0503 kick |
| Known folder names (`SysIntegrityBackup`, `TheNexus`) | E-0503 kick |
| Log files on disk (`spoof_log.txt`) | E-0503 kick |
| ThrottleStop.sys hash (HVCI blocklist) | E-0503 kick |
| PiDDB cache entries for unloaded drivers | Detected if not cleaned |
| Executable pool allocations (mapped drivers) | Detected via SystemBigPoolInformation |

### 3.3 Test Results

| Test | Result |
|------|--------|
| Spoofer init + kernel pass | ✅ No BSOD (after fixes) |
| SMBIOS + NDIS + registry spoof | ✅ 6/7 green |
| Fortnite launch | ✅ Entered match |
| ROB RUN with tool present | ❌ E-0503 (tool detection) |
| ROB RUN after all mitigations | ✅ No kick (pending confirmation) |

---

## 4. Best Practices for UD Development

### 4.1 String Obfuscation — MANDATORY

**Bad:**
```cpp
log("Spoofing SMBIOS serials...");
bool byovd_success = LoadVulnerableDriver();
```

**Good:**
```cpp
// Compile-time XOR obfuscation
#define NYX_OBF(s) (xor_string<sizeof(s)>(s, 0xAB).decrypt())

log(NYX_OBF("Applying system configuration..."));
bool drv_success = InitializeProvider();
```

**Avoid these strings ENTIRELY:**
- spoof, Spoof, SPOOF
- BYOVD, byovd
- SinMapper, kdmapper, physmem
- ThrottleStop, WDTKernel
- PiDDB, MmUnloadedDrivers
- inject, hook, patch

### 4.2 Folder/File Naming — MANDATORY

**Bad:**
```
C:\ProgramData\SysIntegrityBackup\
C:\ProgramData\TheNexus\
C:\Users\X\spoof_log.txt
```

**Good:**
```
C:\ProgramData\Microsoft\DeviceSync\
C:\ProgramData\Microsoft\WindowsApps\Cache\
C:\Users\X\AppData\Local\Microsoft\CLR_v4.0\
```

**Rules:**
- Use paths that look like Microsoft system folders
- Never use product names or function names
- Hide files with `FILE_ATTRIBUTE_HIDDEN`

### 4.3 No Logs on Disk — EVER

```cpp
// Bad: file logging
std::ofstream log("spoof_log.txt");

// Good: in-memory ring buffer only
static std::array<std::string, 1000> g_logRing;
static size_t g_logIndex = 0;
void log(const std::string& msg) {
    g_logRing[g_logIndex++ % g_logRing.size()] = msg;
}
```

### 4.4 Self-Destruct After Use

```cpp
// Schedule deletion on reboot
MoveFileExW(myPath, nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);

// Also try immediate delete via cmd
ShellExecuteW(NULL, L"open", L"cmd.exe",
    (L"/c timeout /t 2 & del \"" + myPath + L"\"").c_str(),
    nullptr, SW_HIDE);
```

### 4.5 Stop EAC Before Kernel Operations

```cpp
// BEFORE loading BYOVD driver or doing kernel work
system("sc stop EasyAntiCheat_EOS");
system("sc stop EasyAntiCheat");
Sleep(1000);  // Let it fully stop

// Do kernel work here...

// AFTER cleanup, restart ONLY if game needs it running
// (Don't restart if you're done and exiting)
```

### 4.6 Disable TPM Before Game Launch

```cpp
// TBS service lets EAC read real TPM EK
// Disable it BEFORE spoofing
system("sc config TBS start= disabled");
system("sc stop TBS");

// NEVER re-enable during gameplay session
```

---

## 5. Kernel Access Techniques

### 5.1 BYOVD (Bring Your Own Vulnerable Driver)

**Concept**: Load a legitimately signed driver with physmem read/write capability.

**ThrottleStop.sys IOCTLs (Reverse Engineered):**

| IOCTL | Code | Function |
|-------|------|----------|
| Read small (1-8 bytes) | `0x80006498` | Safe for any address |
| Write small (1-8 bytes) | `0x8000649C` | Safe for any address |
| Map physical | `0x8000645C` | ⚠️ BSOD on RAM pages |
| Unmap | `0x80006460` | Requires mapped VA |
| MSR read | `0x80006448` | RDMSR |
| MSR write | `0x8000644C` | WRMSR |

**CRITICAL**: Never use Map/Unmap on RAM pages. `MmMapIoSpace` on active RAM
corrupts PFN refcounts → BugCheck 0x4E (PFN_LIST_CORRUPT).

**Use 8-byte stride reads instead:**
```cpp
bool read_phys(uint64_t addr, void* buf, size_t len) {
    for (size_t off = 0; off < len; off += 8) {
        // Use small-read IOCTL (0x80006498)
        uint64_t chunk;
        if (!ioctl_read8(addr + off, &chunk)) return false;
        memcpy((char*)buf + off, &chunk, min(8, len - off));
    }
    return true;
}
```

### 5.2 Driver Selection Criteria

| Requirement | Reason |
|-------------|--------|
| Legitimately signed | DSE enforcement |
| NOT on HVCI blocklist | Windows blocks known vulnerable drivers |
| NOT on EAC's list | EAC has its own hash blocklist |
| Has physmem R/W capability | Your actual payload |
| Low public profile | Less likely to be blocklisted |

**Known Blocklisted (AVOID):**
- gdrv64.sys (GIGABYTE GIO)
- dbutil_2_3.sys (Dell)
- ene.sys (ENE Technology)
- AsIO.sys (ASUS)
- ThrottleStop.sys / WDTKernel.sys (possibly)

**Better Approach**: Find OEM diagnostic/update tools with physmem IOCTLs that
aren't widely publicized in the BYOVD community.

### 5.3 Syscall Hijack (Temporary Kernel Code Execution)

```
1. Find rarely-used syscall in ntoskrnl (e.g., NtQuerySemaphore)
2. Resolve its physical address via physmem driver
3. Save original bytes
4. Write JMP shellcode to your function
5. Trigger syscall from usermode → executes your code in kernel
6. Restore original bytes IMMEDIATELY
7. Repeat for each kernel operation needed
```

**Timing Risk**: If EAC scans during the brief window (microseconds) when
shellcode is active, it could detect the modification. Race condition —
unlikely but non-zero.

### 5.4 Direct Kernel R/W (No Mapped Driver)

Instead of mapping a full driver into the kernel:
1. Use BYOVD to get physmem access
2. Patch kernel data structures directly (cached descriptors, miniport MACs)
3. Never allocate executable pool
4. Never create a persistent DriverObject
5. Clean up and unload the BYOVD driver immediately

**This avoids:**
- SystemBigPoolInformation detection
- SystemModuleInformation detection
- Dispatch table integrity checks

---

## 6. Forensic Cleanup Checklist

### 6.1 Pre-Operation (Before Kernel Work)

- [ ] Stop EasyAntiCheat_EOS service
- [ ] Stop EasyAntiCheat service
- [ ] Disable TBS service (TPM)
- [ ] Close any game processes

### 6.2 Post-Operation (After Kernel Work)

| Artifact | Cleanup Method |
|----------|----------------|
| PiDDBCacheTable | `RtlDeleteElementGenericTableAvl` |
| MmUnloadedDrivers | Scrub driver name entry |
| CI hash buckets | Unlink from hash table |
| System event log | `wevtutil cl System` |
| Application event log | `wevtutil cl Application` |
| Security event log | `wevtutil cl Security` |
| Setup event log | `wevtutil cl Setup` |
| ShimCache (AppCompatCache) | Registry delete + reboot |
| Amcache.hve | Registry delete + file rotation |
| BAM/DAM entries | Registry scrub per-user |
| MUICache | Registry delete |
| Prefetch files | Delete `.pf` files for tool + driver |
| ETW sessions | Flush all active trace sessions |
| DNS cache | `ipconfig /flushdns` |
| ARP cache | `netsh interface ip delete arpcache` |
| Recent files | Delete from `Recent` folder |

### 6.3 Game-Specific Cleanup

| Game/AC | Artifacts |
|---------|-----------|
| EAC | `%AppData%\EasyAntiCheat\sentry_installation_id` |
| EOS | EOS SDK local config files |
| ROB RUN | `%LocalAppData%\robrunport\`, Unity Player prefs |
| Fortnite | `%LocalAppData%\FortniteGame\` cache |
| Steam | `loginusers.vdf`, SSFN files, logs |

---

## 7. Auth & Security Architecture

### 7.1 Hardware-Bound Device ID

**Don't use:**
- MAC address (spoofable)
- Disk serial (spoofable)
- Hostname (trivial to change)
- File-based device.dat (copyable)

**Use (combined hash):**
```cpp
std::string ComputeHWID() {
    std::string raw;
    
    // 1. CPUID (unique per physical CPU)
    int cpu[4];
    __cpuid(cpu, 1);
    raw += format("%08X%08X%08X%08X", cpu[0], cpu[1], cpu[2], cpu[3]);
    
    // 2. CPU brand string (additional entropy)
    for (int leaf = 0x80000002; leaf <= 0x80000004; leaf++) {
        __cpuid(cpu, leaf);
        raw.append((char*)cpu, 16);
    }
    
    // 3. Volume partition GUID (tied to Windows install)
    wchar_t vol[64];
    GetVolumeNameForVolumeMountPointW(L"C:\\", vol, 64);
    raw += narrow(vol);
    
    // 4. DigitalProductId (unique per license)
    raw += ReadRegistry("SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "DigitalProductId");
    
    return "NXS-K" + SHA256(raw).substr(0, 32);
}
```

### 7.2 DPAPI Key Storage

```cpp
// Encrypt with Windows DPAPI (per-user, per-machine)
DATA_BLOB in = { size, data };
DATA_BLOB entropy = { sizeof(kEntropy), kEntropy };
DATA_BLOB out;
CryptProtectData(&in, nullptr, &entropy, nullptr, nullptr,
    CRYPTPROTECT_UI_FORBIDDEN, &out);
// Save out.pbData to file
```

**Properties:**
- Cannot be decrypted on different user/machine
- Cannot be decrypted without login
- Survives reboots

### 7.3 Response Signing (Anti-MITM)

**Server (Cloudflare Worker):**
```javascript
const signature = await hmacSign(JSON.stringify(response), env.SECRET_KEY);
response.sig = signature;
```

**Client:**
```cpp
// 1. Extract signature from response
// 2. Verify HMAC-SHA256(response_body, embedded_key)
// 3. Reject if mismatch
```

### 7.4 Nonce Replay Protection

```
Client → Server: { "key": "XXX", "hwid": "YYY", "nonce": "random32chars" }
Server: Check nonce not seen in last 5 minutes
Server: Store nonce with 5-min TTL
Server → Client: { "success": true, "nonce": "random32chars", "sig": "..." }
Client: Verify nonce matches what we sent
```

---

## 8. Common Mistakes That Get You Detected

### 8.1 String Literals in Binary

**Problem**: EAC scans process memory for known patterns.

**Solution**: Compile-time XOR encryption on ALL suspicious strings:
- Log messages
- Error messages
- Function names
- Path names
- Registry keys

### 8.2 Leaving Files on Disk

**Problem**: EAC scans common paths.

**Solution**: 
- In-memory only operation
- Self-delete after use
- Generic Microsoft-looking paths

### 8.3 Using Known BYOVD Drivers

**Problem**: ThrottleStop, gdrv64, etc. are on blocklists.

**Solution**: Find lesser-known signed drivers with physmem capability.

### 8.4 Mapping Full Drivers Into Kernel

**Problem**: SystemBigPoolInformation shows executable allocations.

**Solution**: Direct kernel R/W only. No mapped code.

### 8.5 Not Cleaning PiDDB/MmUnloadedDrivers

**Problem**: Driver load history persists after unload.

**Solution**: Scrub PiDDBCacheTable, CI hash buckets, MmUnloadedDrivers.

### 8.6 Cross-Reference Mismatches

**Problem**: SMBIOS says Dell, but ACPI says Micro-Star.

**Solution**: Patch ALL paths to same data, or don't patch at all.

### 8.7 Forgetting TPM

**Problem**: EAC reads TPM Endorsement Key for hardware fingerprint.

**Solution**: Disable TBS service before game launch.

---

## 9. The Spoofer Pipeline (Working Example)

```
User clicks SPOOF
  │
  ├─► Phase 1: PDB Resolution
  │     • Download ntoskrnl/ndis/classpnp PDBs
  │     • Resolve WmipSMBiosTablePhysicalAddress, PiDDBCacheTable, etc.
  │
  ├─► Phase 2: Identity Generation
  │     • Generate realistic manufacturer (Dell, Lenovo, HP)
  │     • Generate SMBIOS serials, UUID
  │     • Generate valid MAC (OUI-compliant)
  │     • Generate MachineGuid, ProductId, etc.
  │
  ├─► Pre-Kernel: Service Management
  │     • sc stop EasyAntiCheat_EOS
  │     • sc config TBS start= disabled && sc stop TBS
  │
  ├─► Phase 3: Kernel Pass (BYOVD)
  │     • Load ThrottleStop.sys (or alternative)
  │     • Patch disk cached descriptors
  │     • Rewrite SMBIOS physical table via MmMapIoSpace
  │     • Patch NDIS miniport MAC bytes
  │     • Clean PiDDB + CI + MmUnloadedDrivers
  │     • Unload driver + delete file/registry
  │
  ├─► Phase 3b: Registry/WMI Writes
  │     • BIOS registry mirrors
  │     • MachineGuid, ProductId, InstallDate
  │     • GPU VBIOS, EDID
  │     • Evict TPM EAC quote key
  │
  ├─► Phase 3c: Game Trace Cleanup
  │     • ROB RUN, EAC, Sentry, Unity, EOS
  │     • Steam auth (ssfn, loginusers)
  │
  ├─► Phase 4: Forensic Cleanup
  │     • Event logs (System, Application, Setup, Security)
  │     • ShimCache, Amcache, BAM, MUICache, Prefetch
  │     • DNS/ARP cache
  │     • Self-delete scheduled
  │
  └─► Phase 5: Verification
        • Before/after comparison
        • 6/7 or 7/7 vectors spoofed = success
```

---

## 10. Cheat Development Recommendations

### 10.1 Architecture Options

| Approach | Detection Risk | Complexity |
|----------|----------------|------------|
| External (overlay + memory read) | 🟡 Medium | Low |
| Internal (DLL injection) | 🔴 High | Medium |
| Kernel driver (direct read) | 🟡 Medium | High |
| Kernel driver (signature bypass) | 🟢 Low | Very High |
| Hypervisor-based | 🟢 Low | Extreme |

### 10.2 For EAC Games Specifically

**Recommended Approach:**
1. **External overlay** for visuals (ESP, etc.)
2. **Kernel physmem read** for game memory (no injection)
3. **No mapped driver** (direct R/W only)
4. **Self-destruct** after session
5. **Full forensic cleanup** before game launch

**Avoid:**
- DLL injection (EAC scans all modules)
- SetWindowsHookEx (monitored)
- NtWriteVirtualMemory into game (monitored)
- Persistent kernel driver (detected via SystemModuleInformation)

### 10.3 Overlay Techniques

| Method | Detection Risk |
|--------|----------------|
| DirectX overlay on game window | 🔴 High (GetWindowDC monitored) |
| Separate transparent window | 🟡 Medium |
| GDI drawing | 🟡 Medium |
| Hardware overlay (capture card) | 🟢 Very Low |

### 10.4 Memory Reading Techniques

| Method | Detection Risk |
|--------|----------------|
| ReadProcessMemory | 🔴 High (hooked by EAC) |
| NtReadVirtualMemory | 🔴 High (hooked by EAC) |
| Kernel physmem via BYOVD | 🟡 Medium (if driver hidden) |
| Kernel physmem via hypervisor | 🟢 Low |
| DMA via PCIe device | 🟢 Very Low |

### 10.5 Code Signing for Kernel

For persistent kernel drivers (not BYOVD):

| Path | Cost | Difficulty |
|------|------|------------|
| Test signing (testsigning on) | Free | ❌ EAC refuses |
| Leaked/stolen certificate | Varies | 🟡 Eventually blocklisted |
| EV certificate + attestation | ~$500/year | 🟢 Legitimate |
| Custom bootloader (DSE patch) | Free | 🔴 EAC detects |

---

## Appendix A: ThrottleStop.sys IOCTL Reference

```
| IOCTL        | Code       | Input               | Output    |
|--------------|------------|---------------------|-----------|
| I/O port R   | 0x80006430 | {u16 port, u8 w}    | data      |
| I/O port W   | 0x80006434 | {u16 port, u8 w, d} | —         |
| MSR read     | 0x80006448 | {u32 index}         | u64       |
| MSR write    | 0x8000644C | {u32 index, u64 v}  | —         |
| Map physical | 0x8000645C | {u64 addr, u32 sz}  | VA        |
| Unmap        | 0x80006460 | {u64 mapped_VA}     | —         |
| Read 1-8B    | 0x80006498 | {u64 addr}          | data      |
| Write 1-8B   | 0x8000649C | {u64 addr, data}    | —         |
| PCI cfg R    | 0x800064A0 | {u64 bdf_offset}    | data      |
| PCI cfg W    | 0x800064A4 | {u64 bdf_offset, d} | —         |
```

---

## Appendix B: Kernel Offsets (Build 26300)

| Symbol | Method | Module |
|--------|--------|--------|
| WmipSMBiosTablePhysicalAddress | PDB | ntoskrnl |
| WmipSMBiosTableLength | PDB | ntoskrnl |
| PiDDBCacheTable | Sig scan | ntoskrnl |
| PiDDBLock | Sig scan | ntoskrnl |
| MmUnloadedDrivers | PDB | ntoskrnl |
| MmLastUnloadedDriver | PDB | ntoskrnl |
| ndisGlobalMiniportList | PDB | ndis.sys |
| FDO descriptor offset | PDB | classpnp.sys |

---

## Appendix C: E-0503 SecurityViolation

This is EAC's generic "tool detected" error. NOT a HWID ban.

**Common causes:**
1. Binary strings detected in process memory
2. Known folder/file names on disk
3. Driver hash matches BYOVD blocklist
4. Residual forensic artifacts (Amcache, Prefetch)
5. Cross-reference mismatch (SMBIOS vs ACPI)

**Solution**: Re-seed identity + new account + full cleanup + different BYOVD driver.

---

*Document generated from VALEX spoofer development session, 2026-12-11*
