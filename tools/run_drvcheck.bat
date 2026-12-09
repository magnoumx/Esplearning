@echo off
rem Check the live driver device + key state from a fresh process.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
del /q drvcheck.log 2>nul
RobRunPort.exe --drvcheck --no-pause
echo DRVCHECK_DONE
