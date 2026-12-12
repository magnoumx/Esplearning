@echo off
cd /d "%~dp0"
net session >nul 2>&1 || (powershell -Command "Start-Process '%~f0' -Verb RunAs" & exit /b)

echo [1] Stopping EAC services...
sc stop EasyAntiCheat >nul 2>&1
sc stop EasyAntiCheat_EOS >nul 2>&1

echo [2] Loading GDrv3...
sc query GIOv3Svc 2>nul | find "RUNNING" >nul && goto :ready
sc create GIOv3Svc type= kernel binPath= "%~dp0GDrv3.sys" >nul 2>&1
sc start GIOv3Svc >nul 2>&1
timeout /t 2 /nobreak >nul

:ready
sc query GIOv3Svc 2>nul | find "RUNNING" >nul
if errorlevel 1 (echo [-] GDrv3 failed to load & pause & exit /b 1)
echo [+] GDrv3 RUNNING

echo [3] Testing device access...
powershell -Command "$h=[System.IO.FileStream]::new('\\.\GIOV3','Open','ReadWrite','None');$h.Close();exit 0" 2>nul
if errorlevel 1 (echo [-] Device access denied & pause & exit /b 1)
echo [+] GIOV3 accessible

echo.
echo === Ready! Now: ===
echo 1. Run RobRunPort.exe (overlay)
echo 2. Start game via Steam
echo.
