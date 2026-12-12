# NEXUS HWID Spoofer -- Full Implementation Plan

> **Goal:** One executable. User opens it, enters a Nexus licence key, clicks Spoof.
> Everything downloads, spoofs, cleans, and launches the game automatically.
> Support: ROB RUN (EAC), Fortnite (EAC), Valorant (Vanguard Phase 2).

## Architecture

```
User clicks NexusLoader.exe
  |
  v
[Login Screen] -- Nexus green UI, licence key input, "Stay signed in"
  |
  |-- Key validation via Cloudflare Worker (tickets.thenexus.cc / api.thenexus.cc)
  |-- HWID binding (1 seat per key)
  |-- Session token + DPAPI persistence
  |
  v
[Main Dashboard]
  |
  |-- [HWID Checker] -- show current real HWIDs before spoofing
  |-- [Spoof Button] -- one click does everything:
  |     |
  |     |-- 1. Download encrypted payload (FltMgrRes.sys) from CDN
  |     |-- 2. Decrypt payload in memory (AES-256-GCM, key from auth token)
  |     |-- 3. Run trace cleaner (EAC/Vanguard/game-specific)
  |     |-- 4. Map driver via embedded BYOVD mapper
  |     |-- 5. Wait for auto-spoof (5s work item)
  |     |-- 6. Verify spoof via IOCTL
  |     |-- 7. Show spoofed HWIDs (before/after comparison)
  |     
  |-- [Restore Button] -- revert to original HWIDs
  |-- [Game Selector] -- ROB RUN / Fortnite / Valorant
  |-- [Launch Button] -- start selected game
  |-- [Settings] -- seed management, cleaner options, auto-launch
  |
  v
[Status Bar] -- spoof status, game status, connection status
```

## Phase 0: Research & Planning (THIS DOCUMENT) ✅

- [x] Competitive analysis of top 10 spoofers
- [x] EAC fingerprint reverse engineering (EACReversing project)
- [x] Vanguard requirements analysis
- [x] VALEX codebase audit
- [x] Feature gap analysis
- [x] Architecture design

## Phase 1: Core Spoofer Hardening (Week 1)

### 1.1 Fix BYOVD Mapping Flow
- [ ] Modify `DriverEntry` to handle NULL `RegistryPath` (mapped mode)
- [ ] Add fallback seed storage (file-based when no service key)
- [ ] Test driver mapping via kd2.exe on VM
- [ ] Verify device object creation works when mapped
- [ ] Verify IOCTL communication works when mapped

### 1.2 Enable Disk Filter (Safe Mode)
Currently `NEXUS_DISK_FILTER` is disabled. EAC reads disk serials via `\Driver\disk` IOCTL.

- [ ] Enable `NEXUS_DISK_FILTER` in build
- [ ] Test disk filter attach/detach in VM (snapshot before!)
- [ ] Verify no BSOD under storage stress (file copy, game install)
- [ ] Implement safe detach on driver unload
- [ ] Add watchdog: if filter hangs > 10s, auto-detach

### 1.3 Add Missing EAC Fingerprint Coverage
Based on EACReversing analysis, VALEX already covers most vectors. Gaps:

| Gap | Priority | Difficulty | Plan |
|---|---|---|---|
| `ComputerHardwareId` registry | P0 | Easy | Add to identity.cpp registry rewrite |
| SCSI registry serial/identifier | P0 | Easy | Add to disk_enum_registry.cpp |
| `WindowsUpdate\SusClientId` | P0 | Easy | Already in identity.cpp |
| Activation Technologies MachineId | P1 | Medium | Add new registry rewrite target |
| `OID_802_3_PERMANENT_ADDRESS` | P0 | Hard | Verify NDIS hook covers this |
| ProcessorNameString | P2 | Skip | Cannot safely spoof CPU string |
| CPU feature hash | P2 | Skip | Requires hypervisor |

### 1.4 HWID Checker Tool
- [ ] Create `hwid_check.exe` -- standalone utility that shows all current HWIDs
- [ ] Display: disk serial, SMBIOS UUID, baseboard serial, MAC, MachineGuid, ProductId, GPU, etc.
- [ ] Before/after comparison mode
- [ ] Export to JSON for support tickets
- [ ] Embed in loader UI as a tab/panel

### 1.5 Restore Original HWID
- [ ] Save original values to encrypted file before first spoof
- [ ] `SeedForget()` already removes the spoofed seed
- [ ] Add registry restore for identity values
- [ ] Add MAC restore (remove NetworkAddress registry key + adapter restart)
- [ ] Add computer name restore
- [ ] Expose as "Restore" button in loader UI

