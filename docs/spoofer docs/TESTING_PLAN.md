# Testing Plan -- VM Infrastructure & Automated Verification

## VM Setup

### Option A: VMware Workstation (Recommended)
- Best GPU support for game testing
- Snapshots are fast and reliable
- TPM 2.0 and Secure Boot supported
- EAC may detect VM (mitigation: VM hardening)

### Option B: Hyper-V (Already Available)
- Built into Windows 11 Pro (HypervisorPresent = True on target machine)
- Generation 2 VMs support TPM + Secure Boot
- No GPU passthrough (games won't run well)
- Good for driver testing, bad for game testing

### Recommendation
- **VMware** for full game testing (need to install)
- **Hyper-V** for quick driver BSOD testing (already available)

## VM Configuration

### "NEXUS-TEST" VM
| Setting | Value |
|---|---|
| OS | Windows 11 Pro 24H2 |
| RAM | 8 GB |
| CPU | 4 cores |
| Disk | 100 GB thin-provisioned |
| TPM | Enabled (virtual) |
| Secure Boot | ON |
| Network | NAT (Steam needs internet) |
| GPU | VMware SVGA (or passthrough if available) |

### Snapshots
| Name | State | Purpose |
|---|---|---|
| `S0-Clean` | Fresh Windows, no software | Baseline |
| `S1-Tools` | Steam + game installed, no spoof | Pre-spoof verification |
| `S2-PreSpoof` | Spoofer files copied, not yet run | Test starting point |
| `S3-Spoofed` | Spoofer active, values changed | Post-spoof verification |
| `S4-GameTest` | Game launched with spoof active | Game compat verification |

## Install VMware (Automated)

```powershell
# Install VMware Workstation Player (free for personal use)
winget install --id VMware.WorkstationPlayer -e --accept-source-agreements --accept-package-agreements

# OR VMware Workstation Pro (if licensed)
winget install --id VMware.WorkstationPro -e --accept-source-agreements --accept-package-agreements
```

## Test Procedures

### T1: Driver Load Test (Hyper-V, 5 min)
1. Revert to S2-PreSpoof
2. Map FltMgrRes.sys via kd2.exe
3. Expected: no BSOD, device `\Device\FltMgrRes` created
4. Check: `spoof_trigger.exe` returns status
5. PASS: status shows SeedReady=1, fields generated > 0

### T2: Registry Spoof Test (Hyper-V, 5 min)
1. Before: record MachineGuid, ProductId, InstallDate, SusClientId
2. Run spoofer
3. After: re-read all values
4. PASS: every value changed, formats are valid

### T3: SMBIOS Spoof Test (Hyper-V, 5 min)
1. Before: `wmic csproduct get uuid`, `wmic baseboard get serialnumber`
2. Run spoofer
3. After: re-read via WMI
4. PASS: UUID and serials changed

### T4: MAC Spoof Test (Hyper-V, 5 min)
1. Before: `getmac /fo csv`
2. Run spoofer
3. After: `getmac /fo csv`
4. PASS: MAC addresses changed, locally-administered bit set

### T5: Disk Serial Test (VMware, 10 min)
Requires NEXUS_DISK_FILTER enabled build.
1. Before: `wmic diskdrive get serialnumber`
2. Map spoofer with disk filter
3. After: query disk serial via IOCTL
4. PASS: serial changed, no BSOD, disk I/O works normally
5. Stress: copy 1 GB file, verify no corruption

### T6: Seed Consistency Test (Hyper-V, 5 min)
1. Map spoofer
2. Read MachineGuid via registry
3. Read again via WMI
4. PASS: same value both times (seed produces consistent output)

### T7: Restore Test (Hyper-V, 5 min)
1. Record original values
2. Run spoofer
3. Run restore
4. PASS: all values match originals

### T8: Multi-Cycle Stress Test (Hyper-V, 30 min)
1. Loop 20 times: spoof, verify, restore, verify
2. PASS: no BSOD, no memory leak, no registry corruption

### T9: EAC Game Test (VMware or bare metal, 30 min)
1. Install game on test account
2. Run spoofer
3. Launch game
4. Join online match
5. Play 30 minutes
6. PASS: no kick, no "anti-cheat violation"
7. Repeat with different seed

### T10: Before/After HWID Check (Any, 5 min)
1. Run `hwid_check.exe --json > before.json`
2. Run spoofer
3. Run `hwid_check.exe --json > after.json`
4. Diff the JSON files
5. PASS: every targeted identifier changed, non-targeted unchanged

## Automated Test Script

```powershell
# test_spoof.ps1 -- Run all non-game tests automatically
param([switch]$Verbose)

$pass = 0; $fail = 0

function Test($name, $scriptBlock) {
    Write-Host "[$name] " -NoNewline
    try {
        $result = & $scriptBlock
        if ($result) {
            Write-Host "PASS" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL" -ForegroundColor Red
            $script:fail++
        }
    } catch {
        Write-Host "ERROR: $_" -ForegroundColor Red
        $script:fail++
    }
}

# T2: Registry
Test "Registry-MachineGuid" {
    $before = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Cryptography').MachineGuid
    # ... spoof ...
    $after = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Cryptography').MachineGuid
    return $before -ne $after
}

# ... more tests ...

Write-Host "`n$pass PASS / $fail FAIL"
exit ($fail -gt 0 ? 1 : 0)
```

## Anti-Cheat Detection Avoidance in VM

EAC detects VMs via:
1. CPUID hypervisor brand string
2. Registry `SystemBiosVersion` containing "VBOX", "VMWARE"
3. Known device PNP IDs
4. `IsDebuggerPresent` and `NtQueryInformationProcess`

Mitigation (VMware):
- Append to .vmx: `hypervisor.cpuid.v0 = "FALSE"`
- Append: `board-id.restrict = "TRUE"`
- Append: `ethernet0.virtualDev = "e1000e"` (not vmxnet3)
- Remove VMware Tools or use open-vm-tools
- Set SMBIOS to real hardware values in .vmx
