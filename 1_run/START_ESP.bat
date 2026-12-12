@echo off
setlocal EnableExtensions
cd /d "%~dp0"
echo ============================================
echo ROB RUN ESP - mapped Qn7Svc backend
echo ============================================
echo.
:: --- admin ---
net session >nul 2>&1 || (
  echo [!] Elevating...
  powershell -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
:: --- unload the old GDrv3 carrier: its MmMapIoSpace physmem path corrupts
:: the PFN database (BugCheck 0x1A/0x41791) under sustained reads. It is no
:: longer used by the client. ---
echo [1/4] Stopping legacy GDrv3 services...
sc stop GIO_ESP >nul 2>&1
sc stop GIOv3Svc >nul 2>&1
sc delete GIO_ESP >nul 2>&1

:: --- map the Qn7Svc driver through kd2 (idempotent: skip if already live) ---
echo [2/4] Checking Qn7Svc transport...
powershell -NoProfile -Command "$p='\\.\Qn7Svc'; Add-Type -TypeDefinition 'using System;using System.Runtime.InteropServices;public class Q{[DllImport(\"kernel32\",SetLastError=true,CharSet=CharSet.Unicode)]public static extern IntPtr CreateFileW(string n,uint a,uint s,IntPtr sa,uint c,uint f,IntPtr t);[DllImport(\"kernel32\")]public static extern bool CloseHandle(IntPtr h);}'; $h=[Q]::CreateFileW($p,0xC0000000,3,[IntPtr]::Zero,3,0,[IntPtr]::Zero); if($h -ne [IntPtr](-1) -and $h -ne [IntPtr]::Zero){[Q]::CloseHandle($h)|Out-Null; exit 0}; exit 1"
if errorlevel 1 (
  echo [*] Mapping kernel-mode.sys with kd2...
  if not exist "%~dp0kernel-mode.sys" (
    echo [-] kernel-mode.sys missing next to this script.
    pause
    exit /b 1
  )
  "%~dp0kd2.exe" --auto
  if errorlevel 1 (
    echo [-] kd2 mapping failed.
    pause
    exit /b 1
  )
)
echo [+] Transport ready

:: --- wait for the game BEFORE starting the overlay: launched with no game the
:: scanner can spin on stale regions at high CPU; started once ROB RUN is up it
:: attaches immediately and stays cheap. ---
echo [3/4] Waiting for ROB RUN... (start it through Steam now)
:waitgame
timeout /t 2 /nobreak >nul
tasklist /fi "imagename eq ROB RUN.exe" 2>nul | find /i "ROB RUN" >nul
if errorlevel 1 goto :waitgame
echo [+] Game detected.

:: --- start the overlay under a random, Windows-looking name ---
echo [4/4] Starting overlay...
set "OV=%~dp0svc_%RANDOM%%RANDOM%.exe"
copy /Y "%~dp0RobRunPort.exe" "%OV%" >nul
start "" "%OV%"
echo [+] Overlay: %OV%
echo.

set "LOG=C:\ProgramData\Microsoft\DeviceSync\logs\status.log"
if not exist "%LOG%" set "LOG=%LOCALAPPDATA%\Microsoft\DeviceSync\logs\status.log"
echo.
echo ============================================
echo Live status (n^>0 means players found)
echo log: %LOG%
echo Press Ctrl+C to stop watching.
echo ============================================
:watch
timeout /t 2 /nobreak >nul
if exist "%LOG%" (
  powershell -NoProfile -Command "$l=Get-Content -LiteralPath '%LOG%' -Tail 1 -ErrorAction SilentlyContinue; if($l){ $l }"
)
goto :watch
