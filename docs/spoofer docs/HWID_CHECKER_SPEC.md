# HWID Checker -- Specification

## Purpose

A standalone tool and loader UI panel that shows all hardware identifiers
the spoofer targets. Used for:
1. Pre-spoof: see what EAC currently reads from your machine
2. Post-spoof: verify every identifier changed
3. Comparison: before/after side-by-side
4. Support: export JSON for debugging with customers

## Identifiers to Display

| Category | Identifier | Source | Method |
|---|---|---|---|
| **Disk** | NVMe/SATA Serial | IOCTL_STORAGE_QUERY_PROPERTY | DeviceIoControl on PhysicalDriveN |
| | Disk Model | Same IOCTL | |
| | SCSI Registry Serial | Registry | SCSI\Port\Bus\Target\LUI |
| **SMBIOS** | System UUID | GetSystemFirmwareTable('RSMB') | Parse Type 1 |
| | Baseboard Serial | Same | Parse Type 2 |
| | BIOS Serial | Same | Parse Type 0 |
| | Chassis Serial | Same | Parse Type 3 |
| | System Manufacturer | Same / Registry | |
| | System Product | Same / Registry | |
| **Network** | MAC Address (each NIC) | GetAdaptersAddresses | Current MAC |
| | Permanent MAC | NDIS OID query | OID_802_3_PERMANENT_ADDRESS |
| **Registry** | MachineGuid | HKLM\...\Cryptography | RegQueryValueExW |
| | ProductId | HKLM\...\CurrentVersion | RegQueryValueExW |
| | InstallDate | Same | REG_DWORD |
| | SusClientId | HKLM\...\WindowsUpdate | RegQueryValueExW |
| | ComputerHardwareId | SystemInformation | RegQueryValueExW |
| | HwProfileGuid | IDConfigDB | RegQueryValueExW |
| | ActivationMachineId | Activation Technologies | RegQueryValueExW |
| **GPU** | GPU Description | Display class registry | DriverDesc |
| | GPU MatchingDeviceId | Same | MatchingDeviceId |
| **System** | Computer Name | GetComputerNameW | API |
| | Windows Edition | CurrentVersion | EditionID |
| | Product Key (masked) | CurrentVersion | DigitalProductId |
| **TPM** | TPM Present | Tbsi_GetDeviceInfo | API |
| | EK Certificate Hash | TBS_CONTEXT | |
| **Monitor** | EDID Serial | SetupDiGetDevRegProperty | EDID block |
| | Monitor Model | Same | |

## UI Layout (Loader Integration)

```
+------------------------------------------+
|  HWID Checker                    [Export] |
+------------------------------------------+
|                                          |
|  DISK                                    |
|  ┌──────────────────────────────────┐    |
|  │ NVMe: 00A075244B218D80          │    |
|  │ Model: CT1000P3SSD8             │    |
|  │ SCSI: (same)                    │    |
|  └──────────────────────────────────┘    |
|                                          |
|  SMBIOS                                  |
|  ┌──────────────────────────────────┐    |
|  │ UUID: 4AC7D300-F934-11EF-...    │    |
|  │ Board: 74978A1030I853           │    |
|  │ Mfr: Micro-Star International   │    |
|  └──────────────────────────────────┘    |
|                                          |
|  NETWORK                                 |
|  ┌──────────────────────────────────┐    |
|  │ Wi-Fi:    3C-E9-F7-3C-0B-C2    │    |
|  │ Ethernet: 04-7C-16-32-E8-66    │    |
|  └──────────────────────────────────┘    |
|                                          |
|  REGISTRY                                |
|  ┌──────────────────────────────────┐    |
|  │ MachineGuid: 0d2d90a9-8ff4-... │    |
|  │ ProductId: 68243-428-808...     │    |
|  │ ComputerName: OMAR              │    |
|  └──────────────────────────────────┘    |
|                                          |
|  [Spoof]  [Compare Before/After]         |
+------------------------------------------+
```

## Comparison Mode

After spoofing, show side-by-side:

```
Identifier       | Before              | After               | Status
NVMe Serial      | 00A075244B218D80    | 7F3A91BC2D4E0F1A    | ✅ Changed
SMBIOS UUID      | 4AC7D300-F934-...   | A1B2C3D4-E5F6-...   | ✅ Changed
MAC (Wi-Fi)      | 3C-E9-F7-3C-0B-C2  | 0E-9A-1C-7E-DD-E2   | ✅ Changed
MachineGuid      | 0d2d90a9-8ff4-...   | f366ea03-e999-...    | ✅ Changed
ComputerName     | OMAR                | LAPTOP-5C2EB1F0      | ✅ Changed
```

## Export Format

```json
{
  "timestamp": "2026-12-10T09:45:00Z",
  "spoofed": false,
  "identifiers": {
    "disk": [
      { "name": "CT1000P3SSD8", "serial": "00A075244B218D80", "type": "NVMe" }
    ],
    "smbios": {
      "uuid": "4AC7D300-F934-11EF-93FB-1D81BAD90003",
      "baseboard_serial": "74978A1030I853",
      "bios_serial": "Default string",
      "manufacturer": "Micro-Star International Co., Ltd."
    },
    "network": [
      { "name": "Wi-Fi", "mac": "3C-E9-F7-3C-0B-C2", "status": "Up" }
    ],
    "registry": {
      "MachineGuid": "0d2d90a9-8ff4-4a88-9f44-217faa1fd34e",
      "ProductId": "68243-428-8087291-00343",
      "ComputerName": "OMAR"
    }
  }
}
```

## Implementation

Build as part of `loader_ui/` with a `--check` command-line mode for standalone use.
Embed the same logic in the loader's HWID Checker tab.
