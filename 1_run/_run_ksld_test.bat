@echo off
cd /d "C:\podkladka\podkladka\1_run"

rem First ensure any previous service is cleaned
sc stop KslDTest >nul 2>&1
sc delete KslDTest >nul 2>&1
timeout /t 1 /nobreak >nul

rem Create service with absolute path
sc create KslDTest type=kernel binPath="C:\podkladka\podkladka\1_run\KslD_working.sys" >nul 2>&1
sc start KslDTest
if %errorlevel% neq 0 (
    echo StartService failed: %errorlevel%
    sc query KslDTest
    sc delete KslDTest >nul 2>&1
    pause
    exit /b 1
)

echo Driver loaded, testing device...
timeout /t 1 /nobreak >nul

rem Now run the test (device should be open)
_test_ksld.exe

rem Cleanup
sc stop KslDTest >nul 2>&1
sc delete KslDTest >nul 2>&1
