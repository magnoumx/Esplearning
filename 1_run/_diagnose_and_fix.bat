@echo off
echo === Quick system diagnostics ===

echo [1] Deleting leftover WDTTest2 service...
sc stop WDTTest2 >nul 2>&1
sc delete WDTTest2 >nul 2>&1
echo Done.

echo [2] Running System File Checker (quick)...
sfc /scannow /offbootdir=C:\ /offwindir=C:\Windows 2>nul || sfc /scannow

echo [3] Checking recent driver verifier state...
verifier /query

echo [4] Checking for pending Windows Updates that might have broken something...
powershell -Command "Get-HotFix | Sort-Object InstalledOn -Descending | Select-Object -First 5 | Format-Table HotFixID,InstalledOn,Description"

echo Done.
