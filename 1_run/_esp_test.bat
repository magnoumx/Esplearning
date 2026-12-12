@echo off
cd /d "%~dp0"
echo ============================================
echo   ESP TEST - ThrottleStop + kernel driver
echo ============================================
echo.

echo [1/4] Mapping kernel driver via ThrottleStop...
nxmap.exe kernel-mode.sys
if %errorlevel% neq 0 (
    echo [FAIL] nxmap returned %errorlevel%
    echo Trying again...
    timeout /t 2 /nobreak >nul
    nxmap.exe kernel-mode.sys
    if %errorlevel% neq 0 (
        echo [FAIL] Mapping failed twice
        pause
        exit /b 1
    )
)
echo [OK] Kernel driver mapped

echo [2/4] Cleaning ThrottleStop traces...
sc stop TSSvc >nul 2>&1
sc delete TSSvc >nul 2>&1
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\TSSvc" /f >nul 2>&1
echo [OK] ThrottleStop cleaned

echo [3/4] Waiting for ROB RUN...
echo     Launch the game via Steam now!
:waitgame
tasklist /FI "IMAGENAME eq ROB RUN.exe" 2>nul | find /i "ROB RUN" >nul
if %errorlevel% neq 0 (
    timeout /t 2 /nobreak >nul
    goto waitgame
)
for /f "tokens=2" %%A in ('tasklist /FI "IMAGENAME eq ROB RUN.exe" /NH ^| find /i "ROB RUN"') do set GPID=%%A
echo [OK] Game PID: %GPID%
echo     Waiting 15s for game init...
timeout /t 15 /nobreak >nul

echo [4/4] Starting overlay...
start "" RobRunPort.exe --pid=%GPID%
echo [OK] Overlay started - press F1 for menu
echo.
echo Monitoring... (close this window to stop)
:watch
timeout /t 5 /nobreak >nul
tasklist /FI "IMAGENAME eq ROB RUN.exe" 2>nul | find /i "ROB RUN" >nul
if %errorlevel% neq 0 (
    echo Game closed. Stopping overlay...
    taskkill /F /IM RobRunPort.exe >nul 2>&1
    exit /b 0
)
goto watch
