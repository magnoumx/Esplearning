@echo off
rem Round A: read the class word ([obj]) of each catalog-static candidate instance.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
RobRunPort.exe --readmem=0x28221BBA1E0:0x10 --no-pause
copy /y readmem.log cand_bchar.log >nul
RobRunPort.exe --readmem=0x2822487DD88:0x10 --no-pause
copy /y readmem.log cand_wem.log >nul
RobRunPort.exe --readmem=0x28221BE8290:0x10 --no-pause
copy /y readmem.log cand_bcam1.log >nul
RobRunPort.exe --readmem=0x282280D3BD0:0x10 --no-pause
copy /y readmem.log cand_bcam2.log >nul
RobRunPort.exe --readmem=0x28228D3DB40:0x10 --no-pause
copy /y readmem.log cand_wm1.log >nul
RobRunPort.exe --readmem=0x2822FF3F7C8:0x10 --no-pause
copy /y readmem.log cand_wm2.log >nul
RobRunPort.exe --readmem=0x28221E81560:0x10 --no-pause
copy /y readmem.log cand_wm3.log >nul
RobRunPort.exe --readmem=0x28223C8DF78:0x10 --no-pause
copy /y readmem.log cand_wm4.log >nul
RobRunPort.exe --readmem=0x28261872FC0:0x10 --no-pause
copy /y readmem.log cand_dom1.log >nul
RobRunPort.exe --readmem=0x28261876F60:0x10 --no-pause
copy /y readmem.log cand_dom2.log >nul
echo ROUNDA_DONE
