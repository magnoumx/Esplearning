@echo off
title ESP Diagnostic
cd /d %~dp0

echo ============================================
echo         ESP DIAGNOSTIC TOOL
echo ============================================
echo.

:: Check driver
echo [1] Checking GIO_ESP driver...
sc query GIO_ESP | findstr "STATE"
if errorlevel 1 (
    echo [ERROR] Driver not running!
    echo Starting driver...
    sc start GIO_ESP
    timeout /t 2 /nobreak > nul
)

:: Check GIOV3 device
echo.
echo [2] Checking GIOV3 device access...
powershell -Command "try { $h = [IO.File]::Open('\\.\GIOV3', 'Open', 'Read', 'None'); $h.Close(); Write-Host '[OK] GIOV3 device accessible' } catch { Write-Host '[ERROR] Cannot open GIOV3:' $_.Exception.Message }"

:: Check game
echo.
echo [3] Checking ROB RUN process...
tasklist | findstr /i "ROB RUN"
if errorlevel 1 (
    echo [WARNING] Game not running!
    echo Please launch ROB RUN first.
)

:: Clear old logs
echo.
echo [4] Clearing old logs...
del /q status.log 2>nul
del /q discovery.log 2>nul
del /q hotkeys.log 2>nul
del /q wv2_error.log 2>nul

:: Run overlay with diagnostic mode
echo.
echo [5] Starting overlay with diagnostics...
echo Check the console output for errors.
echo.
echo Press any key to start overlay...
pause > nul

:: Run overlay
for %%f in (svc_*.exe) do (
    echo Running %%f...
    %%f
    goto :done
)
echo [ERROR] No overlay executable found!
:done

echo.
echo ============================================
echo Check these files for details:
echo   - status.log
echo   - discovery.log
echo ============================================
pause
