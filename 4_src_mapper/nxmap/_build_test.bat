@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cl /nologo /O2 /MT _test_ntos.cpp /Fe:_test_ntos.exe /link psapi.lib advapi32.lib
