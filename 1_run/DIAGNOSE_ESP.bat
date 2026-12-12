@echo off
setlocal
cd /d "%~dp0"
echo ========================================
echo     ESP DIAGNOSTIC TOOL
echo ========================================
echo.

:: Check admin
net session >nul 2>&1 || (
    echo [!] Need admin. Relaunching...
    powershell -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

echo [1/6] Checking driver...
sc query GIO_ESP 2>nul | find "RUNNING" >nul
if errorlevel 1 (
    echo [!] GIO_ESP driver not running. Starting...
    sc create GIO_ESP type= kernel binPath= "%~dp0GDrv3.sys" >nul 2>&1
    sc start GIO_ESP >nul 2>&1
    timeout /t 2 /nobreak >nul
    sc query GIO_ESP | find "RUNNING" >nul || (
        echo [-] FAILED to start driver!
        pause
        exit /b 1
    )
)
echo [+] Driver OK

echo.
echo [2/6] Checking game process...
tasklist /FI "IMAGENAME eq ROB RUN.exe" 2>nul | find "ROB RUN" >nul
if errorlevel 1 (
    echo [!] Game not running!
    echo     Please launch ROB RUN via Steam and get into a match.
    echo     Press any key when ready...
    pause >nul
)
for /f "tokens=2" %%p in ('tasklist /FI "IMAGENAME eq ROB RUN.exe" /NH ^| find "ROB RUN"') do set GAME_PID=%%p
echo [+] Game PID: %GAME_PID%

echo.
echo [3/6] Checking GameAssembly.dll...
wmic process where "processid=%GAME_PID%" get ExecutablePath 2>nul | find "ROB RUN" >nul
if errorlevel 1 (
    echo [!] Cannot verify game path
) else (
    echo [+] Game process verified
)

echo.
echo [4/6] Clearing old logs...
del /q status.log discovery.log 2>nul
echo [+] Logs cleared

echo.
echo [5/6] Starting overlay with diagnostics...
set OVNAME=diag_%RANDOM%.exe
copy /y RobRunPort.exe "%TEMP%\%OVNAME%" >nul
start "" "%TEMP%\%OVNAME%"
echo [+] Overlay started: %OVNAME%

echo.
echo [6/6] Monitoring logs (Ctrl+C to stop)...
echo.
echo Waiting for overlay to initialize (10 sec)...
timeout /t 10 /nobreak >nul

echo.
echo === status.log (last 20 lines) ===
type status.log 2>nul | more +0
echo.
echo === discovery.log (last 20 lines) ===
type discovery.log 2>nul | more +0

echo.
echo ========================================
echo KEY THINGS TO CHECK:
echo - status.log: "n=X" should show player count
echo - status.log: "world=0x..." should be non-zero
echo - discovery.log: class discovery output
echo ========================================
echo.
pause
