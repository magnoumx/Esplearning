@echo off
cd /d C:\podkladka\podkladka\1_run
del /q probe.log >nul 2>&1
RobRunPort.exe --probe > nul 2>&1
