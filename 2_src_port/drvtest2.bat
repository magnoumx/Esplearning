@echo off
set RR_DEV=\Device\Qn7Svc
"C:\podkladka\podkladka\2_src_port\RobRunPort.exe" --drvcheck
echo EXIT=%ERRORLEVEL%
