@echo off
rem Elevated: enumerate and kill ALL overlay/loader instances (veiled names),
rem then start ONE fresh loader. The veil randomizes image names, so enumerate
rem by Temp-path executables + Nexus.exe + anything the Get-Process scan shows.
powershell -NoProfile -Command "Get-CimInstance Win32_Process | Where-Object { ($_.ExecutablePath -like '*\Temp\*') -or ($_.Name -eq 'Nexus.exe') } | Select-Object ProcessId, Name, CreationDate, ExecutablePath | Format-Table -AutoSize | Out-String -Width 220" > "%TEMP%\veil_list.txt"
type "%TEMP%\veil_list.txt"
powershell -NoProfile -Command "Get-CimInstance Win32_Process | Where-Object { ($_.ExecutablePath -like '*\Temp\*') -or ($_.Name -eq 'Nexus.exe') } | ForEach-Object { Write-Host killing $_.ProcessId $_.Name; Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }"
timeout /t 3 /nobreak >nul
copy /Y "C:\Users\hgjk\Downloads\podkladka\podkladka\5_src_loader\Nexus.exe" "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\Nexus.exe" >nul
start "" /D "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run" "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\Nexus.exe"
echo FRESH_LAUNCHED
