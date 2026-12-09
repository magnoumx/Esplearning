@echo off
rem Round B1: read class-name pointers (klass+0x10) for each candidate class.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x28220281940:0x20 --no-pause
copy /y readmem.log k1_28220281940.log >nul
RobRunPort.exe --readmem=0x7FFE6DB4FBB0:0x20 --no-pause
copy /y readmem.log k2_7FFE6DB4FBB0.log >nul
RobRunPort.exe --readmem=0x28220282BD0:0x20 --no-pause
copy /y readmem.log k3_28220282BD0.log >nul
RobRunPort.exe --readmem=0x7FFE6882C710:0x20 --no-pause
copy /y readmem.log k4_7FFE6882C710.log >nul
RobRunPort.exe --readmem=0x7FFE6B237990:0x20 --no-pause
copy /y readmem.log k5_7FFE6B237990.log >nul
RobRunPort.exe --readmem=0x2826187BF20:0x20 --no-pause
copy /y readmem.log k6_2826187BF20.log >nul
RobRunPort.exe --readmem=0x2826187AEA0:0x20 --no-pause
copy /y readmem.log k7_2826187AEA0.log >nul
echo ROUNDB1_DONE
