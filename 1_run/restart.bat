@echo off
cd /d "%~dp0"
taskkill /F /IM RobRunPort.exe >nul 2>&1
ping -n 3 127.0.0.1 >nul
start "" RobRunPort.exe --nohide --close-console %*
