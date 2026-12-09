# NEXUS full ban-trace / environment clean.
# Normal Windows mode only. Keeps Steam install and game files.
$ErrorActionPreference = 'SilentlyContinue'
$report = 'C:\Users\hgjk\Downloads\podkladka\podkladka\clean_report.txt'
Start-Transcript -Path $report -Force | Out-Null

function Kill($name) { Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -eq $name } | Stop-Process -Force -ErrorAction SilentlyContinue }
foreach ($n in @('ROB RUN','start_protected_game','EasyAntiCheat_EOS','EasyAntiCheat',
                 'RobRunPort','Nexus','RobRunAIO','RR-Injector','dllhost')) {
    Kill $n
}
Start-Sleep -Seconds 2

# Nexus / driver services (only our known names).
foreach ($svc in @('NxPort','RTCore64','VendorRR','NexusDriver','RobRunDriver')) {
    & sc.exe stop $svc | Out-Null
    & sc.exe delete $svc | Out-Null
}

# Mapped driver files and staging copies.
$temp = $env:TEMP
$dirs = @(
    "$env:LOCALAPPDATA\Nexus",
    "$env:APPDATA\Nexus",
    'C:\Nexus',
    "$env:LOCALAPPDATA\Temp\Nexus",
    "$env:LOCALAPPDATA\Temp\RRToolPortWebView2_*"
)
foreach ($d in $dirs) { Remove-Item -LiteralPath $d -Recurse -Force }

# Game / analytics identity: DevToDev SQLite (current + previous device ids),
# Sentry installation id, EOS device token, Kefir PlayerPrefs.
Remove-Item -LiteralPath "$env:USERPROFILE\AppData\LocalLow\Kefir" -Recurse -Force
Remove-Item -LiteralPath "$env:USERPROFILE\AppData\LocalLow\Kefir\Rob Run" -Recurse -Force
Remove-Item -LiteralPath "$env:LOCALAPPDATA\EOS" -Recurse -Force
Remove-Item -LiteralPath "$env:APPDATA\EOS" -Recurse -Force
Remove-Item -LiteralPath 'HKCU:\Software\Kefir' -Recurse -Force
Remove-Item -LiteralPath 'HKCU:\Software\Kefir\Rob Run' -Recurse -Force

# Steam account memory (not the library).
Remove-Item -LiteralPath 'HKCU:\Software\Valve\Steam' -Recurse -Force
Remove-Item -LiteralPath "$env:APPDATA\Steam" -Recurse -Force
Remove-Item -LiteralPath "$env:LOCALAPPDATA\Steam" -Recurse -Force
foreach ($root in @('C:\Program Files (x86)\Steam','C:\Program Files\Steam','D:\Steam','E:\Steam')) {
    if (Test-Path $root) {
        Remove-Item -LiteralPath (Join-Path $root 'userdata') -Recurse -Force
        Remove-Item -LiteralPath (Join-Path $root 'config\loginusers.vdf') -Force
        Remove-Item -LiteralPath (Join-Path $root 'config\config.vdf') -Force
        Remove-Item -LiteralPath (Join-Path $root 'logs') -Recurse -Force
    }
}

# EAC caches and reports, keep the service binaries.
foreach ($p in @("$env:LOCALAPPDATA\EasyAntiCheat",
                 "$env:PROGRAMDATA\EasyAntiCheat",
                 'C:\Program Files (x86)\EasyAntiCheat\Cache',
                 'C:\Program Files (x86)\EasyAntiCheat_EOS\Cache',
                 'C:\Program Files\EasyAntiCheat\Cache')) {
    Remove-Item -LiteralPath $p -Recurse -Force
}
Remove-Item -LiteralPath 'HKCU:\Software\EasyAntiCheat' -Recurse -Force

# Nexus logs and temporary artefacts.
$patterns = @('nexus*','NxPort*','RobRun*','wv2_error.log','args.log','inject*.log',
              'discovery.log','status.log','hotkeys.log','crash.log','*.dmp')
foreach ($pat in $patterns) {
    Get-ChildItem -Path $temp -Filter $pat -File | Remove-Item -Force
}
# Only logs in 1_run; never the loader/overlay binaries.
Get-ChildItem -Path 'C:\Users\hgjk\Downloads\podkladka\podkladka\1_run' -Include '*.log','*.dmp','args.log','inject*.log' -File | Remove-Item -Force
Remove-Item -LiteralPath "$env:LOCALAPPDATA\Temp\nexus_helper*" -Force
Remove-Item -LiteralPath "$env:LOCALAPPDATA\Temp\nexus_il2cpp.txt" -Force

# Prefetch entries for the game and our own binaries.
Get-ChildItem -Path "$env:WINDIR\Prefetch" -Filter 'ROB RUN*.pf' | Remove-Item -Force
Get-ChildItem -Path "$env:WINDIR\Prefetch" -Filter 'NEXUS*.pf' | Remove-Item -Force
Get-ChildItem -Path "$env:WINDIR\Prefetch" -Filter 'ROBRUN*.pf' | Remove-Item -Force
Get-ChildItem -Path "$env:WINDIR\Prefetch" -Filter 'ROBRUNPORT*.pf' | Remove-Item -Force

# DNS / socket cache.
& ipconfig /flushdns | Out-Null
& netsh winsock reset | Out-Null
& netsh int ip reset | Out-Null

# Rebuild EAC service from the game's own setup payload.
$eacSetup = 'C:\Program Files (x86)\Steam\steamapps\common\Rob Run\EasyAntiCheat\EasyAntiCheat_EOS_Setup.exe'
if (Test-Path $eacSetup) {
    & $eacSetup install 7bac88ee604f45689f68596156b03a67 | Out-Null
}

Write-Host 'CLEAN_DONE'
Stop-Transcript | Out-Null
shutdown /r /t 10 /c "Nexus trace clean complete"
