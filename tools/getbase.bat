@echo off
rem Get module bases for the new game pid (elevated, writes 1_run\module.log).
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
del /q module.log 2>nul
RobRunPort.exe --dumpmodule=GameAssembly.dll --no-pause
echo MODULES_DONE
