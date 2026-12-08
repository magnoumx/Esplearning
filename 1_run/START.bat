@echo off
setlocal
rem Single entry point. Nexus.exe is the whole product: the console asks for
rem the licence key, maps the kernel transport if it is not already up, then
rem starts the overlay. Nothing else has to be present or run by hand.
cd /d "%~dp0"

if not exist "Nexus.exe" (
    echo [ERROR] Nexus.exe is missing from "%CD%"
    pause
    exit /b 1
)

rem Args are forwarded, so START.bat --key=XXXX skips the prompt.
start "Nexus" "Nexus.exe" %*
exit /b 0