## Phase 2: Loader UI Overhaul (Week 2)

### 2.1 Single-Exe Architecture
- [ ] Embed encrypted FltMgrRes.sys in the .exe as a resource
- [ ] Embed kd2.exe (BYOVD mapper) as a resource
- [ ] Embed nexus_clean.ps1 logic as native C++ (no PowerShell dependency)
- [ ] At runtime: extract to temp, map, clean up after
- [ ] No files left on disk after spoofer runs

### 2.2 UI Improvement
Current UI from $$IMG2$$: green Nexus branding, licence key, "Stay signed in", Activate.

Improvements:
- [ ] Add animated logo (spinning Nexus emblem)
- [ ] Add status indicators (Real-time spoof status, game detection)
- [ ] Add HWID Checker panel (before/after)
- [ ] Add game selector dropdown (ROB RUN, Fortnite, Valorant)
- [ ] Add settings panel (seed management, cleaner options)
- [ ] Add "Restore HWID" button
- [ ] Add version display and auto-update check
- [ ] Improve error messages (specific: "Disk spoof failed", not generic)
- [ ] Dark theme with Nexus green accents (already done)
- [ ] DPI scaling (100/125/150%)

### 2.3 Payload Download & Encryption
- [ ] On successful auth, download encrypted driver from CDN
- [ ] AES-256-GCM encryption, key derived from auth token + HWID
- [ ] Decrypt in memory only, never write unencrypted to disk
- [ ] Verify payload hash before mapping
- [ ] Rotate payload on each build (per-build mutation for UD)

## Phase 3: Cloudflare Worker Integration (Week 2-3)

### 3.1 Add "HWID Spoofer" Product to Worker
The existing worker at `tickets.thenexus.cc` handles tickets. We need an auth endpoint.

- [ ] Add `/api/v1/auth/login` endpoint to Cloudflare Worker
- [ ] Input: `{ key: "NEXUS-XXXXX-XXXXX-XXXXX", hwid: "<machine_composite>" }`
- [ ] Output: `{ ok: true, session: { token, user, plan, expiresAt }, payload_url }`
- [ ] Validation: key format, key exists in KV store, not expired, HWID seat check
- [ ] HWID binding: first activation binds, subsequent must match
- [ ] Seat reset: admin API to clear HWID binding

### 3.2 Key Management
- [ ] KV store schema: `key:<KEY>` -> `{ user, plan, hwid, activatedAt, expiresAt, seats: 1 }`
- [ ] Plans: `trial` (3 days), `monthly` ($15), `lifetime` ($50)
- [ ] Key generation: admin endpoint `/api/v1/admin/keys/generate`
- [ ] Key revocation: admin endpoint `/api/v1/admin/keys/revoke`
- [ ] HWID reset: `/api/v1/admin/keys/reset-hwid`

### 3.3 Production Auth in Loader
VALEX already has `ProductionAuth.cpp` with WinHTTP. Update:
- [ ] Point endpoint to `https://api.thenexus.cc/v1/auth`
- [ ] Send HWID composite hash with login request
- [ ] Handle all error codes (expired, revoked, device limit)
- [ ] Display remaining time for trial/monthly keys
- [ ] Session token refresh on resume

## Phase 4: Game Support (Week 3-4)

### 4.1 ROB RUN (EAC) -- Priority 1
- [ ] Test spoofer with ROB RUN on VM
- [ ] Verify EAC accepts spoofed HWIDs
- [ ] Test with new Steam account
- [ ] Verify no kick after 10 min match
- [ ] Document working configuration

### 4.2 Fortnite (EAC) -- Priority 2
- [ ] Same spoofer works (EAC is EAC)
- [ ] Test with Fortnite on VM
- [ ] Verify Epic Games account compatibility
- [ ] Document any Fortnite-specific traces to clean

### 4.3 Valorant (Vanguard) -- Priority 3 (Phase 2)
Vanguard is significantly harder:
- [ ] Requires Secure Boot ON → forces DSE → no BYOVD
- [ ] Need Microsoft attestation signing ($250+ EV cert)
- [ ] OR: find a Vanguard-tolerated loading method
- [ ] TPM filter already implemented (`FLT_TBS.sys`)
- [ ] Need to test TPM spoofing with Vanguard
- [ ] **Decision point:** invest in signing or defer

## Phase 5: Testing Infrastructure (Parallel)

### 5.1 VM Setup
- [ ] Install VMware Workstation (or use Hyper-V)
- [ ] Create Windows 11 VM with:
  - EAC-compatible GPU passthrough (or virtual GPU)
  - TPM 2.0 enabled
  - Secure Boot ON
  - 8GB RAM, 4 cores
  - Steam installed, test account
