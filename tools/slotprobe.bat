@echo off
rem Read usage slots live (pid 53956), one log per slot.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x7FFDDD628130:0x10 --no-pause
copy /y readmem.log slot_bcam.log >nul
RobRunPort.exe --readmem=0x7FFDDD5A55D0:0x10 --no-pause
copy /y readmem.log slot_gamemodel.log >nul
RobRunPort.exe --readmem=0x7FFDDD5A19C8:0x10 --no-pause
copy /y readmem.log slot_dictbcm.log >nul
echo SLOTS_DONE
