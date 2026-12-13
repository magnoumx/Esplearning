@echo off
for %%P in ("C:\Program Files\Microsoft Visual Studio\18\Community" "C:\Program Files\Microsoft Visual Studio\2022\Community") do if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" call "%%~P\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /O2 /MT /EHsc /D_CRT_SECURE_NO_WARNINGS nxload.cpp /Fe:nxload.exe /link ntdll.lib advapi32.lib psapi.lib
