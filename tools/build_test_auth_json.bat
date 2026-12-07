@echo off
rem Build + run the APP-008 auth JSON regression harness.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1
cl /nologo /W3 /MT /D_CRT_SECURE_NO_WARNINGS /DRR_AUTH_ALLOW_UNSIGNED=1 /I 2_src_port tools\test_auth_json.c 2_src_port\rr_paths.c /Fe:tools\test_auth_json.exe /link shell32.lib
if errorlevel 1 exit /b 2
tools\test_auth_json.exe
exit /b %ERRORLEVEL%
