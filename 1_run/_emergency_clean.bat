@echo off
echo === EMERGENCY CLEANUP ===

echo [1] Stopping all drivers...
sc stop GioSvc >nul 2>&1
sc stop GioX >nul 2>&1
sc stop GioTest >nul 2>&1
sc stop GioTest2 >nul 2>&1
sc stop WDTAbs >nul 2>&1
sc stop WDTKernel >nul 2>&1
sc stop WDTQuick >nul 2>&1
sc stop KslDTest >nul 2>&1
sc stop TSSvc >nul 2>&1

echo [2] Deleting all services...
sc delete GioSvc >nul 2>&1
sc delete GioX >nul 2>&1
sc delete GioTest >nul 2>&1
sc delete GioTest2 >nul 2>&1
sc delete WDTAbs >nul 2>&1
sc delete WDTKernel >nul 2>&1
sc delete WDTQuick >nul 2>&1
sc delete KslDTest >nul 2>&1
sc delete TSSvc >nul 2>&1

echo [3] Killing overlays...
taskkill /F /IM "sihost_*.exe" >nul 2>&1
taskkill /F /IM "dllhost_*.exe" >nul 2>&1
taskkill /F /IM "SearchHost_*.exe" >nul 2>&1
taskkill /F /IM "RuntimeBroker_*.exe" >nul 2>&1
taskkill /F /IM "svchost_*.exe" >nul 2>&1
taskkill /F /IM "RobRunPort.exe" >nul 2>&1

echo [4] Deleting temp files...
del /q "C:\Windows\Temp\gdrv3.sys" >nul 2>&1
del /q "C:\Windows\Temp\gio_debug.log" >nul 2>&1
del /q "C:\Windows\Temp\ksld_debug.log" >nul 2>&1

echo [5] Cleaning random-named overlay copies...
del /q "C:\podkladka\podkladka\1_run\svchost_*.exe" >nul 2>&1
del /q "C:\podkladka\podkladka\1_run\RuntimeBroker_*.exe" >nul 2>&1
del /q "C:\podkladka\podkladka\1_run\SearchHost_*.exe" >nul 2>&1
del /q "C:\podkladka\podkladka\1_run\dllhost_*.exe" >nul 2>&1
del /q "C:\podkladka\podkladka\1_run\sihost_*.exe" >nul 2>&1
del /q "C:\podkladka\podkladka\1_run\WmiPrvSE_*.exe" >nul 2>&1

echo [+] All traces cleaned.
