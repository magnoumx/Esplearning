@echo off
echo ============================================
echo   FIXING BSOD - Disabling crash sources
echo ============================================
echo.

rem Disable Vanguard auto-start (SYSTEM_START -> DEMAND_START)
echo [1] Disabling Riot Vanguard auto-start...
sc config vgk start= demand
if %errorlevel% equ 0 (
    echo [+] Vanguard set to demand-start (won't load on boot)
) else (
    echo [!] Failed to change Vanguard - trying registry...
    reg add "HKLM\SYSTEM\CurrentControlSet\Services\vgk" /v Start /t REG_DWORD /d 3 /f
)

rem Stop Vanguard service if running
sc stop vgk >nul 2>&1
sc stop vgc >nul 2>&1

rem Clean ThrottleStop leftover
echo [2] Cleaning ThrottleStop service...
sc stop TSSvc >nul 2>&1
sc delete TSSvc >nul 2>&1

rem Clean any other test services
echo [3] Cleaning test services...
sc stop KslDTest >nul 2>&1
sc delete KslDTest >nul 2>&1
sc stop KslDTest2 >nul 2>&1
sc delete KslDTest2 >nul 2>&1
sc stop DellWDTSvc >nul 2>&1
sc delete DellWDTSvc >nul 2>&1

echo.
echo [+] Done. Your PC should not BSOD on next reboot.
echo     Vanguard is disabled (you can re-enable it later for Valorant).
echo.
pause
