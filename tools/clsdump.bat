@echo off
rem Dump the live Il2CppClass structs to locate the metadata token offset.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x226E25119A0:0x140 --no-pause
copy /y readmem.log cls_bcam.log >nul
RobRunPort.exe --readmem=0x226E1F76640:0x140 --no-pause
copy /y readmem.log cls_gamemodel.log >nul
echo CLS_DUMP_DONE
