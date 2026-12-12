@echo off
setlocal
cd /d "%~dp0"
title ROB RUN Nexus Launcher

echo ============================================
echo   NEXUS - ROB RUN Overlay System
echo ============================================
echo.

:: Step 1: Check admin
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo [!] Need admin privileges. Relaunching...
    powershell -Command "Start-Process '%~f0' -Verb RunAs"
    exit /b
)

:: Step 2: Map kernel driver via nxmap + ThrottleStop (temporary until KslD adapter ready)
echo [1/5] Mapping kernel driver...
if not exist kernel-mode.sys (
    echo [-] kernel-mode.sys not found!
    pause
    exit /b 1
)
nxmap.exe kernel-mode.sys
if %errorlevel% neq 0 (
    echo [-] Driver mapping failed (%errorlevel%)
    pause
    exit /b 1
)
echo [+] Kernel driver mapped

:: Step 3: Clean BYOVD traces
echo [2/5] Cleaning BYOVD traces...
sc stop TSSvc >nul 2>&1
sc delete TSSvc >nul 2>&1
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\TSSvc" /f >nul 2>&1
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\DellWDTSvc" /f >nul 2>&1
echo [+] Traces cleaned

:: Step 4: Wait for game
echo [3/5] Waiting for ROB RUN...
:waitloop
tasklist /FI "IMAGENAME eq ROB RUN.exe" 2>nul | find /i "ROB RUN" >nul
if %errorlevel% neq 0 (
    echo     Waiting for ROB RUN.exe... (launch via Steam)
    timeout /t 3 /nobreak >nul
    goto waitloop
)
:: Get game PID
for /f "tokens=2" %%A in ('tasklist /FI "IMAGENAME eq ROB RUN.exe" /NH ^| find /i "ROB RUN"') do set GAME_PID=%%A
echo [+] Game found: PID %GAME_PID%

:: Step 5: Wait 10s for game to initialize
echo [4/5] Waiting 10s for game init...
timeout /t 10 /nobreak >nul

:: Step 6: Start overlay
echo [5/5] Starting overlay...
start "" RobRunPort.exe --pid=%GAME_PID%
echo [+] Overlay started

echo.
echo ============================================
echo   NEXUS ACTIVE - Press F1 for menu
echo   Close this window to stop
echo ============================================
echo.
echo Monitoring game process...

:watchloop2
timeout /t 5 /nobreak >nul
tasklist /FI "IMAGENAME eq ROB RUN.exe" 2>nul | find /i "ROB RUN" >nul
if %errorlevel% neq 0 (
    echo [*] Game closed. Shutting down overlay...
    taskkill /F /IM RobRunPort.exe >nul 2>&1
    echo [+] Done
    timeout /t 3
    exit /b 0
)
goto watchloop2
