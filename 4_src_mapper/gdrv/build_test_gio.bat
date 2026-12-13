@echo off
for %%P in ("C:\Program Files\Microsoft Visual Studio\18\Community" "C:\Program Files\Microsoft Visual Studio\2022\Community") do if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" call "%%~P\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /O2 /MT /D_CRT_SECURE_NO_WARNINGS test_gio.cpp /Fe:test_gio.exe /link ntdll.lib advapi32.lib psapi.lib
