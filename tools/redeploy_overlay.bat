@echo off
rem Robust redeploy: kill ALL overlay instances by veiled-name pattern (the
rem veil hides ExecutablePath from WMI, so the Temp-path filter missed live
rem overlays on 2026-12-08 21:20) plus any Nexus loaders, then start ONE new
rem loader which attaches to the running game.
powershell -NoProfile -Command "Get-Process | Where-Object { $_.ProcessName -match '^[s][0-9a-f]{6,8}$' -or $_.ProcessName -eq 'Nexus' } | ForEach-Object { Write-Host killing $_.Id $_.ProcessName; Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }"
powershell -NoProfile -Command "Get-CimInstance Win32_Process | Where-Object { ($_.ExecutablePath -like '*\Temp\nx*') -or ($_.Name -eq 'Nexus.exe') } | ForEach-Object { Write-Host killing2 $_.ProcessId $_.Name; Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }"
timeout /t 3 /nobreak >nul
copy /Y "C:\Users\hgjk\Downloads\podkladka\podkladka\5_src_loader\Nexus.exe" "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\Nexus.exe" >nul
start "" /D "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run" "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\Nexus.exe"
echo REDEPLOYED
