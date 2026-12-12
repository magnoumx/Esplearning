@echo off
echo === Driver Blocklist Status ===
reg query "HKLM\SYSTEM\CurrentControlSet\Control\CI\Config" /v VulnerableDriverBlocklistEnable 2>nul

echo.
echo === Disabling blocklist ===
reg add "HKLM\SYSTEM\CurrentControlSet\Control\CI\Config" /v VulnerableDriverBlocklistEnable /t REG_DWORD /d 0 /f

echo.
echo === Trying GDrv3 load again ===
sc stop GioSvc >nul 2>&1
sc delete GioSvc >nul 2>&1
timeout /t 1 /nobreak >nul
sc create GioSvc type=kernel binPath="C:\podkladka\podkladka\1_run\GDrv3.sys"
sc start GioSvc
sc query GioSvc | findstr STATE
