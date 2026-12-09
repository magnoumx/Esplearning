@echo off
rem Round D: deeper class dumps + live name strings.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x226E25119A0:0x240 --no-pause
copy /y readmem.log cls_bcam_full.log >nul
RobRunPort.exe --readmem=0x226E1F76640:0x240 --no-pause
copy /y readmem.log cls_gamemodel_full.log >nul
RobRunPort.exe --readmem=0x22795D3F766:0x40 --no-pause
copy /y readmem.log name_bcam.log >nul
RobRunPort.exe --readmem=0x2279609A22F:0x40 --no-pause
copy /y readmem.log name_gm.log >nul
echo ROUNDD_DONE
