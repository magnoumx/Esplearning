@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /O2 /MT _hwidprobe.c /link /OUT:_hwidprobe.exe bcrypt.lib advapi32.lib uuid.lib ole32.lib >nul 2>&1
