@echo off
rem Remap a fresh driver instance. Run elevated.
set "OUT=%LOCALAPPDATA%\Temp\map_out.txt"
call :main > "%OUT%" 2>&1
exit /b %ERRORLEVEL%
:main
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
copy /Y "driver.sys" "kernel-mode.sys" >nul || (echo copy FAILED & exit /b 1)
for /f %%H in ('powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath 'kernel-mode.sys').Hash"') do set "HASH=%%H"
if /I "%HASH%"=="EC3A09682C300747DC3029C4BACA5728B01403B20E2193A802BF80DBB14166AA" (
    echo [STOP] known-bad driver image - rebuild required
    exit /b 2
)
echo SHA256: %HASH%
.\kd2.exe .\kernel-mode.sys
echo kd2 exit=%ERRORLEVEL%
exit /b %ERRORLEVEL%
