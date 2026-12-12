@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"
title System Service Host

:: ============================================
::   NEXUS STEALTH LAUNCHER
::   - Random process name every launch
::   - No OpenProcess on game (GDrv3 backend)
::   - Random window class (compiled in)
:: ============================================

:: Check admin
net session >nul 2>&1
if %errorlevel% neq 0 (
    powershell -Command "Start-Process '%~f0' -Verb RunAs"
    exit /b
)

:: Generate random 8-char hex string for process name
set "CHARS=0123456789abcdef"
set "RND="
for /L %%i in (1,1,8) do (
    set /a "idx=!random! %% 16"
    for %%j in (!idx!) do set "RND=!RND!!CHARS:~%%j,1!"
)

:: Pick a believable Windows process name prefix
set /a "pick=!random! %% 6"
if !pick!==0 set "PREFIX=svchost"
if !pick!==1 set "PREFIX=RuntimeBroker"
if !pick!==2 set "PREFIX=SearchHost"
if !pick!==3 set "PREFIX=WmiPrvSE"
if !pick!==4 set "PREFIX=dllhost"
if !pick!==5 set "PREFIX=sihost"

set "EXENAME=%PREFIX%_%RND%.exe"
echo [*] Session process: %EXENAME%

:: Copy overlay with random name
copy /Y RobRunPort.exe "%EXENAME%" >nul

:: Kill any old overlay instances
taskkill /F /IM "svchost_*.exe" /FI "WINDOWTITLE ne *" >nul 2>&1
taskkill /F /IM "RuntimeBroker_*.exe" >nul 2>&1
taskkill /F /IM "RobRunPort.exe" >nul 2>&1

:: Wait for game
echo [*] Waiting for ROB RUN.exe...
:waitgame
for /f "tokens=2" %%A in ('tasklist /NH /FI "IMAGENAME eq ROB RUN.exe" 2^>nul ^| findstr /i "ROB"') do set GPID=%%A
if not defined GPID (
    timeout /t 2 /nobreak >nul
    goto waitgame
)
echo [+] Game found: PID %GPID%

:: Wait for game to fully initialize (EAC loads during this time)
echo [*] Waiting 15s for game init...
timeout /t 15 /nobreak >nul

:: Start overlay with GDrv3 backend (no OpenProcess)
echo [+] Starting %EXENAME% (GDrv3 kernel backend, no OpenProcess)
start "" "%~dp0%EXENAME%" --pid=%GPID%

echo.
echo ============================================
echo   NEXUS ACTIVE
echo   Process: %EXENAME%
echo   Game PID: %GPID%
echo   Press F1 in-game for menu
echo ============================================

:: Monitor game - close overlay when game exits
:watch
timeout /t 5 /nobreak >nul
tasklist /FI "IMAGENAME eq ROB RUN.exe" /NH 2>nul | findstr /i "ROB" >nul
if %errorlevel% neq 0 (
    echo [*] Game closed. Cleaning up...
    taskkill /F /IM "%EXENAME%" >nul 2>&1
    del /q "%~dp0%EXENAME%" >nul 2>&1
    
    :: Clean GDrv3 service if loaded
    sc stop GioTest >nul 2>&1
    sc delete GioTest >nul 2>&1
    
    echo [+] Clean. Exiting.
    timeout /t 3
    exit /b 0
)
goto watch
