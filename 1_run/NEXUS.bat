@echo off
setlocal enabledelayedexpansion
color 0A
title NEXUS - ROB RUN

net session >nul 2>&1
if %ERRORLEVEL% neq 0 (
    powershell -Command "Start-Process '%~f0' -Verb RunAs"
    exit /b
)

echo.
echo   ███╗   ██╗███████╗██╗  ██╗██╗   ██╗███████╗
echo   ████╗  ██║██╔════╝╚██╗██╔╝██║   ██║██╔════╝
echo   ██╔██╗ ██║█████╗   ╚███╔╝ ██║   ██║███████╗
echo   ██║╚██╗██║██╔══╝   ██╔██╗ ██║   ██║╚════██║
echo   ██║ ╚████║███████╗██╔╝ ╚██╗╚██████╔╝███████║
echo   ╚═╝  ╚═══╝╚══════╝╚═╝   ╚═╝ ╚═════╝ ╚══════╝
echo.

tasklist /FI "IMAGENAME eq ROB RUN.exe" 2>nul | find "ROB RUN" >nul
if %ERRORLEVEL%==0 (
    echo   [!] Close ROB RUN first.
    pause
    exit /b
)

echo   Choose:
echo   [1] Full Launch (Spoof + Clean + Game + Overlay)
echo   [2] Spoof + Clean only (NexusGuard)
echo   [3] HWID Check only (see current IDs)
echo   [4] Launch Game + Overlay only (already spoofed)
echo.
set /p choice="  > "

if "%choice%"=="3" (
    NexusGuard.exe scan
    pause
    exit /b
)

if "%choice%"=="2" (
    NexusGuard.exe nexus
    exit /b
)

if "%choice%"=="1" (
    echo.
    echo   [1/3] HWID Spoof + Clean...
    NexusGuard.exe apply --machine-guid --product-id --yes
    echo   [OK] Spoofed
    echo.
)

echo   [2/3] Mapping driver...
cd /d "C:\Users\hgjk\Downloads\inj_[unknowncheats.me]_\builds"
echo. | orelia-mapper.exe "orelia-ioctl\orelia-ioctl-fixed.sys" > nul 2>&1
wevtutil cl System >nul 2>&1
wevtutil cl Application >nul 2>&1
del /F /Q "%TEMP%\*.sys" >nul 2>&1
echo   [OK] Driver mapped
echo.

echo   [3/3] Starting game...
start "" "steam://rungameid/4262460"
echo   Waiting for ROB RUN.exe...
:waitgame
timeout /t 3 /nobreak >nul
tasklist /FI "IMAGENAME eq ROB RUN.exe" 2>nul | find "ROB RUN" >nul
if %ERRORLEVEL% neq 0 goto waitgame
echo   [OK] Game running
echo   Loading (20s)...
timeout /t 20 /nobreak >nul

cd /d "%~dp0"
start "" "RobRunPort.exe"
echo   [OK] Overlay started
echo.
echo   ==============================
echo   F1 = Menu   ^|   ALL READY
echo   ==============================
echo.
pause
