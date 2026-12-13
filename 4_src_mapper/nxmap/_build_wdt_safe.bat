@echo off
for /d %%P in ("C:\Program Files (x86)\Microsoft Visual Studio\2022\*") do if exist "%%P\VC\Auxiliary\Build\vcvars64.bat" call "%%P\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cl /nologo /O2 _test_wdt_safe.cpp /Fe:_test_wdt_safe.exe advapi32.lib
