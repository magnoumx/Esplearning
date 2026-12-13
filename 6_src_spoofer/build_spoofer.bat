@echo off
setlocal enabledelayedexpansion
rem Build the Nexus HWID Spoofer kernel driver.
rem Output: spoofer.sys
cd /d "%~dp0"

set "WINSDK=C:\Program Files (x86)\Windows Kits\10"
set "SDK=10.0.26100.0"
if not exist "%WINSDK%\Include\%SDK%\km\ntddk.h" (
    for /d %%D in ("%WINSDK%\Include\10.*") do (
        if not exist "%WINSDK%\Include\%SDK%\km\ntddk.h" set "SDK=%%~nxD"
    )
)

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
) do (
    if not defined VS if exist "%%~P\VC\Tools\MSVC" set "VS=%%~P"
)
if not defined VS (
    echo [ERROR] Visual Studio with the C++ toolset not found.
    exit /b 1
)

set "MSVC="
for /d %%D in ("%VS%\VC\Tools\MSVC\*") do set "MSVC=%%~nxD"
if not defined MSVC (
    echo [ERROR] no MSVC toolset under "%VS%\VC\Tools\MSVC"
    exit /b 1
)

set "CLX=%VS%\VC\Tools\MSVC\%MSVC%\bin\Hostx64\x64\cl.exe"
set "LNKX=%VS%\VC\Tools\MSVC\%MSVC%\bin\Hostx64\x64\link.exe"
set "INC_KM=%WINSDK%\Include\%SDK%\km"
set "INC_SH=%WINSDK%\Include\%SDK%\shared"
set "INC_CRT=%WINSDK%\Include\%SDK%\km\crt"
set "LIB_KM=%WINSDK%\Lib\%SDK%\km\x64"

if not exist "%INC_KM%\ntddk.h" (
    echo [ERROR] WDK headers not found under "%INC_KM%"
    exit /b 1
)

if not exist "x64" mkdir "x64"

echo [1/2] compiling spoof_drv.c  (MSVC %MSVC%, SDK %SDK%)
"%CLX%" /c /nologo /W3 /O2 /D_WIN64 /D_AMD64_ /DAMD64 /DNDEBUG /MT /GS- /Zc:wchar_t /Zc:forScope /GR- ^
  /I"%INC_KM%" /I"%INC_SH%" /I"%INC_CRT%" /kernel ^
  /Fo"x64\spoof_drv.obj" spoof_drv.c
if errorlevel 1 ( echo [FAILED] compile & exit /b 1 )

echo [2/2] linking spoofer.sys
"%LNKX%" /OUT:"x64\spoofer.sys" /NOLOGO ^
  /NODEFAULTLIB ^
  /LIBPATH:"%LIB_KM%" ^
  ntoskrnl.lib hal.lib wdmsec.lib ^
  /SUBSYSTEM:NATIVE /DRIVER /ENTRY:DriverEntry /MACHINE:X64 /KERNEL ^
  /FIXED:NO ^
  "x64\spoof_drv.obj"
if errorlevel 1 ( echo [FAILED] link & exit /b 1 )

copy /Y "x64\spoofer.sys" "..\1_run\spoofer.sys" >nul 2>&1
echo.
echo BUILD_OK  -^>  x64\spoofer.sys
exit /b 0
