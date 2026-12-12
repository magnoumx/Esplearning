@echo off
cd /d "%~dp0"

echo [1/4] Mapping kernel driver...
nxmap.exe kernel-mode.sys
if %errorlevel% neq 0 (
    echo FAIL: nxmap error %errorlevel%
    pause
    exit /b 1
)
echo [+] Driver mapped

echo [2/4] Cleaning BYOVD traces...
sc stop TSSvc >nul 2>&1
sc delete TSSvc >nul 2>&1
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\TSSvc" /f >nul 2>&1
echo [+] Clean

echo [3/4] Waiting for ROB RUN...
:wait
tasklist /FI "IMAGENAME eq ROB RUN.exe" /NH 2>nul | find /i "ROB RUN" >nul
if %errorlevel% neq 0 (
    echo     Launch ROB RUN via Steam now...
    timeout /t 3 /nobreak >nul
    goto wait
)
for /f "tokens=2" %%A in ('tasklist /FI "IMAGENAME eq ROB RUN.exe" /NH ^| find /i "ROB RUN"') do set PID=%%A
echo [+] Game PID: %PID%
timeout /t 8 /nobreak >nul

echo [4/4] Starting overlay...
start "" RobRunPort.exe --pid=%PID%
echo [+] DONE - Press F1 for menu
pause
