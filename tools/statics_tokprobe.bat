@echo off
rem Token probe: read Il2CppClass_2 area (cand+0xC8..0x128) of each candidate
rem class pointer found beside the catalog static slots. Looking for typedef
rem tokens 0x020010E2 (BattleCharacterModel), 0x02000D13 (WorldEntitiesModel),
rem 0x02001ED7 (BattleCameraModel), 0x02000D04 (WorldModel).
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x28221BBA2A8:0x60 --no-pause
copy /y readmem.log tok_bchar.log >nul
RobRunPort.exe --readmem=0x2822487DE50:0x60 --no-pause
copy /y readmem.log tok_wem.log >nul
RobRunPort.exe --readmem=0x28221BE8358:0x60 --no-pause
copy /y readmem.log tok_bcam.log >nul
RobRunPort.exe --readmem=0x28223C8E040:0x60 --no-pause
copy /y readmem.log tok_wm.log >nul
RobRunPort.exe --readmem=0x28220282008:0x60 --no-pause
copy /y readmem.log tok_k1.log >nul
RobRunPort.exe --readmem=0x28220282C98:0x60 --no-pause
copy /y readmem.log tok_k3.log >nul
echo TOKENPROBE_DONE
