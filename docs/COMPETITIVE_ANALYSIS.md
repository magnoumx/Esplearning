# NEXUS Spoofer -- Competitive Analysis (Dec 2026)

## Top 10 HWID Spoofers in Market

| # | Name | Price | Type | EAC | BattlEye | Vanguard | Key Features | Weakness |
|---|---|---|---|---|---|---|---|---|
| 1 | **Sync Spoofer** | $30-100 | Perm + Temp | Yes | Yes | Yes | Market leader since 2021, 99% unban rate, money-back guarantee, direct owner support, seed reset | Expensive lifetime ($100) |
| 2 | **TraceX (SlothyTech)** | Free | Temp | Yes | Yes | No | Free, open community, 17+ games, regularly updated | No Vanguard, temporary only |
| 3 | **Carbon** | $25-80 | Perm | Yes | Yes | Yes | ARP + disk ban bypass, tournaments support, lifetime option | Perm detection waves |
| 4 | **Spoofer.gg** | $20-60 | Perm | Yes | Yes | Partial | fTPM permanent spoof, FACEIT support, one-click operation, vendor-based serial assignment | Limited Vanguard |
| 5 | **VEX (SMG)** | $15-50 | Temp | Yes | Yes | Yes | GPU + disk spoof, built-in cleaner, Win10/11, multi-game | Temporary only |
| 6 | **Baunti CFF** | $20/30d | Static | Yes | Yes | No | Static mode (survives reboots), BIOS-level | No Vanguard, subscription |
| 7 | **HwidSpoofer.com** | $20-40 | Temp | Yes | Yes | Partial | Since 2017, proven track record, Win10/11, simple UI | Temporary only |
| 8 | **BDevs** | Free | Perm | No | No | Yes | Free Valorant-focused, permanent, UC community release | Only Valorant, detection risk |
| 9 | **HwidCore** | $25-50 | Temp | Yes | Yes | No | EAC/BE focus, clean UI, documentation | No Vanguard |
| 10 | **Mason Spoofer** | $30+ | Perm | Partial | Partial | No | ABI/Mason stack focus, niche | Limited game support |

## Feature Matrix -- What Competitors Spoof

| Feature | Sync | TraceX | Carbon | Spoofer.gg | VEX | **NEXUS (Target)** |
|---|---|---|---|---|---|---|
| Disk Serial (NVMe/SATA/HDD) | Yes | Yes | Yes | Yes | Yes | **Yes** |
| SMBIOS UUID | Yes | Yes | Yes | Yes | Yes | **Yes** |
| Baseboard Serial | Yes | Yes | Yes | Yes | Yes | **Yes** |
| BIOS Serial/Version | Yes | Yes | Yes | Partial | Yes | **Yes** |
| MAC Address (all NICs) | Yes | Yes | Yes | Yes | Yes | **Yes** |
| Volume Serial | Yes | Yes | Yes | Yes | Yes | **Yes** |
| GPU Description/ID | Yes | Partial | Yes | Partial | Yes | **Yes** |
| MachineGuid | Yes | Yes | Yes | Yes | Yes | **Yes** |
| ProductId | Yes | Yes | Yes | Yes | Yes | **Yes** |
| InstallDate | Yes | Yes | Yes | Yes | Yes | **Yes** |
| SusClientId | Yes | Yes | Partial | Partial | Partial | **Yes** |
| Computer Name | Yes | Yes | Yes | Yes | Yes | **Yes** |
| TPM EK Public Key | Partial | No | Yes | Yes | No | **Yes** |
| Monitor EDID | Partial | No | Partial | Partial | No | **Yes** |
| USB Descriptors | Partial | No | No | No | No | **Yes** |
| CPU Feature Hash | No | No | No | No | No | **Research** |
| Windows Activation MachineId | Partial | No | Partial | No | No | **Yes** |
| ProductKey | Partial | No | Partial | Yes | No | **Yes** |
| HwProfileGuid | Yes | Partial | Yes | Partial | Partial | **Yes** |
| TimeZone Shift | No | No | No | No | No | **Yes** |
| Edition Consistency | No | No | No | No | No | **Yes** |
| **Trace Cleaning** | | | | | | |
| EAC Cache/State | Yes | Yes | Yes | Yes | Yes | **Yes** |
| Vanguard Traces | Partial | No | Yes | Partial | Partial | **Yes** |
| Prefetch History | Partial | Yes | Partial | Partial | Partial | **Yes** |
| USN Journal | No | No | Partial | Yes | No | **Target** |
| Event Logs | Partial | Partial | Partial | Partial | Partial | **Target** |
| **UX Features** | | | | | | |
| One-Click Spoof | Yes | No | Yes | Yes | Partial | **Yes** |
| Auto Seed | Yes | No | Partial | Yes | Yes | **Yes** |
| Seed Persistence | Yes | No | Yes | Yes | Partial | **Yes** |
| HWID Viewer/Checker | Yes | Partial | Partial | Yes | Yes | **Yes** |
| Restore Original HWID | Partial | No | Partial | No | No | **Yes** |
| Multi-Game Selector | Yes | No | Partial | Partial | Yes | **Yes** |
| License/Key System | Yes | Free | Yes | Yes | Yes | **Yes** |
| Auto Update | Yes | No | Yes | Yes | Yes | **Target** |
| **Anti-Cheat Coverage** | | | | | | |
| EAC (Fortnite, Rust, Apex) | Yes | Yes | Yes | Yes | Yes | **Yes** |
| BattlEye (PUBG, R6, DayZ) | Yes | Yes | Yes | Yes | Yes | **Future** |
| Vanguard (Valorant, LoL) | Yes | No | Yes | Partial | Yes | **Phase 2** |
| RICOCHET (CoD) | Yes | Partial | Yes | Partial | Partial | **Future** |

