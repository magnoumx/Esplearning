@echo off
cd /d C:\podkladka\podkladka\1_run

echo [1] Loading GDrv3 via NtLoadDriver...
sc create GioTest type=kernel binPath="\??\C:\podkladka\podkladka\1_run\GDrv3.sys" >nul 2>&1
sc start GioTest
if %errorlevel% neq 0 (
    echo Trying sc start with normal path...
    sc delete GioTest >nul 2>&1
    sc create GioTest type=kernel binPath="C:\podkladka\podkladka\1_run\GDrv3.sys"
    sc start GioTest
)

echo [2] Waiting 1s...
timeout /t 1 /nobreak >nul

echo [3] Testing device \\.\GIOV3 ...
python -c "import ctypes; h=ctypes.windll.kernel32.CreateFileW('\\\\.\\GIOV3',0xC0000000,3,None,3,0,None); print('Handle:',h,'Err:' if h==-1 else 'OK',ctypes.windll.kernel32.GetLastError() if h==-1 else ''); ctypes.windll.kernel32.CloseHandle(h) if h!=-1 else None"

echo [4] Cleanup...
sc stop GioTest >nul 2>&1
sc delete GioTest >nul 2>&1
