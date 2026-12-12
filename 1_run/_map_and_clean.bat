@echo off
cd /d "%~dp0"
echo [*] Mapping kernel driver via ThrottleStop...
nxmap.exe kernel-mode.sys
if %errorlevel% neq 0 (
    echo [-] Mapping failed with error %errorlevel%
    pause
    exit /b 1
)
echo [+] Driver mapped successfully
echo [*] Cleaning BYOVD traces...
sc stop TSSvc >nul 2>&1
sc delete TSSvc >nul 2>&1
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\TSSvc" /f >nul 2>&1
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\DellWDTSvc" /f >nul 2>&1
del /q "%~dp0ThrottleStop.sys" >nul 2>&1
echo [+] Traces cleaned
echo [*] Ready to launch game
