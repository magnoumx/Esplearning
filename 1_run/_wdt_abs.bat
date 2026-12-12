@echo off
echo [1] Creating WDT service with absolute path...
sc create WDTAbs type=kernel binPath="C:\podkladka\podkladka\1_run\WDTKernel.sys"
echo [2] Starting...
sc start WDTAbs
if %errorlevel% neq 0 (
    echo START FAILED: %errorlevel%
    sc delete WDTAbs >nul 2>&1
    pause
    exit /b
)
echo [3] Waiting 3s for KMDF...
timeout /t 3 /nobreak >nul
echo [4] Device test...
python -c "import ctypes; h=ctypes.windll.kernel32.CreateFileW('\\\\.\\\\_\\_WDT\\_\\_',0xC0000000,0,None,3,0,None); print('Handle:',h,'Err:',ctypes.windll.kernel32.GetLastError() if h==-1 else 'OK')"
echo [5] Cleanup...
sc stop WDTAbs >nul 2>&1
sc delete WDTAbs >nul 2>&1
echo Done.
