@echo off
rem Elevated: extract every staged overlay discovery.log (owner-only DACL dirs).
set "OUT=C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\ovlogs"
rd /s /q "%OUT%" 2>nul
mkdir "%OUT%" 2>nul
set N=0
for /d %%D in ("%TEMP%\nx*") do (
  if exist "%%D\discovery.log" (
    set /a N+=1
    copy /y "%%D\discovery.log" "%OUT%\d_%%~nxD.log" >nul
  )
)
echo copied %N%
for /d %%D in ("%TEMP%\*") do (
  if exist "%%D\discovery.log" if not exist "%OUT%\d_%%~nxD.log" (
    copy /y "%%D\discovery.log" "%OUT%\d_%%~nxD.log" >nul
  )
)
echo EXTRACT_DONE
