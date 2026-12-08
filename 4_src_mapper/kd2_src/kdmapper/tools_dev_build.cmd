@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
msbuild kdmapper.vcxproj /p:Configuration=Release /p:Platform=x64 /m
if errorlevel 1 exit /b 2
copy /Y x64\Release\kdmapper.exe "C:\Users\hgjk\tmp\robrun\build-local\kdmapper.exe" >nul 2>&1
copy /Y x64\Release\kdmapper.exe "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\kdmapper2.exe" >nul 2>&1
echo KDMAPPER_BUILD_OK
