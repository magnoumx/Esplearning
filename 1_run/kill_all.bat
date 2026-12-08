@echo off
taskkill /f /im RobRunAIO.exe >nul 2>&1
taskkill /f /im RobRunPort.exe >nul 2>&1
taskkill /f /im backgroundTaskHost.exe >nul 2>&1
taskkill /f /im smartscreen.exe >nul 2>&1
echo killed