## EAC Fingerprint Vectors (from EACReversing project)

Based on `danielkrupinski/EACReversing` (verified Oct 2026):

### 1. Registry Paths EAC Reads
| Registry Path | Value | Purpose |
|---|---|---|
| `SystemInformation` | `ComputerHardwareId` | Hardware composite ID |
| `System\BIOS` | `BIOSVendor`, `BIOSReleaseDate` | BIOS fingerprint |
| `System\BIOS` | `SystemManufacturer`, `SystemProductName` | Board identity |
| `SCSI\Scsi Port 0\...\Logical Unit Id 0` | `Identifier`, `SerialNumber` | Disk via registry |
| `CentralProcessor\0` | `ProcessorNameString` | CPU string |
| `Class\{4d36e968-...}\0000` | `DriverDesc` | GPU description |
| `Windows NT\CurrentVersion` | `InstallDate`, `ProductId` | OS identity |
| `WindowsUpdate` | `SusClientId` | WU client ID |
| `Class\{4d36e972-...}\0001` | NIC class | Network adapter |
| Activation Technologies\Store | `MachineId` | Activation ID |

### 2. Disk Collection
- Walks `\Driver\disk` device object stack
- Issues SMART ATA IDENTIFY commands (`SENDCMDINPARAMS`)
- Issues `IOCTL_STORAGE_QUERY_PROPERTY` for `STORAGE_DEVICE_DESCRIPTOR`
- Extracts serial, model, firmware revision
- CRC32 hashed into telemetry packets 315/316

### 3. MAC Collection
- Enumerates via `GUID_DEVINTERFACE_NET`
- PCI and USB bus passes
- Queries `OID_802_3_PERMANENT_ADDRESS` (permanent MAC, not current)
- Self-integrity validation
- Telemetry packets 352-355

### 4. CPU Features
- Reads processor feature bits from `SharedUserData` (0xFFFFF78000000274)
- SHA hash of feature block
- Cannot be spoofed without hypervisor-level interception

### 5. WMI
- Dynamic resolution of `IoWMIOpenBlock` / `IoWMIQueryAllData`
- Queries SMBIOS data blocks
- Cross-validates with registry reads

## Vanguard Additional Vectors

| Vector | Method | Spoof Difficulty |
|---|---|---|
| Secure Boot | Required ON, checks PCR | Cannot disable |
| TPM 2.0 | Reads EK public key, certificate | Need fTPM filter |
| Boot Driver | vgk.sys at BOOT_START | Must load before it |
| Hypervisor | Detects VMs, VAN 9001/9002 | HVCI must be off |
| Motherboard Firmware | Pre-boot gap, BIOS checks | Need BIOS flash |
| Driver Blocklist | Blocks known BYOVD drivers | Need unknown vuln driver |
| Kernel Integrity | Checks dispatch tables, SSDT, stack walking | Registry-only safer |

## Our Competitive Advantages

1. **BYOVD mapping** -- no driver signing needed for EAC games (saves $250+)
2. **SHA256 deterministic seed** -- consistent cross-query values (many spoofers fail this)
3. **Registry-only mode** -- disk filter disabled by default (zero BSOD risk from storage hooks)
4. **TPM EK spoofing** -- rare feature, needed for Vanguard
5. **EDID/USB/Monitor** -- coverage most competitors lack
6. **TimeZone + Edition consistency** -- anti-correlation features nobody else does
7. **Cloudflare-backed key system** -- infrastructure-grade auth at thenexus.cc
8. **Integrated trace cleaner** -- EAC + Vanguard + game-specific in one pass
9. **Auto-seed with persistence** -- new identity each load, consistent within session
10. **Open HWID checker** -- show before/after values for user confidence
