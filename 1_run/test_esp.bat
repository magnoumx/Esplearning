@echo off
cd /d %~dp0
echo Testing ESP prerequisites...
echo.

:: Check driver
echo [1] Driver status:
sc query GIO_ESP 2>nul | findstr "STATE"
if errorlevel 1 (
    echo [!] Starting GIO_ESP driver...
    sc start GIO_ESP
)

:: Check game
echo.
echo [2] Game status:
tasklist | findstr /i "ROB RUN"
if errorlevel 1 (
    echo [!] Game NOT running - please launch ROB RUN first!
    pause
    exit /b 1
)

:: Get game PID
for /f "tokens=2" %%i in ('tasklist ^| findstr /i "ROB RUN"') do set GPID=%%i
echo    Game PID: %GPID%

:: Check overlay
echo.
echo [3] Looking for overlay...
dir /b svc_*.exe 2>nul
if errorlevel 1 (
    echo [!] No overlay found!
    pause
    exit /b 1
)

echo.
echo [4] Clear logs and start overlay...
del /q *.log 2>nul

for %%f in (svc_*.exe) do (
    echo Running: %%f
    start "" %%f
    goto :wait
)
:wait
echo.
echo [5] Waiting 10 seconds for overlay to initialize...
timeout /t 10 /nobreak

echo.
echo [6] Checking logs...
if exist status.log (
    echo === status.log ===
    type status.log
) else (
    echo [!] No status.log created
)

echo.
if exist discovery.log (
    echo === discovery.log (last 20 lines) ===
    powershell -Command "Get-Content discovery.log -Tail 20"
) else (
    echo [!] No discovery.log created
)

echo.
pause
