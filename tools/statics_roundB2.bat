@echo off
rem Round B2: read the class-name strings behind the candidate name pointers.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x282203302F0:0x40 --no-pause
copy /y readmem.log name_k1.log >nul
RobRunPort.exe --readmem=0x282203319A0:0x40 --no-pause
copy /y readmem.log name_k3.log >nul
RobRunPort.exe --readmem=0x28261873F80:0x40 --no-pause
copy /y readmem.log name_k7.log >nul
echo ROUNDB2_DONE
