# EAC Fingerprint Map -- What EasyAntiCheat Reads

> Source: `danielkrupinski/EACReversing` (Oct 2026 decompilation), cross-referenced
> with hwidchange.com and tracexhwidspoofer.com public research.
> This is the authoritative list for our spoofing coverage.

## Collection Architecture

```
EasyAntiCheat.sys kernel driver
  |
  |-- hwid.c     CPU features + registry + WMI + MachineId
  |-- disk.c     Disk serial via \Driver\disk device walk
  |-- mac.c      MAC address via NDIS GUID_DEVINTERFACE_NET
  |
  v
CRC32/SHA hash per vector --> Telemetry packets to EAC server
  315/316: disk serials
  352-355: MAC addresses
  (other packet IDs for registry/WMI/CPU)
```

## Vector-by-Vector Coverage

### V1: CPU Features (hwid.c)
- **What**: Processor feature bits from `SharedUserData` (0xFFFFF78000000274)
- **How**: 64 bytes of feature flags, SHA hashed, formatted via lookup table
- **Can we spoof**: **No** -- requires hypervisor interception. CPU features are the same across all machines with the same CPU model, so this is a *grouping* identifier, not a unique one. EAC uses it to detect VMs (unusual feature sets).
- **VALEX status**: Not spoofed. Acceptable -- real hardware passes this check.
- **Risk**: Low. Same CPU model = same hash. Only flags VMs.

### V2: Registry Fingerprints (hwid.c)

| # | Registry Path | Value | VALEX Spoofs | File |
|---|---|---|---|---|
| 1 | `SystemInformation` | `ComputerHardwareId` | **NO -- ADD** | identity.cpp |
| 2 | `System\BIOS` | `BIOSVendor` | Yes (SMBIOS mirror) | smbios_mirror.cpp |
| 3 | `System\BIOS` | `BIOSReleaseDate` | Yes (SMBIOS mirror) | smbios_mirror.cpp |
| 4 | `System\BIOS` | `SystemManufacturer` | Yes (SMBIOS mirror) | smbios_mirror.cpp |
| 5 | `System\BIOS` | `SystemProductName` | Yes (SMBIOS mirror) | smbios_mirror.cpp |
| 6 | `SCSI\Port 0\Bus 0\Target 0\LUI 0` | `Identifier` | **Partial** | disk_enum_registry.cpp |
| 7 | `SCSI\Port 0\Bus 0\Target 0\LUI 0` | `SerialNumber` | **Partial** | disk_enum_registry.cpp |
| 8 | `CentralProcessor\0` | `ProcessorNameString` | No (skip) | -- |
| 9 | `{4d36e968-...}\0000` (GPU class) | `DriverDesc` | Yes | gpu.cpp |
| 10 | `Windows NT\CurrentVersion` | `InstallDate` | Yes | identity.cpp |
| 11 | `Windows NT\CurrentVersion` | `ProductId` | Yes | identity.cpp |
| 12 | `WindowsUpdate` | `SusClientId` | Yes | identity.cpp |
| 13 | `{4d36e972-...}\0001` (NIC class) | Various | Yes (MAC spoof) | mac_ndis.cpp |
| 14 | Activation Technologies\Store | `MachineId` | **NO -- ADD** | identity.cpp |

**Action items:**
- `ComputerHardwareId`: Add to identity.cpp. This is a composite GUID Windows generates from SMBIOS data. We can either rewrite it or ensure it recalculates after SMBIOS is spoofed.
- `MachineId` (Activation store): Add registry rewrite in identity.cpp.
- SCSI registry: Verify disk_enum_registry.cpp covers all ports, not just Port 0.

### V3: Disk Serial (disk.c)

**Collection method:**
1. Open `\Driver\disk` by name via `ObOpenObjectByName`
2. Enumerate device objects via `IoEnumerateDeviceObjectList`
3. Select last (lowest) device in stack
4. Get base device via `IoGetDeviceAttachmentBaseRef`
5. Try SMART ATA IDENTIFY (`SENDCMDINPARAMS`) -- gets serial, model, firmware
6. Fallback: `IOCTL_STORAGE_QUERY_PROPERTY` for `STORAGE_DEVICE_DESCRIPTOR`
7. CRC32 hash the serial string
8. Send as telemetry packet 315 (success) or 316 (failure)

