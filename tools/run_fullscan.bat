@echo off
rem Empirical roster-scan test with slot-seeded classes, from 1_run.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
del /q fullscan.log discovery.log 2>nul
RobRunPort.exe --fullscan --no-pause
echo FULLSCAN_DONE
