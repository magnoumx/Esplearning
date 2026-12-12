@echo off
cd /d C:\podkladka\podkladka\1_run

echo [1] Creating service...
sc create WDTKernel type=kernel binPath="%cd%\WDTKernel.sys"
echo [2] Starting...
sc start WDTKernel
echo [3] Waiting 3s...
timeout /t 3 /nobreak >nul

echo [4] Testing device access...
powershell -Command "try { $h=[IO.File]::Open('\\.\__WDT__','Open','ReadWrite','None'); 'OPEN OK'; $h.Close() } catch { 'OPEN FAIL: '+$_.Exception.Message }"

echo [5] Trying CreateFile via Python...
python -c "import ctypes; h=ctypes.windll.kernel32.CreateFileW(r'\\.\__WDT__',0xC0000000,0,None,3,0,None); print('Handle:',h,'Err:',ctypes.windll.kernel32.GetLastError() if h==-1 else 'OK'); ctypes.windll.kernel32.CloseHandle(h) if h!=-1 else None" 2>nul || echo Python not available

echo [6] Cleanup...
sc stop WDTKernel >nul 2>&1
sc delete WDTKernel >nul 2>&1

echo Done.