**VALEX coverage:**
- `disk_filter.cpp`: Dispatch hook on disk.sys IRP_MJ_DEVICE_CONTROL -- **currently disabled** (`NEXUS_DISK_FILTER`)
- `disk_enum_registry.cpp`: Registry-only disk serial rewrite
- In registry-only mode: SCSI registry values are rewritten, but the IOCTL path returns real serials

**Gap:** When disk filter is OFF, EAC's IOCTL path gets the REAL disk serial. The registry rewrite only covers the registry-based query.

**Fix:** Enable `NEXUS_DISK_FILTER` after thorough VM testing. This is the highest-risk component (storage stack hooks can BSOD).

### V4: MAC Address (mac.c)

**Collection method:**
1. Enumerate via `GUID_DEVINTERFACE_NET`
2. PCI bus pass (enumerate PCI network devices)
3. USB bus pass (enumerate USB network devices)
4. Query `OID_802_3_PERMANENT_ADDRESS` via NDIS
5. Self-integrity check
6. Telemetry packets 352-355

**VALEX coverage:**
- `mac_ndis.cpp`: NDIS dispatch hook + registry `NetworkAddress` rewrite
- Covers both current and permanent MAC addresses

**Gap:** EAC queries the **permanent** MAC (OID_802_3_PERMANENT_ADDRESS), which bypasses the registry `NetworkAddress` override. The NDIS hook must intercept this OID specifically.

**Verify:** Test that `OID_802_3_PERMANENT_ADDRESS` returns the spoofed MAC, not the real one.

### V5: WMI Data (hwid.c)

**Collection method:**
- Dynamic `IoWMIOpenBlock` / `IoWMIQueryAllData`
- Queries SMBIOS-related WMI data blocks
- Cross-validates with direct registry reads

**VALEX coverage:**
- `smbios.cpp`: Physical SMBIOS table patching via `MmMapIoSpace`
- `smbios_mirror.cpp`: Registry SMBIOS cache rewrite (`System\BIOS\*`)
- Both paths covered: WMI reads from the same SMBIOS data the driver patches

### V6: Machine ID (hwid.c)

**What**: Windows Activation Technologies machine ID from `\Registry\Machine\Software\Microsoft\Windows NT\CurrentVersion\Windows Activation Technologies\AdminObject\Store`
**VALEX**: **Not currently spoofed.** Add to identity.cpp.

## Summary: What We Must Fix for EAC

| Priority | Gap | File to Change | Risk |
|---|---|---|---|
| **P0** | Disk IOCTL returns real serial | Enable `NEXUS_DISK_FILTER` | High (BSOD) |
| **P0** | `ComputerHardwareId` not spoofed | identity.cpp | Low |
| **P0** | Activation `MachineId` not spoofed | identity.cpp | Low |
| **P1** | NDIS permanent MAC verification | mac_ndis.cpp | Medium |
| **P1** | SCSI registry multi-port coverage | disk_enum_registry.cpp | Low |
| **P2** | WMI cross-validation timing | smbios.cpp | Low |

## What We Already Cover (Verified in VALEX)

- [x] SMBIOS UUID, baseboard serial, BIOS serial, system serial
- [x] SMBIOS registry mirror (System\BIOS\*)
- [x] MachineGuid, ProductId, InstallDate, SusClientId
- [x] MAC addresses (all NICs, registry + NDIS hook)
- [x] GPU description + MatchingDeviceId
- [x] Volume serial
- [x] Computer name
- [x] Product key
- [x] HwProfileGuid
- [x] TimeZone shift
- [x] Edition consistency
- [x] TPM EK public key (via FLT_TBS.sys)
- [x] Monitor EDID serial
- [x] USB descriptor serial
