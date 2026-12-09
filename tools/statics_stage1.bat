@echo off
rem Stage 1: read il2cpp model static slots + domain global. Run elevated.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x7FFE702C48E8:0x10 --no-pause
copy /y readmem.log statics_worldmodel.log >nul
RobRunPort.exe --readmem=0x7FFE702BC210:0x10 --no-pause
copy /y readmem.log statics_battlecam.log >nul
RobRunPort.exe --readmem=0x7FFE702C86C0:0x10 --no-pause
copy /y readmem.log statics_wem.log >nul
RobRunPort.exe --readmem=0x7FFE70286828:0x10 --no-pause
copy /y readmem.log statics_bchar.log >nul
RobRunPort.exe --readmem=0x7FFE7073B014:0x10 --no-pause
copy /y readmem.log statics_domain.log >nul
echo STAGE1_DONE
