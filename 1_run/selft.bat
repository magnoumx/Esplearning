@echo off
cd /d C:\Users\hgjk\Downloads\podkladka\podkladka\1_run
start /wait "" RobRunPort.exe --selftest --nohide --no-pause
echo exit=%ERRORLEVEL% > C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\st2.txt
