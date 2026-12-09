@echo off
rem RobRunInternal injection - proven vector (2026-12-07 live evidence:
rem roster=25 on this machine, build 27148287).
rem
rem   Driver.sys            WHQL-signed inject driver -> NtLoadDriver, no
rem                         testsigning, no RTCore64, no blocklist tampering.
rem   RR-Injector.exe       validates the game build (GameAssembly PE gate),
rem                         sends the DLL bytes to the driver (kernel inject).
rem   RobRunInternal-proven.dll  the runtime that ran 2026-12-07 (default).
rem   RobRunInternal.dll         candidate rebuild with current RVAs (backup).
rem
rem Order matters: game FIRST (injector needs its pid), then this script.
rem After the game closes, everything injected dies with it; the driver
rem service stays until reboot (matches the reference flow).
setlocal
cd /d "%~dp0"
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Requesting administrator rights...
    powershell -NoProfile -Command "Start-Process -Verb RunAs -FilePath '%~f0'"
    exit /b 0
)

set "DLL=RobRunInternal-proven.dll"
if /i "%~1"=="candidate" set "DLL=RobRunInternal.dll"

tasklist /FI "IMAGENAME eq ROB RUN.exe" 2>nul | find /I "ROB RUN.exe" >nul
if errorlevel 1 (
    echo [STOP] ROB RUN.exe is not running. Launch the game, wait for the
    echo        menu to appear, then run this script again.
    pause
    exit /b 1
)

echo Injecting %DLL% ...
RR-Injector.exe "%DLL%" "ROB RUN.exe" "Driver.sys"
set "RC=%errorlevel%"
echo.
if %RC%==0 (
    echo [OK] injector returned 0. The driver accepted the request.
    echo      Menu hotkey and ESP verify in game; if nothing renders,
    echo      retry with: INJECT-INTERNAL.bat candidate
) else (
    echo [FAIL] injector exit code %RC%
    echo        3 = game not found   4 = driver load failed
    echo        5 = DeviceIoControl rejected   6 = unsupported game build
)
echo Logs: %%LOCALAPPDATA%%\RobRunInternal\rig-probe.log  (roster/world state)
pause
