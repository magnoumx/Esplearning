@echo off
rem Probe the current game with the current 02:34 binary: attach + read chain.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
del /q probe.log discovery.log 2>nul
RobRunPort.exe --probe --no-pause
echo PROBE_DONE
