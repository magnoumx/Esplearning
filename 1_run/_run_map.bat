@echo off
cd /d C:\podkladka\podkladka\1_run
nxmap_v2.exe kernel-mode.sys > nxmap_v2.log 2>&1
type nxmap_v2.log
