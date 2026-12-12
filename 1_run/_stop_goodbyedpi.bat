@echo off
echo === Stopping GoodbyeDPI (BSOD cause) ===

echo [1] Stopping GoodbyeDPI service...
sc stop GoodbyeDPI
taskkill /F /IM goodbyedpi.exe >nul 2>&1

echo [2] Disabling GoodbyeDPI auto-start...
sc config GoodbyeDPI start= disabled

echo [3] Stopping WinDivert kernel driver...
sc stop WinDivert
sc config WinDivert start= disabled

echo [4] Verify...
sc query GoodbyeDPI | findstr STATE
sc query WinDivert | findstr STATE

echo.
echo Done. If BSODs stop, GoodbyeDPI/WinDivert was the cause.
echo You can use GoodbyeDPI later with a newer version.
pause
