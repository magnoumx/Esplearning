@echo off
rem DELEGATES to INTERNAL\INJECT-INTERNAL.bat.
rem
rem The old version of this script failed at NtLoadDriver 0xC0000428: it
rem passed 1_run\Driver.sys, which is OUR unsigned WmPort transport, not
rem the WHQL-signed inject driver the RR-Injector needs. The signed
rem driver, the injector and both DLL builds live in INTERNAL\ now.
setlocal
cd /d "%~dp0"
call "INTERNAL\INJECT-INTERNAL.bat" %*
