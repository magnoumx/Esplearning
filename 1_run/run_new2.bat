@echo off
taskkill /f /im RobRunAIO.exe >nul 2>&1
taskkill /f /im RobRunPort.exe >nul 2>&1
timeout /t 2 /nobreak >nul
start "" "%~dp0RobRunAIO.exe" --ini "%~dp0RobRunAIO.ini"
