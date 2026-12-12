@echo off
cd /d C:\podkladka\podkladka\1_run

echo ============================================
echo   NEXUS - Full Driver Load Flow
echo ============================================
echo.

echo [1] Enabling test signing...
bcdedit /set testsigning on
if %errorlevel% neq 0 (
    echo FAILED - need admin!
    pause
    exit /b 1
)

echo [2] The system MUST reboot for test signing to take effect.
echo     After reboot, run _after_reboot.bat as admin.
echo.
echo Rebooting in 5 seconds...
copy /Y NexusTest.cer "%SystemRoot%\NexusTest.cer" >nul 2>&1
shutdown /r /t 5 /f
