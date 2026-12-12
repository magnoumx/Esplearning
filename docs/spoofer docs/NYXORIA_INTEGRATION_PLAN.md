# Nyxoria → VALEX Integration Plan

## Source: `C:\Users\om466\Downloads\ToDevsKeepUrHeadsDown_[unknowncheats.me]_`

## Why Our Spoof Failed (from Nyxoria's ROB RUN analysis)

1. **SMBIOS**: We only patched registry. EAC reads the **physical firmware table** via `ZwQuerySystemInformation(RSMB)`. Registry alone is invisible to it.
2. **Disk serial**: We only patched SCSI registry cache. EAC queries `IOCTL_STORAGE_QUERY_PROPERTY` from Ring 0 through **4 different paths**. Registry is a 5th path that doesn't cover the kernel IOCTL.
3. **MAC**: We only set `NetworkAddress` registry. EAC queries `OID_802_3_PERMANENT_ADDRESS` which is the hardware address stored in the NIC miniport — registry `NetworkAddress` only changes `CURRENT_ADDRESS`.
4. **No trace cleaning**: EAC checks Prefetch, AmCache, USN journal, event logs, BAM.
5. **No TPM rotation**: EAC stores an `AttestationKey` + `EacQuoteKey` that persists across spoofs.

## What Nyxoria Has That We Need

### 1. vmx86.sys Mapper (SinMapper)
- Uses **VMware's vmx86.sys** — legitimately signed, NOT on blocklist
- Provides physical memory R/W through VMware's debug interface
- Successfully maps kernel drivers on Windows 11 with VBS
- Located: `vendor/SinMapper/`

### 2. StorFilter.sys (Kernel Disk Filter)
- Intercepts ALL disk serial IOCTL paths:
  - `IOCTL_STORAGE_QUERY_PROPERTY` (StorageDeviceProperty + StorageDeviceIdProperty)
  - `IOCTL_ATA_PASS_THROUGH` + `IOCTL_ATA_PASS_THROUGH_DIRECT`
  - `IOCTL_SCSI_PASS_THROUGH` + `IOCTL_SCSI_PASS_THROUGH_DIRECT`
  - `NVME_PASS_THROUGH_SRB_IO_CODE`
  - `SMART_RCV_DRIVE_DATA`
- Replaces serial in ALL response buffers
- Uses real Windows pool tag (`'NtF0'`) to avoid pool-tag scan
- Located: `src/driver/disk_filter.c`

### 3. Comprehensive Usermode Spoofer
- `identity.cpp` — MachineGuid, ProductId, InstallDate, SusClientId, ComputerHardwareId, WAT MachineId, NVIDIA ClientUUID
- `mac.cpp` — Permanent MAC via miniport attribute patch
- `volume.cpp` — Volume serial (VBR), MountedDevices
- `wmi.cpp` — WMI cache (mssmbios restart)
- `traces.cpp` — Prefetch, AmCache, ShimCache, BAM, event logs, USN journal
- `tpm.cpp` — EAC AttestationKey + EacQuoteKey rotation via TBS
- `journal.cpp` — USN journal reset
- `sentry.cpp` — Sentry/DevToDev analytics
- `surfaces.cpp` — Monitor EDID with valid checksums
- `winid.cpp` — Windows identity coherence

### 4. Forensic Cleaner
- `forensics_clean.hpp` — Deep trace cleaning
- `cleaner_parity.hpp` — Cross-source parity verification

### 5. Identity Coherence
- `identity_coherence.hpp` — Verifies all paths agree
- `spoof_verify.hpp` — Cross-path audit
- `realistic_ids.hpp` — Vendor-shaped serials (not random noise)

### 6. ImGui UI + Profile System
- `profile_store.hpp` — Persistent encrypted identity profiles
- `backup_restore.hpp` — Save/restore original identity

## Integration Steps

### Step 1: Copy vmx86.sys Mapper
- Copy `vendor/SinMapper/` → `D:\VALEX\vendor\SinMapper\`
- Copy `vmx86.sys` → `D:\VALEX\APP\vmx86.sys`
- Copy `src/sin_mapper.cpp`, `src/sin_mapper.h` → `D:\VALEX\mapper\`
- This replaces our broken kd2/nxmap/MSRMapper attempts

### Step 2: Copy Disk Filter Driver
- Copy `src/driver/disk_filter.c` → `D:\VALEX\driver_disk\`
- Copy `vendor/fav/include/spoofer.h` → shared header
- Build as `StorFilter.sys`
- This covers the critical disk serial IOCTL gap

### Step 3: Copy Usermode Spoofer Library
- Copy `vendor/fav/usermode/*.cpp` → `D:\VALEX\usermode\`
- These replace our basic registry-only spoofer
- Key additions: permanent MAC, TPM rotation, forensic cleaning

### Step 4: Integrate into NexusLoader
- Replace our `NexusSpoofer.exe` with Nyxoria's spoof flow
- Keep our Nexus branding/UI
- Add the Cloudflare key system
- Embed vmx86.sys + StorFilter.sys as resources

### Step 5: Build & Test
- Build everything with our existing toolchain
- Test on the PC (not VM — vmx86 needs real hardware)
- Verify with `VerifyIdentity.exe`

## Files to Copy

```
FROM: C:\Users\om466\Downloads\ToDevsKeepUrHeadsDown_[unknowncheats.me]_\

TO: D:\VALEX\

vendor/SinMapper/          → vendor/SinMapper/        (vmx86 mapper)
vmx86.sys                  → APP/vmx86.sys            (signed vuln driver)
src/driver/disk_filter.c   → driver_disk/disk_filter.c
src/sin_mapper.cpp/.h      → mapper/sin_mapper.cpp/.h
src/sin_bridge.cpp/.h      → mapper/sin_bridge.cpp/.h
src/spoofer.cpp/.h         → spoofer/spoofer.cpp/.h
src/pdb_resolver.cpp/.hpp  → spoofer/pdb_resolver.cpp/.hpp
src/*.hpp                  → spoofer/ (all header-only modules)
vendor/fav/               → vendor/fav/              (usermode library)
vendor/sweeper/           → vendor/sweeper/           (registry/wmic)
resources/*.md            → docs/                     (EAC analysis)
build.bat                 → build_nyxoria.bat         (reference)
tools/                    → tools/                    (verify, bin2h)
```

## Timeline
1. Copy files (10 min)
2. Adapt build to our toolchain (30 min)
3. Build driver + mapper + spoofer (15 min)
4. Test on real PC (15 min)
5. If works: integrate into NexusLoader UI (1-2 hours)
