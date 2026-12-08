@echo off
cd /d "%~dp0"
echo === mapping driver === > map_after2.txt
kd2.exe kernel-mode.sys >> map_after2.txt 2>&1
echo === write test === >> map_after2.txt
RobRunPort.exe --writetest --no-pause >> map_after2.txt 2>&1
type map_after2.txt
pause
