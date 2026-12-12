@echo off
:: Unload GDrv3 after done with ESP
net session >nul 2>&1 || (
    powershell -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)
sc stop GIOv3Svc >nul 2>&1
sc delete GIOv3Svc >nul 2>&1
echo [+] GDrv3 unloaded
