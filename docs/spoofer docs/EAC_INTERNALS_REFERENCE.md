# EAC Internals Reference — 2026-12-11

Measured observations from live testing on Build 26300 + public RE sources.
Every claim marked `[M]` is measured; `[I]` is inference; `[P]` is public knowledge.

---

## 1. EAC Architecture

```
                   ┌─────────────────────┐
                   │   EAC Backend       │  Cloud (EAC servers)
                   │   HWID database     │
                   │   Ban lists          │
                   └─────────┬───────────┘
                             │ HTTPS
         ┌───────────────────┴────────────────────┐
         │          EAC Usermode Module            │  Loaded into game process
         │  - HWID collection (TPM, SMBIOS, disk) │
         │  - Process scanning                     │
         │  - Module integrity                     │
         │  - String pattern matching              │
         └───────────────────┬────────────────────┘
                             │ DeviceIoControl
         ┌───────────────────┴────────────────────┐
         │       EasyAntiCheat.sys (kernel)        │  Kernel driver
         │  - SystemModuleInformation scan         │
         │  - PiDDBCacheTable read                 │
         │  - SystemBigPoolInformation scan        │
         │  - NtLoadDriver monitoring              │
         │  - Physical memory integrity            │
         │  - Dispatch table integrity             │
         └────────────────────────────────────────┘
```

### 1.1 Service Lifecycle [M]

| Service | Start Type | When |
|---|---|---|
| `EasyAntiCheat_EOS` | DEMAND_START | Game launcher starts it |
| `EasyAntiCheat` (legacy) | DEMAND_START | Older games |
| `EasyAntiCheat.sys` | Loaded by the service | Kernel driver, NOT boot-start |

**Key finding [M]**: EAC services are DEMAND_START. They do NOT run at boot.
If the spoofer runs and cleans up before the game launches, EAC's kernel driver
was never loaded during the BYOVD operation.

### 1.2 EAC Usermode Imports [M]

Measured from EAC's usermode module (DLL loaded into game process):

```
TPM:
  Tbsi_Context_Create
  Tbsi_GetDeviceInfo
  Tbsip_Submit_Command        ← reads TPM EK, certificates, quotes
  NCryptOpenStorageProvider
  NCryptExportKey
  NCryptImportKey

HWID:
  GetSystemFirmwareTable       ← SMBIOS ('RSMB' provider)
  SetupDiGetDevicePropertyW    ← device tree enumeration
  GetAdaptersAddresses         ← MAC addresses
  DeviceIoControl              ← disk serials (IOCTL_STORAGE_QUERY_PROPERTY)
  GetVolumeInformationW        ← volume serials
  RegQueryValueExW             ← MachineGuid, ProductId, etc.

Process:
  NtQuerySystemInformation     ← SystemModuleInformation, SystemProcessInformation
  NtQueryVirtualMemory         ← scans for suspicious memory regions
  ReadProcessMemory            ← integrity checks on game modules
```

---

## 2. HWID Collection — Full Vector Map

### 2.1 Query Order [I]

EAC collects HWIDs roughly in this order at game start:
1. Registry identifiers (MachineGuid, ProductId, InstallDate)
2. SMBIOS firmware table (GetSystemFirmwareTable)
3. Disk serials (IOCTL path through classpnp)
4. Network MACs (GetAdaptersAddresses + possible kernel read)
5. TPM attestation (Tbsip_Submit_Command)
6. Volume serials
7. GPU identifiers (registry)

### 2.2 Server-Side Matching [I]

EAC hashes the collected identifiers and sends them to the backend.
The backend matches against ban lists. A match on ANY single identifier
can trigger a ban. The matching is not all-or-nothing — partial matches
(e.g., same TPM EK but different disk serial) may trigger a "suspicious"
flag that leads to delayed ban rather than instant kick.

### 2.3 Cross-Reference Checks [I]

EAC likely cross-references:
- SMBIOS manufacturer vs ACPI RSDP OEM ID
- Disk serial from IOCTL vs WMI Win32_DiskDrive
- MAC from GetAdaptersAddresses vs NDIS kernel read
- MachineGuid from registry vs WMI
- BIOS vendor from SMBIOS vs registry HARDWARE\DESCRIPTION

**Risk**: If any two paths disagree, it's a detection signal.

---

## 3. Kernel Driver Behavior

### 3.1 Module Enumeration [P]

EAC.sys calls `NtQuerySystemInformation(SystemModuleInformation)` to get
the loaded module list. It compares against:
- Known vulnerable driver hashes (BYOVD blocklist)
- Known cheat driver names
- Unsigned/test-signed modules

### 3.2 PiDDB Cache Check [P]

EAC reads the PiDDBCacheTable (undocumented ntoskrnl global) to detect
drivers that were loaded and then cleaned from the module list. Even if
a driver is unloaded and removed from SystemModuleInformation, PiDDB
retains the entry with the driver name and timestamp.

**Our mitigation**: PiDDB cleanup via `RtlDeleteElementGenericTableAvl`
after unlinking from the list. Also CI hash bucket cleanup.

### 3.3 Pool Scanning [P]

EAC scans `SystemBigPoolInformation` for:
- Allocations with executable pages (potential mapped drivers)
- Known pool tags
- Suspicious allocation sizes matching known cheat drivers

**Our mitigation**: No mapped driver in pool. Direct kernel R/W patching
only — the mapper allocates small argument buffers, frees them, and exits.

### 3.4 Dispatch Table Integrity [P]

EAC checks driver dispatch tables (MajorFunction arrays) for hooks.
If a dispatch pointer points outside the driver's image range, it's
flagged as a hook.

**Our mitigation**: No dispatch hooks. Cached descriptor patching only.

### 3.5 Memory Integrity [I]

