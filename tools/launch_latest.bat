@echo off
rem Deploy the freshly built loader and launch it. Run elevated.
setlocal
set "ROOT=C:\Users\hgjk\Downloads\podkladka\podkladka"
copy /Y "%ROOT%\5_src_loader\Nexus.exe" "%ROOT%\1_run\Nexus.exe" >nul || (echo deploy FAILED & exit /b 3)
start "" /D "%ROOT%\1_run" "%ROOT%\1_run\Nexus.exe"
echo launched.
endlocal
