@echo off
setlocal
cd /d "%~dp0"
set "VS="
for %%P in (
    "C:\Program Files\Microsoft Visual Studio\18\Community"
    "C:\Program Files\Microsoft Visual Studio\18\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\Community"
    "C:\Program Files\Microsoft Visual Studio\2022\Professional"
) do if not defined VS if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" set "VS=%%~P"
if not defined VS ( echo VCVARS_NOT_FOUND & exit /b 1 )
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 ( echo VCVARS_FAIL & exit /b 1 )
cl /nologo /O2 /LD nexus_helper.c /link /OUT:nexus_helper2.dll /SUBSYSTEM:WINDOWS user32.lib > build_helper.out 2>&1
if errorlevel 1 ( echo BUILD_FAIL & tail -5 build_helper.out 2>nul & exit /b 1 )
copy /Y nexus_helper2.dll ..\1_run\nexus_helper2.dll >nul
echo BUILD_OK -> nexus_helper2.dll