EAC may scan ntoskrnl.exe code sections for modifications. The syscall
hijack technique temporarily modifies a physical page of ntoskrnl
(writing `jmp` shellcode to redirect a syscall). The original bytes are
restored after each call.

**Risk**: If EAC scans during the brief window when shellcode is active
(microseconds), it could detect the modification. Race condition —
unlikely but non-zero.

---

## 4. Detection Signatures We Know About

### 4.1 String Signatures [I]

EAC scans process memory for known strings:
```
spoof, Spoof, SPOOF
BYOVD, byovd
SinMapper, sin_mapper
physmem, PhysMem
ThrottleStop, WDTKernel
kdmapper, KDMapper
dse_fix, DSE
PiDDB, piddb
MmUnloadedDrivers
```

### 4.2 Driver Hash Blocklist [P]

Known vulnerable drivers on EAC's blocklist:
- gdrv64.sys (GIGABYTE GIO)
- dbutil_2_3.sys (Dell BIOS Utility)
- ene.sys (ENE Technology)
- AsIO.sys (ASUS)
- **ThrottleStop.sys / WDTKernel.sys** — `[I]` likely on list given HVCI blocklist

### 4.3 Behavioral Signatures [I]

- Loading and immediately unloading a driver (< 5 seconds lifetime)
- PhysicalMemory section access patterns
- MmMapIoSpace calls for RAM regions (not I/O)
- Large sequential physical memory reads (page scanning pattern)

---

## 5. ROB RUN Specific Notes

ROB RUN (the game) uses EAC "Full" tier with enhanced checks:

| Feature | Present | Notes |
|---|---|---|
| Kernel driver | ✅ | EasyAntiCheat.sys loaded |
| TPM attestation | ✅ | Reads EK via TBS |
| Ring-0 scanning | ✅ | SystemModuleInformation, pool scan |
| Process scanning | ✅ | Memory pattern matching |
| Filesystem scanning | ✅ | Checks for known tool files |
| Sentry telemetry | ✅ | Installation ID tracked |
| EOS integration | ✅ | Epic Online Services identity |

### 5.1 ROB RUN Ban Vectors [M]

Measured through spoof testing — which vectors trigger bans:

| Vector | Triggers ban alone? | Evidence |
|---|---|---|
| MachineGuid | Likely yes | Registry-only spoof accepted initially |
| SMBIOS serials | Likely yes | Changed = new identity |
| Disk serial | Unclear | Drive reports 0000 natively |
| MAC address | Yes (measured) | MAC-only change avoided one kick |
| TPM EK | **Yes** [I] | Strongest hardware anchor |
| Sentry ID | Yes | Per-installation tracking |

---

## 6. E-0503 SecurityViolation Analysis

Error code from live testing:

```
E-0503
SecurityViolationError { Code = SecurityViolation, Details = }
```

This is EAC's generic "tool detected" error. NOT a HWID ban.

**Trigger**: EAC's runtime scanning detected evidence of a spoofing tool.
Possible triggers in our case (ranked by likelihood):
1. ThrottleStop.sys hash in EAC's driver blocklist
2. Residual ETW/Amcache evidence of driver load (now cleaned)
3. Binary strings in NexusLoader.exe memory (now encrypted)
4. ProgramData folder artifacts (now renamed)
5. SMBIOS cross-reference mismatch (ACPI vs physical table)

---

## 7. Useful Kernel Offsets (Build 26300)

PDB-resolved offsets used by the spoofer:

| Symbol | Offset | Module |
|---|---|---|
| `WmipSMBiosTablePhysicalAddress` | PDB-resolved | ntoskrnl |
| `WmipSMBiosTableLength` | PDB-resolved | ntoskrnl |
| `PiDDBCacheTable` | sig-scanned | ntoskrnl |
| `PiDDBLock` | sig-scanned | ntoskrnl |
| `MmUnloadedDrivers` | PDB-resolved | ntoskrnl |
| `MmLastUnloadedDriver` | PDB-resolved | ntoskrnl |
| `ndis!ndisGlobalMiniportList` | PDB-resolved | ndis.sys |
| FDO device descriptor offset | PDB-resolved | classpnp.sys |

---

## 8. ThrottleStop.sys IOCTL Reference

Reverse-engineered from the binary (IRP_MJ_DEVICE_CONTROL handler):

| IOCTL | Code | Input | Output | Function |
|---|---|---|---|---|
| I/O port read | 0x80006430 | {u16 port, u8 width} | data | IN instruction |
| I/O port write | 0x80006434 | {u16 port, u8 width, data} | — | OUT instruction |
| MSR read | 0x80006448 | {u32 msr_index} | u64 | RDMSR |
| MSR write | 0x8000644C | {u32 msr_index, u64 value} | — | WRMSR |
| Map physical | 0x8000645C | {u64 addr, u32 size}(12B) | VA(8B) | MmMapIoSpace → usermode ⚠️ BSOD on RAM pages |
| Unmap | 0x80006460 | {u64 mapped_VA}(8B) | — | Unmap by usermode VA |
| Read small | 0x80006498 | {u64 addr}(8B) | data(1/2/4/8B) | MmMapIoSpace(width) → copy → unmap |
| Write small | 0x8000649C | {u64 addr, data}(9-16B) | — | MmMapIoSpace(width) → write → unmap |
| PCI config read | 0x800064A0 | {u64 bdf_offset}(8B) | data | HalGetBusDataByOffset |
| PCI config write | 0x800064A4 | {u64 bdf_offset, data} | — | HalSetBusDataByOffset |

**Critical**: Map/Unmap (0x8000645C/60) must NOT be used for RAM pages.
MmMapIoSpace on active RAM corrupts PFN refcounts → BugCheck 0x4E.
Use Read/Write small (0x80006498/9C) with 8-byte strides instead.
