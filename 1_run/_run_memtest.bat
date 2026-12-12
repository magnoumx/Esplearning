@echo off
echo === Running Windows Memory Diagnostic ===
echo This will reboot your PC and test RAM.
echo If bad RAM is found, that's your BSOD cause.
echo.
echo Press any key to schedule memory test and reboot...
pause
mdsched.exe /f
