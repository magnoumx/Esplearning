@echo off
rem Live read test against the CURRENT game: module walk + MZ read + PEB probe.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
del /q module.log readmem.log drvcheck.log 2>nul
RobRunPort.exe --drvcheck --no-pause
RobRunPort.exe --dumpmodule=GameAssembly.dll --no-pause
echo READTEST_DONE
