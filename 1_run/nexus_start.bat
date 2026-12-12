@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"
title System Service Host

:: ============================================
::   NEXUS MASTER LAUNCHER
::   1. Load kernel driver (DSE bypass via CI code patch)
::   2. Clean GDrv3 traces
::   3. Wait for game
::   4. Launch overlay with random name
::   5. Clean up on exit
:: ============================================

:: Check admin
net session >nul 2>&1
if %errorlevel% neq 0 (
    powershell -Command "Start-Process '%~f0' -Verb RunAs"
    exit /b
)

echo ============================================
echo   NEXUS - Stealth Game Overlay
echo ============================================
echo.

:: ---- Step 1: Check if driver is already running ----
echo [1] Checking kernel driver...
sc query NxPort >nul 2>&1
if %errorlevel% equ 0 (
    sc query NxPort | findstr "RUNNING" >nul 2>&1
    if %errorlevel% equ 0 (
        echo [+] Driver already running
        goto :driver_ok
    )
)

:: ---- Step 2: Load driver via DSE bypass ----
echo [*] Loading driver via CI code patch...
if not exist nxmap_v2.exe (
    echo [-] nxmap_v2.exe not found!
    pause
    exit /b 1
)
if not exist kernel-mode.sys (
    echo [-] kernel-mode.sys not found!
    pause
    exit /b 1
)
if not exist GDrv3.sys (
    echo [-] GDrv3.sys not found!
    pause
    exit /b 1
)

nxmap_v2.exe kernel-mode.sys
if %errorlevel% neq 0 (
    echo [-] Driver load FAILED!
    echo     Possible causes:
    echo     - HVCI enabled (run: bcdedit /set hypervisorlaunchtype off)
    echo     - GDrv3.sys blocked
    echo     - Driver already loaded from previous session
    pause
    exit /b 1
)

:: Verify device exists
timeout /t 2 /nobreak >nul
reg query "HKLM\SYSTEM\NxPort" /v BootState >nul 2>&1
if %errorlevel% neq 0 (
    echo [-] Driver registry not found
    pause
    exit /b 1
)

:driver_ok
echo [+] NxPort driver active
echo.

:: ---- Step 3: Wait for game ----
echo [2] Waiting for ROB RUN.exe...
echo     Launch the game via Steam now.
echo.

:: Generate random process name for overlay
set "CHARS=0123456789abcdef"
set "RND="
for /L %%i in (1,1,8) do (
    set /a "idx=!random! %% 16"
    for %%j in (!idx!) do set "RND=!RND!!CHARS:~%%j,1!"
)
set /a "pick=!random! %% 6"
if !pick!==0 set "PREFIX=svchost"
if !pick!==1 set "PREFIX=RuntimeBroker"
if !pick!==2 set "PREFIX=SearchHost"
if !pick!==3 set "PREFIX=WmiPrvSE"
if !pick!==4 set "PREFIX=dllhost"
if !pick!==5 set "PREFIX=sihost"
set "EXENAME=%PREFIX%_%RND%.exe"

:: Copy overlay with random name
copy /Y RobRunPort.exe "%EXENAME%" >nul 2>&1

:waitgame
set "GPID="
for /f "tokens=2" %%A in ('tasklist /NH /FI "IMAGENAME eq ROB RUN.exe" 2^>nul ^| findstr /i "ROB"') do set GPID=%%A
if not defined GPID (
    timeout /t 2 /nobreak >nul
    goto waitgame
)
echo [+] Game found: PID %GPID%

:: Wait for game to fully load (EAC initialization)
echo [*] Waiting 15s for game/EAC init...
timeout /t 15 /nobreak >nul

:: ---- Step 4: Launch overlay ----
echo [3] Starting overlay: %EXENAME%
start "" "%~dp0%EXENAME%" --pid=%GPID%
echo [+] Overlay launched
echo.
echo ============================================
echo   NEXUS ACTIVE
echo   Driver:  NxPort (kernel)
echo   Overlay: %EXENAME%
echo   Game:    PID %GPID%
echo   Menu:    Press F1 in-game
echo ============================================
echo.
echo [*] Monitoring game... (close this window to stop)

:: ---- Step 5: Monitor and cleanup ----
:watch
timeout /t 5 /nobreak >nul
tasklist /FI "IMAGENAME eq ROB RUN.exe" /NH 2>nul | findstr /i "ROB" >nul
if %errorlevel% neq 0 (
    echo.
    echo [*] Game closed. Cleaning up...
    taskkill /F /IM "%EXENAME%" >nul 2>&1
    timeout /t 2 /nobreak >nul
    del /q "%~dp0%EXENAME%" >nul 2>&1
    echo [+] Clean exit.
    timeout /t 3
    exit /b 0
)
goto watch
