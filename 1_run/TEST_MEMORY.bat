@echo off
setlocal
cd /d "%~dp0"

net session >nul 2>&1 || (
    powershell -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

echo Testing GDrv3 memory access...
echo.

:: Ensure driver is loaded
sc query GIO_ESP 2>nul | find "RUNNING" >nul || (
    sc create GIO_ESP type= kernel binPath= "%~dp0GDrv3.sys" >nul 2>&1
    sc start GIO_ESP
    timeout /t 2 /nobreak >nul
)

echo [+] Driver status:
sc query GIO_ESP | find "STATE"

echo.
echo [+] Testing device access...
powershell -Command "$h = [System.IO.File]::Open('\\.\GIOV3', 'Open', 'ReadWrite', 'ReadWrite'); if($h) { Write-Host '[+] Device opened successfully'; $h.Close() } else { Write-Host '[-] Failed to open device' }"

echo.
pause
