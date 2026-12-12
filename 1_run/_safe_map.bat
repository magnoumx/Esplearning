@echo off
cd /d "C:\podkladka\podkladka\1_run"

echo [1] Mapping kernel driver via nxmap + ThrottleStop...
echo     (ThrottleStop has worked on this PC before - no BSOD risk)
nxmap.exe kernel-mode.sys
set MAP_ERR=%errorlevel%
echo     Exit code: %MAP_ERR%

if %MAP_ERR% neq 0 (
    echo [-] Mapping FAILED. Cleaning up...
    sc stop TSSvc >nul 2>&1
    sc delete TSSvc >nul 2>&1
    echo     Error %MAP_ERR%
    exit /b %MAP_ERR%
)

echo [+] Kernel driver mapped successfully!

echo [2] Cleaning BYOVD traces...
sc stop TSSvc >nul 2>&1
sc delete TSSvc >nul 2>&1
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\TSSvc" /f >nul 2>&1
echo [+] ThrottleStop service cleaned

echo [3] Done - kernel driver is active in memory
echo     You can now start ROB RUN via Steam
