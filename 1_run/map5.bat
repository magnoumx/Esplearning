@echo off
cd /d C:\Users\hgjk\Downloads\podkladka\podkladka\1_run
reg delete HKLM\SYSTEM\NxPort /f > nul 2>&1
kd2.exe kernel-mode.sys > C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\kd5.txt 2>&1
