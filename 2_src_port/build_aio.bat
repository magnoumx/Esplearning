@echo off
setlocal
rem Build the all-in-one launcher (RobRunAIO.exe).
rem
rem The launcher embeds the payload files from ..\1_run:
rem   kd2.exe, kernel-mode.sys, RobRunPort.exe, WebView2Loader.dll
rem so rebuild those first if you changed the overlay or the driver.
rem Output: RobRunAIO.exe here, copied to ..\1_run\RobRunAIO.exe.
cd /d "%~dp0"

set "VS="
for %%P in (
    "C:\Program Files\Microsoft Visual Studio\18\Community"
    "C:\Program Files\Microsoft Visual Studio\18\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\Community"
    "C:\Program Files\Microsoft Visual Studio\2022\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise"
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Community"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Professional"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Enterprise"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
) do if not defined VS if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" set "VS=%%~P"
if not defined VS (
    echo [ERROR] vcvars64.bat not found - install the MSVC C++ workload
    echo         or add your Visual Studio path to the detection list.
    pause
    exit /b 1
)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 ( echo VCVARS_FAIL & exit /b 1 )

rem Ensure Windows SDK paths are in INCLUDE/LIB/PATH
set "WINSDK_INC=C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0"
set "WINSDK_LIB=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0"
if exist "%WINSDK_INC%\um\windows.h" (
    set "INCLUDE=%WINSDK_INC%\ucrt;%WINSDK_INC%\um;%WINSDK_INC%\shared;%WINSDK_INC%\winrt;%WINSDK_INC%\cppwinrt;%INCLUDE%"
    set "LIB=%WINSDK_LIB%\ucrt\x64;%WINSDK_LIB%\um\x64;%LIB%"
    set "PATH=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64;%PATH%"
)

rem Payload inputs must exist before the resource compiler runs.
for %%F in ("..\1_run\kd2.exe" "..\1_run\kernel-mode.sys" "..\1_run\RobRunPort.exe" "..\1_run\WebView2Loader.dll") do (
    if not exist %%F (
        echo [ERROR] missing payload: %%~F
        pause
        exit /b 1
    )
)
rem The loader must embed the overlay that was just built. A stale
rem ..\1_run\RobRunPort.exe silently ships old discovery code and produces
rem "0 players" with no build error, so make the mismatch fatal.
if not exist RobRunPort.exe (
    echo [ERROR] RobRunPort.exe missing - run build_port.bat first
    pause
    exit /b 1
)
fc /b RobRunPort.exe "..\1_run\RobRunPort.exe" >nul
if errorlevel 1 (
    echo [ERROR] ..\1_run\RobRunPort.exe is not the freshly built overlay
    echo         run build_port.bat first; refusing to embed stale code
    pause
    exit /b 1
)
if not exist payload mkdir payload >nul 2>&1
python ..\tools\pack_payload.py "..\1_run\kd2.exe" payload\kd2.enc || goto fail
python ..\tools\pack_payload.py "..\1_run\kernel-mode.sys" payload\driver.enc || goto fail
python ..\tools\pack_payload.py "..\1_run\RobRunPort.exe" payload\overlay.enc || goto fail
python ..\tools\pack_payload.py "..\1_run\WebView2Loader.dll" payload\webview2.enc || goto fail

set "CFLAGS=/nologo /O2 /W3 /MT /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /FI nx_user32_force.h"

echo [1/3] resources
rc /nologo /fo aio.res aio_launcher.rc || goto fail
echo [2/3] compile
cl %CFLAGS% /c aio_launcher.c /Fo:aio_launcher.obj || goto fail
cl %CFLAGS% /c nx_user32.c /Fo:nx_user32.obj || goto fail
echo [3/3] link
link /nologo /SUBSYSTEM:WINDOWS /MACHINE:X64 /OUT:overlay.exe ^
  /MANIFEST:EMBED /MANIFESTINPUT:aio.manifest ^
  /MANIFESTUAC:"level='requireAdministrator' uiAccess='false'" ^
  aio_launcher.obj nx_user32.obj aio.res ^
  gdi32.lib advapi32.lib comctl32.lib bcrypt.lib || goto fail

python ..\tools\eac_scrub.py overlay.exe || goto fail
if not exist "..\1_run\dist" mkdir "..\1_run\dist"
copy /Y overlay.exe "..\1_run\dist\overlay.exe" >nul
echo.
echo BUILD_OK  -^>  overlay.exe  (copied to ..\1_run\dist)
echo Run ..\1_run\dist\overlay.exe as administrator; it prompts for elevation.
exit /b 0

:fail
echo BUILD_FAIL
exit /b 1
