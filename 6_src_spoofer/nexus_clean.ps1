# nexus_clean.ps1 — Pre-game EAC/Vanguard trace cleaner
#
# Run ELEVATED before the spoofer driver loads.
# Cleans: EAC ban cache, Vanguard traces, registry identifiers, MAC addresses,
#         prefetch, USN journal entries, volume serial.
#
# SAFETY: NEVER touches Windows SID, SAM hive, or SECURITY hive.
#         NEVER deletes game installations or anti-cheat installers.
#         Only removes STATE, never TOOLING.
#
# Usage: powershell -ExecutionPolicy Bypass -File nexus_clean.ps1 [-Seed 12345] [-DryRun]

param(
    [uint32]$Seed = 0,
    [switch]$DryRun,
    [switch]$SkipMAC,
    [switch]$SkipRegistry,
    [switch]$Verbose
)

$ErrorActionPreference = 'SilentlyContinue'

# ---- Seed generation ----
if ($Seed -eq 0) {
    $Seed = [uint32]([System.DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() -band 0xFFFFFFFF)
    $Seed = $Seed -bxor 0xDEAD1337
    if ($Seed -eq 0) { $Seed = 0x12345678 }
}
Write-Host "[NEXUS] Seed: $Seed" -ForegroundColor Green

function HashBytes($seed, $tag) {
    # Deterministic bytes from seed+tag via SHA256
    $data = [System.Text.Encoding]::UTF8.GetBytes("NEXUS:${seed}:${tag}")
    $sha = [System.Security.Cryptography.SHA256]::Create()
    return $sha.ComputeHash($data)  # 32 bytes
}

function GenGuid($seed, $tag) {
    $raw = HashBytes $seed $tag
    [byte[]]$b = $raw[0..15]
    $b[6] = ($b[6] -band 0x0F) -bor 0x40  # version 4
    $b[8] = ($b[8] -band 0x3F) -bor 0x80  # variant 1
    return [guid]::new($b)
}

function GenMAC($seed, $tag) {
    $b = HashBytes $seed $tag
    $b[0] = ($b[0] -band 0xFE) -bor 0x02  # locally administered, unicast
    return ($b[0..5] | ForEach-Object { $_.ToString('X2') }) -join '-'
}

function GenProductId($seed) {
    $b = HashBytes $seed "productid"
    $parts = @()
    $groups = @(5, 3, 7, 5)
    $bi = 0
    foreach ($g in $groups) {
        $s = ""
        for ($i = 0; $i -lt $g; $i++) {
            $s += [string]($b[$bi % 32] % 10)
            $bi++
        }
        $parts += $s
    }
    return $parts -join '-'
}

# ============================================================
# 1. CLEAN EAC TRACES
# ============================================================
Write-Host "`n[1/7] Cleaning EAC traces..." -ForegroundColor Cyan

$eacPaths = @(
    "$env:ProgramData\EasyAntiCheat",
    "$env:LOCALAPPDATA\EasyAntiCheat",
    "$env:APPDATA\EasyAntiCheat",
    # EAC per-game cache
    "$env:LOCALAPPDATA\EasyAntiCheat\GameLauncher"
)

foreach ($p in $eacPaths) {
    if (Test-Path $p) {
        Write-Host "  Cleaning: $p"
        if (-not $DryRun) {
            # Only remove cache/state files, NOT the installer
            Get-ChildItem $p -Recurse -File | Where-Object {
                $_.Name -notmatch 'Setup\.exe$|Certificates|Licenses|Localization'
            } | ForEach-Object {
                try { Remove-Item $_.FullName -Force } catch {}
            }
        }
    }
}

# EAC registry (ban state)
$eacRegPaths = @(
    'HKLM:\SOFTWARE\EasyAntiCheat',
    'HKLM:\SOFTWARE\WOW6432Node\EasyAntiCheat',
    'HKLM:\SOFTWARE\EasyAntiCheat_EOS',
    'HKLM:\SOFTWARE\WOW6432Node\EasyAntiCheat_EOS'
)
foreach ($rp in $eacRegPaths) {
    if (Test-Path $rp) {
        Write-Host "  Cleaning registry: $rp"
        if (-not $DryRun) {
            # Remove values but keep the key (EAC recreates values on launch)
            Get-ItemProperty $rp | Get-Member -MemberType NoteProperty |
                Where-Object { $_.Name -notin @('PSPath','PSParentPath','PSChildName','PSDrive','PSProvider') } |
                ForEach-Object {
                    try { Remove-ItemProperty -Path $rp -Name $_.Name -Force } catch {}
                }
        }
    }
}

Write-Host "  Done." -ForegroundColor Green

# ============================================================
# 2. CLEAN VANGUARD TRACES
# ============================================================
Write-Host "`n[2/7] Cleaning Vanguard traces..." -ForegroundColor Cyan

$vgPaths = @(
    "$env:ProgramData\Riot Games",
    "$env:LOCALAPPDATA\Riot Games",
    "$env:APPDATA\Riot Games\Riot Client"
)

foreach ($p in $vgPaths) {
    if (Test-Path $p) {
        Write-Host "  Cleaning: $p"
        if (-not $DryRun) {
            # Remove logs and cache, keep the installer
            Get-ChildItem $p -Recurse -File | Where-Object {
                $_.Extension -in @('.log','.tmp','.dat','.json') -and
                $_.Name -notmatch 'RiotClientInstalls|install'
            } | ForEach-Object {
                try { Remove-Item $_.FullName -Force } catch {}
            }
        }
    }
}

# Vanguard registry
@('HKLM:\SOFTWARE\Riot Games', 'HKLM:\SOFTWARE\WOW6432Node\Riot Games',
  'HKCU:\SOFTWARE\Riot Games') | ForEach-Object {
    if (Test-Path $_) {
        Write-Host "  Cleaning registry: $_"
        if (-not $DryRun) {
            try { Remove-Item $_ -Recurse -Force } catch {}
        }
    }
}

Write-Host "  Done." -ForegroundColor Green

# ============================================================
# 3. CLEAN GAME-SPECIFIC TRACES
# ============================================================
Write-Host "`n[3/7] Cleaning game traces..." -ForegroundColor Cyan

# Rob Run specific
$robRunPaths = @(
    "$env:LOCALAPPDATA\Rob Run",
    "$env:APPDATA\Rob Run",
    "$env:LOCALAPPDATA\CrashDumps"
)
foreach ($p in $robRunPaths) {
    if (Test-Path $p) {
        Write-Host "  Cleaning: $p"
        if (-not $DryRun) {
            try { Remove-Item $p -Recurse -Force } catch {}
        }
    }
}

# DevToDev / Sentry / Unity analytics
@("$env:LOCALAPPDATA\devtodev", "$env:APPDATA\Sentry",
  "$env:LOCALAPPDATA\Unity") | ForEach-Object {
    if (Test-Path $_) {
        Write-Host "  Cleaning analytics: $_"
        if (-not $DryRun) { try { Remove-Item $_ -Recurse -Force } catch {} }
    }
}

# Prefetch (contains exe launch history)
$prefetch = "$env:SystemRoot\Prefetch"
if (Test-Path $prefetch) {
    $cheatPrefetch = Get-ChildItem $prefetch -Filter "*.pf" | Where-Object {
        $_.Name -match 'NEXUS|ROBRUN|SPOOF|VALEX|INJECT|MAPPER|KD2|NXMAP'
    }
    if ($cheatPrefetch) {
        Write-Host "  Removing $($cheatPrefetch.Count) prefetch entries"
        if (-not $DryRun) {
            $cheatPrefetch | ForEach-Object { try { Remove-Item $_.FullName -Force } catch {} }
        }
    }
}

Write-Host "  Done." -ForegroundColor Green

# ============================================================
# 4. SPOOF REGISTRY IDENTIFIERS
# ============================================================
if (-not $SkipRegistry) {
    Write-Host "`n[4/7] Spoofing registry identifiers..." -ForegroundColor Cyan

    $newGuid = (GenGuid $Seed "machineguid").ToString()
    $newProdId = GenProductId $Seed
    $newHwGuid = "{$(GenGuid $Seed 'hwprofile')}"
    $newSqmId = "{$(GenGuid $Seed 'sqmclient')}"
    $instBytes = HashBytes $Seed "installdate"
    $newInstallDate = [uint32](1700000000 + ([BitConverter]::ToUInt32($instBytes, 0) % 30000000))

    $regWrites = @(
        @{ Path='HKLM:\SOFTWARE\Microsoft\Cryptography'; Name='MachineGuid'; Value=$newGuid },
        @{ Path='HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'; Name='ProductId'; Value=$newProdId },
        @{ Path='HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'; Name='InstallDate'; Value=$newInstallDate; Type='DWord' },
        @{ Path='HKLM:\SOFTWARE\Microsoft\SQMClient'; Name='MachineId'; Value=$newSqmId },
        @{ Path='HKLM:\SYSTEM\CurrentControlSet\Control\IDConfigDB\Hardware Profiles\0001'; Name='HwProfileGuid'; Value=$newHwGuid }
    )

    foreach ($rw in $regWrites) {
        $display = "$($rw.Path)\$($rw.Name) = $($rw.Value)"
        Write-Host "  $display"
        if (-not $DryRun) {
            try {
                if ($rw.Type -eq 'DWord') {
                    Set-ItemProperty -Path $rw.Path -Name $rw.Name -Value $rw.Value -Type DWord -Force
                } else {
                    Set-ItemProperty -Path $rw.Path -Name $rw.Name -Value $rw.Value -Force
                }
            } catch {
                Write-Host "  FAILED: $_" -ForegroundColor Red
            }
        }
    }

    Write-Host "  Done." -ForegroundColor Green
} else {
    Write-Host "`n[4/7] Registry spoofing skipped." -ForegroundColor Yellow
}

# ============================================================
# 5. SPOOF MAC ADDRESSES
# ============================================================
if (-not $SkipMAC) {
    Write-Host "`n[5/7] Spoofing MAC addresses..." -ForegroundColor Cyan

    $adapters = Get-NetAdapter | Where-Object { $_.Status -in @('Up','Disconnected') }
    $nicIdx = 0
    foreach ($adapter in $adapters) {
        $newMAC = GenMAC $Seed "nic$nicIdx"
        $newMACNoSep = $newMAC -replace '-', ''
        Write-Host "  $($adapter.Name): $($adapter.MacAddress) -> $newMAC"

        if (-not $DryRun) {
            try {
                # Set via registry (safe, no SID changes)
                $regPath = "HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4D36E972-E325-11CE-BFC1-08002BE10318}"
                $subkeys = Get-ChildItem $regPath -ErrorAction Stop
                foreach ($sk in $subkeys) {
                    $props = Get-ItemProperty $sk.PSPath -ErrorAction SilentlyContinue
                    if ($props.DriverDesc -eq $adapter.InterfaceDescription -or
                        $props.NetCfgInstanceId -eq $adapter.InterfaceGuid) {
                        Set-ItemProperty -Path $sk.PSPath -Name 'NetworkAddress' -Value $newMACNoSep -Force
                        Write-Host "    Registry updated for $($adapter.InterfaceDescription)"
                        break
                    }
                }
                # Restart adapter to apply
                Disable-NetAdapter -Name $adapter.Name -Confirm:$false
                Start-Sleep -Seconds 2
                Enable-NetAdapter -Name $adapter.Name -Confirm:$false
                Write-Host "    Adapter restarted."
            } catch {
                Write-Host "    FAILED: $_" -ForegroundColor Red
            }
        }
        $nicIdx++
    }

    Write-Host "  Done." -ForegroundColor Green
} else {
    Write-Host "`n[5/7] MAC spoofing skipped." -ForegroundColor Yellow
}

# ============================================================
# 6. CHANGE COMPUTER NAME
# ============================================================
Write-Host "`n[6/7] Changing computer name..." -ForegroundColor Cyan

$hb = HashBytes $Seed "hostname"
$names = @("DESKTOP","LAPTOP","PC","WORKSTATION")
$prefix = $names[$hb[0] % $names.Count]
$suffix = [BitConverter]::ToString($hb[1..4]) -replace '-',''
$newName = "$prefix-$suffix"
Write-Host "  Current: $env:COMPUTERNAME -> New: $newName"

if (-not $DryRun) {
    try {
        Rename-Computer -NewName $newName -Force -ErrorAction Stop
        Write-Host "  Computer name will change on next reboot." -ForegroundColor Yellow
    } catch {
        Write-Host "  FAILED: $_" -ForegroundColor Red
    }
}

Write-Host "  Done." -ForegroundColor Green

# ============================================================
# 7. SUMMARY
# ============================================================
Write-Host "`n[7/7] Summary" -ForegroundColor Cyan
Write-Host "  Seed:         $Seed"
Write-Host "  MachineGuid:  $newGuid"
Write-Host "  ProductId:    $newProdId"
Write-Host "  Computer:     $newName"
if (-not $SkipMAC -and $adapters) {
    Write-Host "  MACs spoofed: $($adapters.Count)"
}
Write-Host ""
if ($DryRun) {
    Write-Host "  [DRY RUN] No changes made. Remove -DryRun to apply." -ForegroundColor Yellow
} else {
    Write-Host "  [DONE] Traces cleaned, identifiers spoofed." -ForegroundColor Green
    Write-Host "  Save this seed for consistency: $Seed" -ForegroundColor Green
    Write-Host ""
    Write-Host "  Next: load the spoofer driver (FltMgrRes.sys) to spoof hardware IDs," -ForegroundColor White
    Write-Host "  then launch the game." -ForegroundColor White
}
