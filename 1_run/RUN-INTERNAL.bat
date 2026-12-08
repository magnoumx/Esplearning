@echo off
setlocal
cd /d "%~dp0"
echo ROB RUN internal runtime
echo Close any old internal DLL session before starting a new one.
RR-Injector.exe RobRunInternal.dll "ROB RUN.exe" Driver.sys
echo exit=%errorlevel%
pause
