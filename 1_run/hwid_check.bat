@echo off
color 0A
title NEXUS HWID Checker
net session >nul 2>&1
if %ERRORLEVEL% neq 0 (powershell -Command "Start-Process '%~f0' -Verb RunAs" & exit /b)
cd /d "%~dp0"
echo.
echo   === NEXUS HWID CHECKER ===
echo.
NexusGuard.exe scan
echo.
pause
