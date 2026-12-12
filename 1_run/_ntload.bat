@echo off
cd /d C:\podkladka\podkladka\1_run
python _ntload.py > _ntload.log 2>&1
type _ntload.log
