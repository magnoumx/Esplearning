@echo off
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 1
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%I"
if not defined VS exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist "dist" mkdir "dist"
if not exist "obj" mkdir "obj"
cl /nologo /std:c++20 /EHsc /O2 /W4 /MT /D_WIN32_WINNT=0x0A00 Injector\injector.cpp /Fo:obj\injector.obj /Fe:dist\RR-Injector.exe /link /MACHINE:X64
if errorlevel 1 exit /b 1
copy /y "Injector\x64\Release\Driver.sys" "dist\Driver.sys" >nul
if errorlevel 1 exit /b 1
if /i "%~1"=="--injector-only" exit /b 0
call "Internal\build_internal.bat"
if errorlevel 1 exit /b 1
cd /d "%~dp0"
copy /y "Internal\build\RobRunInternal.dll" "dist\RobRunInternal.dll" >nul
if errorlevel 1 exit /b 1
cl /nologo /std:c++20 /EHsc /W4 /MT tests\load_smoke.cpp /Fo:obj\load_smoke.obj /Fe:dist\load-smoke.exe
if errorlevel 1 exit /b 1
"dist\RR-Injector.exe" --check
exit /b %errorlevel%
