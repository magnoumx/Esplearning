# EAC HWID Collection — Definitive RE Analysis

Source: `danielkrupinski/EACReversing` (decompiled EasyAntiCheat.sys)

## What EAC Collects and Sends to Server

EAC sends HWID data as numbered telemetry packets. Each packet contains a CRC32 hash
of the identifier value. The server compares these hashes against the banned set.

### Packet 315/316: Disk Serial
- **Method**: `SendDiskInformation` → `QueryFilesystemDeviceSerial` → `QueryDriveSmartOrStorageData`
- **Path 1**: SMART ATA IDENTIFY (`IOCTL 0x7C088`) → reads serial at offset 20 (20 bytes)
- **Path 2**: `IOCTL_STORAGE_QUERY_PROPERTY` → `STORAGE_DEVICE_DESCRIPTOR.SerialNumberOffset`
- **Target**: `\Driver\disk` → `IoGetDeviceAttachmentBaseRef` → base device
- **Hash**: CRC32 of the serial UNICODE_STRING
- **⚠️ CRITICAL: This goes through the kernel disk stack, NOT registry**
- **Our coverage**: ❌ NOT spoofed without kernel IRP hook
- **But**: EAC also reads from SCSI registry (see hwid.c entries 9-11) which we DO spoof

### Packet 352-355: MAC Address
- **Method**: `GetFirstNetworkDeviceMacAddress` → `GetAdapterMacAddress`
- **OID**: `0x01010101` = `OID_802_3_PERMANENT_ADDRESS`
- **Path**: `IoGetDeviceInterfaces(GUID_DEVINTERFACE_NET)` → PCI first, USB second, then all
- **IOCTL**: `IOCTL_NDIS_QUERY_GLOBAL_STATS` (0x170002) via `NtDeviceIoControlFile`
- **Hash**: CRC32 of 6-byte MAC, then formatted as "XX-XX-XX-XX-XX-XX"
- **⚠️ CRITICAL: Queries PERMANENT address, not current**
- **Our coverage**: ❌ Registry `NetworkAddress` only changes current, not permanent
- **But**: The NDIS query goes through the driver stack which could be hooked IF we had kernel access

### Registry Identifiers (hwid.c)
| ID | Path | Value | Our Coverage |
|---|---|---|---|
| 1 | `SystemInformation` | (key path) | ✅ |
| 2 | `SystemInformation` | `ComputerHardwareId` | ✅ Spoofed |
| 3 | `System\BIOS` | (key path) | ✅ |
| 4 | `System\BIOS` | `BIOSVendor` | ✅ Registry cache |
| 5 | `System\BIOS` | `BIOSReleaseDate` | ✅ Registry cache |
| 6 | `SystemInformation` | `SystemManufacturer` | ✅ Registry cache |
| 8 | `System\BIOS` | `SystemProductName` | ✅ Registry cache |
| 9 | `SCSI\Port 0\Bus 0\Target 0\LUI 0` | (key path) | ⚠️ Partial |
| 10 | SCSI | `Identifier` | ⚠️ Partial |
| 11 | SCSI | `SerialNumber` | ⚠️ Partial |
| 12 | `CentralProcessor\0` | (key path) | Cannot spoof |
| 13 | `CentralProcessor\0` | `ProcessorNameString` | Cannot spoof |
| 14 | GPU class `{4d36e968-...}\0000` | (key path) | ✅ |
| 15 | GPU class | `DriverDesc` | ✅ Spoofed |
| 17 | `Windows NT\CurrentVersion` | (key path) | ✅ |
| 18 | `CurrentVersion` | `InstallDate` | ✅ Spoofed |
| 18 | `CurrentVersion` | `ProductId` | ✅ Spoofed |
| 19 | `WindowsUpdate` | (key path) | ✅ |
| 20 | `WindowsUpdate` | `SusClientId` | ✅ Spoofed |
| 21 | NIC class `{4d36e972-...}\0001` | (key path) | ✅ |

### WMI Data (hwid.c:132-177)
- Uses `IoWMIOpenBlock` + `IoWMIQueryAllData` 
- Queries SMBIOS data blocks
- Cross-validates with registry reads
- **Our coverage**: ⚠️ Registry cache spoofed, physical SMBIOS not found on this system

### Machine ID (hwid.c:179-203)
- Reads: `\Registry\Machine\Software\Microsoft\Windows NT\CurrentVersion\Windows Activation Technologies\AdminObject\Store` → `MachineId`
- SHA hashed
- **Our coverage**: ❌ Not yet spoofed (but easy to add)

### CPU Features (hwid.c:1-36)
- Reads `SharedUserData` at `0xFFFFF78000000274` (64 bytes)
- SHA hashed
- **Our coverage**: Cannot spoof (same for all machines with same CPU model)
- **Risk**: Low — it's a grouping identifier, not unique per machine

## HWID Composite

EAC builds a composite fingerprint from:
1. Registry values (14 entries) → CRC32 each
2. Disk serial → CRC32 (packet 315/316)  
3. MAC address → CRC32 (packet 352-355)
4. WMI data → cross-validation
5. Machine ID → SHA hash
6. CPU features → SHA hash
7. ntoskrnl product version

The ban check compares the composite hash. If enough identifiers match the banned set,
the player is kicked.

## What We MUST Spoof for Unban

### Tier 1: Definitely checked, definitely needed
- [x] MachineGuid ✅
- [x] ProductId ✅
- [x] InstallDate ✅  
- [x] ComputerHardwareId ✅
- [x] SusClientId ✅
- [x] SMBIOS registry cache (BaseBoardSerial, SystemSerial, BIOSVendor) ✅
- [x] GPU DriverDesc ✅
- [ ] **Disk serial (IOCTL path)** ❌ NEEDS KERNEL
- [ ] **MAC permanent address (NDIS path)** ❌ NEEDS KERNEL

### Tier 2: Likely checked  
- [x] HwProfileGuid ✅
- [ ] Activation MachineId ❌ (easy to add)
- [x] SCSI registry serial ⚠️ (partial)

### Tier 3: Cross-validation
- [ ] WMI SMBIOS data ⚠️ (may still return original from cache)
- [ ] Physical SMBIOS ❌ (entry point not found in F0000-FFFFF on this system)

## Strategy

The disk serial and MAC permanent address are the TWO critical gaps.
Both require kernel-level access.

**Option A**: Use LnvMSRIO physical memory R/W to find and patch:
- The disk device extension where the serial is cached
- The NDIS miniport where the permanent MAC is stored
Both are in kernel virtual memory, accessible via physical R/W if we can translate VA→PA.

**Option B**: Accept partial coverage and test whether EAC bans on a subset.
If registry + SMBIOS cache is enough to change the composite hash below the threshold,
the spoofer works even without disk/MAC kernel spoofing.

**Recommendation**: Test Option B first (fastest), then implement Option A if needed.
