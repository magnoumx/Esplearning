@echo off
cd /d C:\podkladka\podkladka\1_run
set NX_DLOG=1
RobRunPort.exe --probe > probe_dlog.txt 2>&1
