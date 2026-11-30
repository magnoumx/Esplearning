@echo off
cd /d C:\Users\hgjk\Downloads\podkladka\podkladka\1_run
RobRunPort.exe --nohide > C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\ovl_out.txt 2>&1
echo exit=%ERRORLEVEL% >> C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\ovl_out.txt
