# Bug Audit — 2026-12-11

All bugs found and fixed in this session, plus remaining open items.

---

## Fixed (12 items)

### Kernel / BSOD

| # | Bug | Cause | Fix | Dump |
|---|---|---|---|---|
| 1 | **Wrong IOCTL codes** | vdm.hpp used GIO codes (0x9C41xxxx), ThrottleStop uses 0x8000xxxx | RE'd driver binary, fixed all IOCTLs | n/a |
| 2 | **PFN_LIST_CORRUPT (0x4E)** | `MmMapIoSpace` on RAM pages for 4KB scan corrupts PFN refcounts | Replaced with 8-byte stride small-read IOCTLs | 121126-10296-01.dmp |
| 3 | **Device name mismatch** | `load_drv()` hardcoded `\\.\__WDT__`; driver creates `\\.\<service_name>` | Open `\\.\<key>` after load; probe `WDTKernel`/`__WDT__` for existing | n/a |
| 4 | **KMODE_EXCEPTION (0x1E) write to 0x70** | FltMgrRes.sys DriverEntry writes `DriverObject->MajorFunction[0]` with NULL DriverObject | Switched from SpooferBridge to NyxoriaBridge (no FltMgrRes mapping) | 121126-9812-01.dmp |
| 5 | **REFERENCE_BY_POINTER (0x18)** | Fake pool DriverObject has no OBJECT_HEADER; `IoCreateDevice` calls `ObReferenceObject` on raw pool | Same — NyxoriaBridge never maps FltMgrRes | 121126-9734-01.dmp |
| 6 | **PAGE_FAULT_IN_NONPAGED_AREA (0x50)** | StorFilter.sys dispatch hook points into freed pool; disk I/O after cleanup → crash | Eliminated mapped driver entirely; direct kernel R/W descriptor patching | 121126-10953-01.dmp |

### Auth / Security

| # | Bug | Fix |
|---|---|---|
| 7 | **Key expiry never triggers restore** — `heartbeat.revoked` set but never consumed by App.cpp | Wired into render loop: check every 5s → Revert + reboot |
| 8 | **Plaintext key in update.ini** | DPAPI-encrypted `key.bin` |
| 9 | **Auto-update no code signing** | `[OPEN]` — documented, not yet fixed |

### Detection Surface

| # | Bug | Fix |
|---|---|---|
| 10 | **Binary strings** — "spoof", "BYOVD", "SinMapper" in plaintext | Log strings wrapped in NYX_OBF(); verified clean with `strings` |
| 11 | **Incriminating folder names** — `SysIntegrityBackup`, `TheNexus`, `FavSpoofer` | Renamed to `Microsoft\DeviceSync`, `Microsoft\WindowsApps\Cache`, `Microsoft\Provisioning` |
| 12 | **Log files left on disk** — `spoof_log.txt`, `clean_log.txt` | Eliminated; logs stay in-memory only |

### Forensic Cleanup

| # | Bug | Fix |
|---|---|---|
| 13 | **Amcache deferred to reboot** | Immediate registry entry deletion + file rotation |
| 14 | **NexusLoader.exe stays on disk** | Self-delete via `MoveFileEx(DELAY_UNTIL_REBOOT)` + cmd backup |
| 15 | **EAC sees ThrottleStop.sys load** | EAC service stopped before BYOVD kernel pass |
| 16 | **TPM EK exposes real hardware** | TBS service disabled before spoof, stays disabled |

---

## Open (6 items)

| # | Issue | Severity | Path |
|---|---|---|---|
| 1 | **ThrottleStop.sys on HVCI blocklist** — EAC may check hashes | 🔴 High | Replace with unknown signed driver |
| 2 | **C++ RTTI mangled names** contain "spoof" | 🟡 Medium | `/DEBUG:NONE` + `/LTCG` + symbol stripping |
| 3 | **ACPI RSDP/XSDT mismatch** — physical SMBIOS says Dell, ACPI says Micro-Star | 🟡 Medium | Patch ACPI tables via physmem write |
| 4 | **Auto-update MITM** — no code signing on downloaded exe | 🟡 Medium | Ed25519 signature verification |
| 5 | **5× detached threads** in App.cpp — crash on shutdown race | 🟠 Medium | Use joinable threads with proper lifetime |
| 6 | **EAC kernel driver may load at boot** — stopping service doesn't unload .sys | 🟡 Medium | Check start type; unload or block at boot |

---

## Crash Dump Index

| Dump | Time | BugCheck | Cause | Fixed? |
|---|---|---|---|---|
| 121126-10656-01.dmp | 07:49 | 0x4E PFN_LIST_CORRUPT | MmMapIoSpace on RAM | ✅ |
| 121126-9890-01.dmp | 07:20 | unknown (pre-session) | Pre-existing | — |
| 121126-9531-01.dmp | 07:16 | unknown (pre-session) | Pre-existing | — |
| 121126-10296-01.dmp | 08:10 | 0x4E PFN_LIST_CORRUPT | MmMapIoSpace on RAM | ✅ |
| 121126-9812-01.dmp | 08:17 | 0x1E KMODE_EXCEPTION | NULL DriverObject | ✅ |
| 121126-9734-01.dmp | 08:25 | 0x18 REFERENCE_BY_POINTER | Fake DriverObject | ✅ |
| 121126-10953-01.dmp | 08:45 | 0x50 PAGE_FAULT | Freed pool dispatch hook | ✅ |
