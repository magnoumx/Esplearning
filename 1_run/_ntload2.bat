@echo off
copy /Y "C:\podkladka\podkladka\1_run\GDrv3.sys" "C:\Windows\Temp\gdrv3.sys" >nul
echo File copied to C:\Windows\Temp\gdrv3.sys

sc stop GioX >nul 2>&1
sc delete GioX >nul 2>&1
timeout /t 1 /nobreak >nul

sc create GioX type=kernel binPath="C:\Windows\Temp\gdrv3.sys"
sc start GioX
sc query GioX | findstr STATE

echo.
echo Device test:
python -c "import ctypes; h=ctypes.windll.kernel32.CreateFileW('\\\\.\\GIOV3',0xC0000000,3,None,3,0,None); print('Handle:',h,'OK' if h!=-1 else 'FAIL err='+str(ctypes.windll.kernel32.GetLastError())); ctypes.windll.kernel32.CloseHandle(h) if h!=-1 else None"

sc stop GioX >nul 2>&1
sc delete GioX >nul 2>&1
