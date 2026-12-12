@echo off
whoami /groups | findstr /i "S-1-16"
sc create RTCore64 type= kernel binPath= C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\RTCore64.sys
sc start RTCore64
sc query RTCore64
sc delete RTCore64
