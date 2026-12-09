@echo off
rem Stage 2: 0x40-byte windows centered on each static slot to find alignment.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x7FFE702C48C8:0x40 --no-pause
copy /y readmem.log win_worldmodel.log >nul
RobRunPort.exe --readmem=0x7FFE702BC1F0:0x40 --no-pause
copy /y readmem.log win_battlecam.log >nul
RobRunPort.exe --readmem=0x7FFE702C86A0:0x40 --no-pause
copy /y readmem.log win_wem.log >nul
RobRunPort.exe --readmem=0x7FFE70286808:0x40 --no-pause
copy /y readmem.log win_bchar.log >nul
RobRunPort.exe --readmem=0x7FFE7073AFF4:0x40 --no-pause
copy /y readmem.log win_domain.log >nul
echo STAGE2_DONE
