@echo off
cd /d C:\podkladka\podkladka\1_run
sc create WDTQuick type=kernel binPath="%cd%\WDTKernel.sys" >nul 2>&1
sc start WDTQuick >nul 2>&1
echo Waiting 2s for KMDF init...
timeout /t 2 /nobreak >nul

echo Trying device...
powershell -Command "$h = [System.IO.File]::Open('\\.\__WDT__','Open','ReadWrite','None'); 'Device: OPEN'; $h.Close()" 2>nul || echo Device: NOT FOUND

echo Cleaning...
sc stop WDTQuick >nul 2>&1
sc delete WDTQuick >nul 2>&1
