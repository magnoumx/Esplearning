@echo off  
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cl /nologo /O2 /MT _test_reads.cpp /Fe:_test_reads.exe /link advapi32.lib
