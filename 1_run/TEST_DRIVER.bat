@echo off
cd /d "%~dp0"

echo ========================================
echo   GDrv3 Driver Test
echo ========================================
echo.

:: Check admin
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo [!] Need admin - relaunching...
    powershell -Command "Start-Process '%~f0' -Verb RunAs"
    exit /b
)

echo [1/4] Stopping any old service...
sc stop GDrv3Test >nul 2>&1
sc delete GDrv3Test >nul 2>&1
timeout /t 1 /nobreak >nul

echo [2/4] Creating service...
sc create GDrv3Test type=kernel binPath="%cd%\GDrv3.sys"
if %errorlevel% neq 0 (
    echo [!] Failed to create service
    pause
    exit /b 1
)

echo [3/4] Starting driver...
sc start GDrv3Test
if %errorlevel% neq 0 (
    echo [!] Failed to start driver - check if Secure Boot/HVCI is off
    sc delete GDrv3Test
    pause
    exit /b 1
)

echo [4/4] Checking device...
timeout /t 2 /nobreak >nul
powershell -Command "$h = [System.IO.File]::Open('\\.\GIOV3', 'Open', 'ReadWrite', 'ReadWrite'); if($h){ Write-Host '[OK] GIOV3 device accessible!'; $h.Close() }" 2>&1

echo.
echo Driver loaded successfully!
echo.
echo Now run START_ESP.bat and launch the game.
echo.
pause
