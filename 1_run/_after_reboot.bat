@echo off
cd /d C:\podkladka\podkladka\1_run

echo ============================================
echo   NEXUS - Post-Reboot Driver Load
echo ============================================
echo.

echo [1] Loading kernel-mode.sys (test signing is ON)...
sc stop NxPort >nul 2>&1
sc delete NxPort >nul 2>&1
sc create NxPort type=kernel binPath="C:\podkladka\podkladka\1_run\kernel-mode.sys"
sc start NxPort
if %errorlevel% neq 0 (
    echo DRIVER LOAD FAILED: %errorlevel%
    pause
    exit /b 1
)
echo [+] Driver loaded!

echo [2] Testing NxPort device...
python -c "import ctypes; h=ctypes.windll.kernel32.CreateFileW('\\\\.\\NxPort',0xC0000000,0,None,3,0,None); print('NxPort:',h,'OK!' if h!=-1 else 'FAIL')"

echo [3] Disabling test signing (driver stays loaded)...
bcdedit /set testsigning off
echo [+] Test signing OFF. Driver still loaded.

echo [4] Now launch the game via Steam, then run nexus_launch.bat
echo     EAC will see test signing OFF = accepted.
echo.
pause
