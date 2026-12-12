@echo off
sc create GioSvc type=kernel binPath="\??\C:\podkladka\podkladka\1_run\GDrv3.sys" >nul 2>&1
sc start GioSvc