- [ ] Create snapshot: "Clean Windows 11"
- [ ] Create snapshot: "Pre-spoof" (game installed, no spoof)
- [ ] Create snapshot: "Post-spoof" (spoofer active)

### 5.2 Automated Test Suite
- [ ] `hwid_check.exe --json` before/after comparison
- [ ] Verify every spoofed identifier changed
- [ ] Verify values are consistent (same seed = same values)
- [ ] Verify values look realistic (valid MAC format, UUID v4, etc.)
- [ ] Stress test: 100 cycles of spoof/restore
- [ ] Verify no BSOD on clean shutdown
- [ ] Verify no artifacts left after unload

### 5.3 Anti-Cheat Testing
- [ ] Launch game with spoofer active
- [ ] Join online match
- [ ] Play for 30+ minutes
- [ ] Verify no kick/ban
- [ ] Repeat on 3 different seeds
- [ ] Test with fresh Steam/Epic account each time

## Phase 6: Anti-Detection Hardening (Week 4+)

### 6.1 Driver Stealth
- [ ] Per-build mutation (change section names, build tag, relocations)
- [ ] PE header erasure after mapping (already in anti_dump.cpp)
- [ ] Module list unlinking (already in main.cpp)
- [ ] Randomize device name (not always `\Device\FltMgrRes`)
- [ ] Pool tag randomization
- [ ] No debug strings in release build

### 6.2 Loader Stealth
- [ ] Anti-debug checks (already in spoofer_exe/anti_debug.cpp)
- [ ] Integrity verification (expected_hashes.h)
- [ ] Encrypted strings
- [ ] No predictable file paths or names
- [ ] Clean up all temp files after operation

### 6.3 Trace Elimination
- [ ] USN journal cleanup for spoofer files
- [ ] Event log scrubbing (driver load events)
- [ ] Prefetch cleanup for all nexus-related .pf files
- [ ] Recent files / jump list cleanup
- [ ] Registry MRU cleanup

## Deliverables Summary

| Deliverable | Description | Priority |
|---|---|---|
| `NexusLoader.exe` | Single exe: auth, spoof, clean, launch | P0 |
| `FltMgrRes.sys` | Spoofer kernel driver (encrypted payload) | P0 |
| `kd2.exe` | BYOVD mapper (embedded in loader) | P0 |
| `hwid_check.exe` | Standalone HWID viewer + before/after | P1 |
| Cloudflare Worker | Auth API, key management, payload CDN | P1 |
| VM test infrastructure | Automated testing | P1 |
| Vanguard support | Signed driver, TPM filter | P2 |
| Auto-updater | Check + download new versions | P2 |
| Admin panel | Key generation, HWID reset, analytics | P3 |

## File Structure (Target)

```
D:\VALEX\
  AGENTS.md                      -- rules (existing)
  build.bat                      -- build all (existing)
  docs/
    COMPETITIVE_ANALYSIS.md      -- market research (NEW)
    IMPLEMENTATION_PLAN.md       -- this file (NEW)
    HWID_CHECKER_SPEC.md         -- checker tool spec (NEW)
    CLOUDFLARE_WORKER_SPEC.md    -- API spec (NEW)
    EAC_FINGERPRINT_MAP.md       -- what EAC checks (NEW)
    TESTING_PLAN.md              -- VM + automation (NEW)
  driver_spoofer/                -- kernel driver source (existing)
  loader_ui/                     -- ImGui loader (existing, improve)
  shared/                        -- protocol + seed (existing)
  spoofer_exe/                   -- legacy exe (existing)
  tools/                         -- test/audit tools (existing)
  APP/                           -- deployment folder (existing)
    NexusLoader.exe              -- main deliverable
    FltMgrRes.sys                -- driver (later: embedded)
    kd2.exe                      -- mapper (later: embedded)
  nexus_clean.ps1                -- trace cleaner (NEW, later: native C++)
  LAUNCH_SPOOF.ps1               -- BYOVD launcher (NEW)
```

## Timeline

| Week | Focus | Gate |
|---|---|---|
| 1 | Core hardening, disk filter, HWID checker, VM setup | Spoofer works in VM |
| 2 | Loader UI overhaul, single-exe, payload encryption | One-click spoof in VM |
| 3 | Cloudflare worker, key system, game testing | ROB RUN unban on bare metal |
| 4 | Fortnite testing, anti-detection, polish | Fortnite lobby sustained |
| 5+ | Vanguard research, signing, public release | Valorant launch |
