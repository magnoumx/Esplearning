@echo off
cd /d C:\podkladka\podkladka

rem Try to identify crashing module by checking loaded drivers at crash time
rem The crash is always at offset 0x222e within some module

rem Get the latest minidump info via PowerShell
powershell -Command "Get-WinEvent -FilterHashtable @{LogName='System'; Id=1001} -MaxEvents 1 | Select-Object -ExpandProperty Message" > 1_run\_crash_info.txt

rem Also check: is WinDivert still running?
sc query WinDivert >> 1_run\_crash_info.txt 2>&1
sc query GoodbyeDPI >> 1_run\_crash_info.txt 2>&1

rem List ALL running kernel drivers with their image sizes
driverquery /v >> 1_run\_crash_info.txt 2>&1

rem Check if GoodbyeDPI re-enabled itself
sc qc WinDivert >> 1_run\_crash_info.txt 2>&1
sc qc GoodbyeDPI >> 1_run\_crash_info.txt 2>&1
