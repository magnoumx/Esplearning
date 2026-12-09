@echo off
rem Run espprobe from 1_run so discovery.log lands readable here.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
del /q discovery.log espprobe.log 2>nul
RobRunPort.exe --espprobe --no-pause
echo PROBE_DONE
