@echo off
taskkill /f /im RobRunPort.exe >nul 2>&1
timeout /t 2 /nobreak >nul
copy /y "%~dp0nexus_helper2.dll" "%TEMP%\nexus_helper2.dll" >nul
start "" "%~dp0RobRunPort.exe" --no-loader
echo restarted
