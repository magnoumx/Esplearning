@echo off
set "VS="
for %%P in (
    "C:\Program Files\Microsoft Visual Studio\18\Community"
    "C:\Program Files\Microsoft Visual Studio\18\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\Community"
    "C:\Program Files\Microsoft Visual Studio\2022\Professional"
) do if not defined VS if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" set "VS=%%~P"
if not defined VS ( echo NO_VS & exit /b 1 )
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /O2 /MT /EHsc /D_CRT_SECURE_NO_WARNINGS nxmap.cpp /Fe:build\nxmap.exe /link /SUBSYSTEM:CONSOLE advapi32.lib ntdll.lib
if errorlevel 1 (echo BUILD_FAIL & exit /b 1)
echo BUILD_OK
