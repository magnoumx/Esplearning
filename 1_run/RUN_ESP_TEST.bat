@echo off
title ESP TEST - Run as Administrator!
cd /d "%~dp0"
color 0A

echo ============================================================
echo                    ESP DIAGNOSTIC TEST
echo ============================================================
echo.
echo This script will:
echo   1. Check if driver is loaded
echo   2. Check if game is running  
echo   3. Clear old logs
echo   4. Launch overlay
echo   5. Monitor logs for 30 seconds
echo.
echo REQUIREMENTS:
echo   - Run this as Administrator
echo   - ROB RUN must be running and IN A MATCH
echo.
pause

:: Check admin
net session >nul 2>&1
if errorlevel 1 (
    color 0C
    echo.
    echo [ERROR] Please run as Administrator!
    pause
    exit /b 1
)

:: Check driver
echo.
echo [1/5] Checking GIO_ESP driver...
sc query GIO_ESP | findstr "RUNNING" >nul
if errorlevel 1 (
    echo [!] Starting driver...
    sc start GIO_ESP
    timeout /t 2 /nobreak >nul
)
sc query GIO_ESP | findstr "STATE"

:: Check game
echo.
echo [2/5] Checking ROB RUN...
tasklist | findstr /i "ROB RUN" >nul
if errorlevel 1 (
    color 0E
    echo.
    echo [WARNING] ROB RUN.exe is not running!
    echo.
    echo Please:
    echo   1. Launch ROB RUN via Steam
    echo   2. Get into a match (not lobby!)
    echo   3. Run this script again
    echo.
    pause
    exit /b 1
)
echo [OK] Game is running

:: Get PID
for /f "tokens=2" %%i in ('tasklist ^| findstr /i "ROB RUN"') do (
    echo [OK] Game PID: %%i
    goto :found_game
)
:found_game

:: Clear logs
echo.
echo [3/5] Clearing old logs...
del /q status.log 2>nul
del /q discovery.log 2>nul
del /q hotkeys.log 2>nul
echo [OK] Logs cleared

:: Find latest overlay
echo.
echo [4/5] Finding overlay...
set "LATEST="
for /f "tokens=*" %%f in ('dir /b /od svc_*.exe 2^>nul') do set "LATEST=%%f"
if not defined LATEST (
    color 0C
    echo [ERROR] No overlay found!
    pause
    exit /b 1
)
echo [OK] Using: %LATEST%

:: Launch overlay
echo.
echo [5/5] Launching overlay...
start "" "%LATEST%"
echo [OK] Overlay started

:: Monitor logs
echo.
echo ============================================================
echo                    MONITORING LOGS
echo ============================================================
echo Press Ctrl+C to stop monitoring
echo.
echo Waiting 5 seconds for overlay to initialize...
timeout /t 5 /nobreak >nul

echo.
echo === status.log (updates every second) ===
:monitor
if exist status.log (
    type status.log 2>nul | findstr /v "^$"
    echo.
    echo ---
)
timeout /t 2 /nobreak >nul
goto :monitor
