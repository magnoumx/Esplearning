@echo off
echo === RAM BSOD Fix ===
echo.
echo You have 40GB (8GB + 32GB). One stick likely has a bad cell.
echo Limiting to 32GB to skip the bad region.
echo This requires a reboot.
echo.

bcdedit /set {current} truncatememory 0x800000000
if %errorlevel% equ 0 (
    echo [+] Memory limited to 32GB. Reboot to apply.
    echo     To undo later: bcdedit /deletevalue {current} truncatememory
) else (
    echo [-] Failed. Trying alternative...
    bcdedit /set truncatememory 0x800000000
)

echo.
echo Rebooting in 5 seconds...
shutdown /r /t 5 /f
