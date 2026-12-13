@echo off
setlocal
rem Build the single-file loader.
rem
rem Everything the customer runs is inside this one executable: the overlay,
rem the mapper, the driver image and the WebView2 shim are encrypted into
rem RCDATA blobs and unpacked into a random temp folder at launch. Build the
rem overlay first (build_port.bat) so the embedded copy is current.
rem
rem Output: Nexus.exe here, copied to ..\1_run and ..\dist\release.
cd /d "%~dp0"

set "VS="
for %%P in (
    "C:\Program Files\Microsoft Visual Studio\18\Community"
    "C:\Program Files\Microsoft Visual Studio\18\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\Community"
    "C:\Program Files\Microsoft Visual Studio\2022\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Community"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Professional"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Enterprise"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
) do if not defined VS if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" set "VS=%%~P"
if not defined VS (
    echo [ERROR] vcvars64.bat not found - edit the VS detection above.
    pause
    exit /b 1
)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 ( echo VCVARS_FAIL & exit /b 1 )

set "SRC=..\1_run"
for %%F in ("%SRC%\RobRunPort.exe" "%SRC%\kd2.exe" "%SRC%\driver.sys" "%SRC%\WebView2Loader.dll") do (
    if not exist "%%~F" (
        echo [ERROR] missing %%~F
        echo         Run ..\2_src_port\build_port.bat first.
        exit /b 1
    )
)

echo [1/4] packer
cl /nologo /O2 /W3 /MT pack_payload.c /Fe:pack_payload.exe || goto fail

echo [2/4] encrypt payloads
if not exist payload mkdir payload
pack_payload.exe "%SRC%\RobRunPort.exe"      payload\overlay.enc || goto fail
pack_payload.exe "%SRC%\kd2.exe"             payload\mapper.enc  || goto fail
pack_payload.exe "%SRC%\driver.sys"          payload\driver.enc  || goto fail
pack_payload.exe "%SRC%\WebView2Loader.dll"  payload\wv2.enc     || goto fail
pack_payload.exe "%SRC%\RTCore64.sys"       payload\\carrier.enc  || goto fail
if not exist "..\2_src_port\icons" ( echo [ERROR] icon pack missing - run tools\extract_icons.py & exit /b 1 )
if exist "..\dist\iconpack_embed" rmdir /s /q "..\dist\iconpack_embed"
python ..\tools\make_icon_pack.py --out ..\dist\iconpack_embed --version embed || goto fail
copy /Y "..\dist\iconpack_embed\robrun-icons-embed.zip" payload\icons.zip >nul || goto fail
pack_payload.exe payload\icons.zip           payload\icons.enc   || goto fail

REM NEXUS_ALLOW_UNSIGNED=1: the deployed auth backend does not sign replies yet
REM (I-030 transition). Accepted replies print a warning, never silent. Flip
REM to 0 once the Worker P-256 key is pinned (owner decision pending).
set "CFLAGS=/nologo /O2 /W3 /MT /std:c++17 /D_CRT_SECURE_NO_WARNINGS /EHsc /DNEXUS_ALLOW_UNSIGNED=1"
set "LIBS=shell32.lib user32.lib advapi32.lib winhttp.lib"

echo [3/4] compile
cl %CFLAGS% /I "..\2_src_port" /c loader.cpp /Fo:loader.obj || goto fail

rem rr_protect_check_debugger is a static inline in rr_protect.h, no object needed

cl %CFLAGS% /c "..\2_src_port\rr_paths.c" /Fo:rr_paths.obj || goto fail
echo [4/4] link + manifest
rc /nologo /fo loader.res loader.rc || goto fail
cl %CFLAGS% loader.obj rr_paths.obj loader.res /Fe:Nexus.exe /link /SUBSYSTEM:CONSOLE %LIBS% || goto fail

del /q loader.obj rr_paths.obj loader.res pack_payload.obj 2>nul
copy /Y Nexus.exe "%SRC%\Nexus.exe" >nul
if exist ..\dist\release (
    del /q ..\dist\release\* >nul 2>&1
    copy /Y Nexus.exe ..\dist\release\Nexus.exe >nul
)
echo BUILD_OK  -  Nexus.exe (self-contained console loader)
exit /b 0

:fail
echo BUILD_FAIL
exit /b 1
