@echo off
rem Live in-world discovery diagnostics. Run elevated.
cd /d "C:\Users\hgjk\Downloads\podkladka\podkladka\1_run"
del /q classfind.log findwem.log espprobe.log entrydiag.log 2>nul
RobRunPort.exe --classfind=BattleCharacterModel --no-pause
RobRunPort.exe --findwem --no-pause
RobRunPort.exe --espprobe --no-pause
RobRunPort.exe --entrydiag --no-pause
echo DIAGS_DONE
