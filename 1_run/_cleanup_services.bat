@echo off
echo Cleaning leftover services...
sc stop WDTTest2 >nul 2>&1
sc delete WDTTest2 >nul 2>&1
echo Done.
