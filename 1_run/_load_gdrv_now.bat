@echo off
sc stop GioSvc >nul 2>&1
sc delete GioSvc >nul 2>&1
timeout /t 1 /nobreak >nul
sc create GioSvc type=kernel binPath="C:\podkladka\podkladka\1_run\GDrv3.sys"
sc start GioSvc
sc query GioSvc | findstr STATE
