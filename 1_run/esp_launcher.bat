@echo off
setlocal
cd /d "%~dp0"

echo ============================================
echo   ROB RUN ESP Launcher (GDrv3 Backend)
echo ============================================
echo.

:: Check admin
net session >nul 2>&1 || (
    echo [!] Need admin. Relaunching...
    powershell -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

:: Load GDrv3.sys
echo [1] Loading GDrv3 driver...
set SVC=GIO_%RANDOM%
copy /y GDrv3.sys "%TEMP%\%SVC%.sys" >nul
sc create %SVC% type= kernel binPath= "%TEMP%\%SVC%.sys" >nul 2>&1
sc start %SVC% >nul 2>&1
timeout /t 2 /nobreak >nul

:: Verify device
powershell -Command "try { $f=[System.IO.File]::Open('\\.\GIOV3','Open','Read'); $f.Close(); exit 0 } catch { exit 1 }"
if errorlevel 1 (
    echo [-] GDrv3 device not found!
    pause
    exit /b 1
)
echo [+] GDrv3 loaded (\\.\GIOV3)

:: Detect game
echo.
echo [2] Waiting for ROB RUN.exe...
echo     Start the game now via Steam.
:waitgame
timeout /t 2 /nobreak >nul
tasklist /fi "imagename eq ROB RUN.exe" 2>nul | find /i "ROB RUN.exe" >nul
if errorlevel 1 goto waitgame

for /f "tokens=2" %%p in ('tasklist /fi "imagename eq ROB RUN.exe" /nh 2^>nul ^| findstr /i "ROB"') do set GPID=%%p
echo [+] Game found: PID %GPID%

:: Launch overlay with random name
echo.
echo [3] Starting overlay...
set OVNAME=svchost_%RANDOM%.exe
copy /y RobRunPort.exe "%TEMP%\%OVNAME%" >nul
start "" "%TEMP%\%OVNAME%"
echo [+] Overlay running as %OVNAME%

echo.
echo ============================================
echo   ESP should now render over the game.
echo   Press any key when done to cleanup.
echo ============================================
pause >nul

:: Cleanup
echo.
echo [4] Cleanup...
taskkill /f /im "%OVNAME%" >nul 2>&1
sc stop %SVC% >nul 2>&1
sc delete %SVC% >nul 2>&1
del /q "%TEMP%\%SVC%.sys" "%TEMP%\%OVNAME%" >nul 2>&1
echo [+] Done.
