@echo off
for %%P in ("C:\Program Files\Microsoft Visual Studio\18\Community" "C:\Program Files\Microsoft Visual Studio\2022\Community") do if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" call "%%~P\VC\Auxiliary\Build\vcvars64.bat" >nul
del *.obj >nul 2>&1
cl /nologo /O2 /MT /EHsc /std:c++20 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /c main.cpp load.cpp pe.cpp sys.cpp hde64.c
if errorlevel 1 (echo COMPILE FAILED & exit /b 1)
link /nologo /SUBSYSTEM:CONSOLE /ENTRY:wmainCRTStartup /OUT:gdrv-loader.exe ^
  main.obj load.obj pe.obj sys.obj hde64.obj ^
  ntdll.lib kernel32.lib advapi32.lib psapi.lib ^
  /NODEFAULTLIB:ntdllp_7.lib
if errorlevel 1 (
  echo Trying with ntdllp_7 and ignoring conflicts...
  link /nologo /SUBSYSTEM:CONSOLE /ENTRY:wmainCRTStartup /OUT:gdrv-loader.exe ^
    main.obj load.obj pe.obj sys.obj hde64.obj ^
    ntdllp_7.lib kernel32.lib advapi32.lib psapi.lib ^
    /IGNORE:4006
)
if errorlevel 1 (echo LINK FAILED & exit /b 1)
echo BUILD_OK
