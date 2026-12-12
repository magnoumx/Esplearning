@echo off
cd /d "C:\podkladka\podkladka\2_src_port"

set "VS="
for %%P in (
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools"
) do if not defined VS if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" set "VS=%%~P"
echo VS=%VS%

call "%VS%\VC\Auxiliary\Build\vcvars64.bat"
echo INCLUDE=%INCLUDE%
echo.
where cl
echo.
cl /nologo /O2 /c rr_esp.c /Fo:test.obj 2>&1
