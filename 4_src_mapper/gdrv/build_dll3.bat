@echo off
for %%P in ("C:\Program Files\Microsoft Visual Studio\18\Community" "C:\Program Files\Microsoft Visual Studio\2022\Community") do if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" call "%%~P\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /O2 /GS- /Zl /std:c++20 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /c dll_main.cpp 2>&1
echo ---
dir dll_main.obj 2>nul
