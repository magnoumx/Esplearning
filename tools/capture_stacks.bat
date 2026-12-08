@echo off
rem Launch loader, wait, then dump all thread stacks of the staged overlay
rem and the loader with cdb for the silent-reader diagnosis. Run elevated.
setlocal
set "ROOT=C:\Users\hgjk\Downloads\podkladka\podkladka"
set "CDB=C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe"
set "OUT=%LOCALAPPDATA%\Temp\nx_stacks.txt"

start "" /D "%ROOT%\1_run" "%ROOT%\1_run\Nexus.exe"
echo launched loader, waiting 75s for attach+wedge...
timeout /t 75 /nobreak >nul

for /f "tokens=2 delims==" %%i in ('wmic process where "ExecutablePath like '%%Temp\nx%%'" get ProcessId /value 2^>nul ^| find "="') do (
  >>"%OUT%" echo ---------- OVERLAY PID %%i ----------
  "%CDB%" -p %%i -c "~*k; qd" >>"%OUT%" 2>&1
)
for /f "tokens=2 delims==" %%i in ('wmic process where "Name='Nexus.exe'" get ProcessId /value 2^>nul ^| find "="') do (
  >>"%OUT%" echo ---------- LOADER PID %%i ----------
  "%CDB%" -p %%i -c "~*k; qd" >>"%OUT%" 2>&1
)
type "%OUT%"
endlocal
