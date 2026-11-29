@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /O2 /MT /EHsc /std:c++20 /D NDEBUG /D _CONSOLE /D UNICODE /D UNICODE ^
  kernel_mapper.cxx ^
  workspace\framework\mapper\mapper.cxx ^
  workspace\framework\portable_executable\portable_executable.cxx ^
  workspace\framework\util\util.cxx ^
  workspace\intel\service\service.cxx ^
  workspace\intel\driver\driver.cxx ^
  /Fe:build\kdmapper2_rtcore.exe ^
  /Fo:build\ ^
  /I. /Iworkspace /Idependencies ^
  /link /SUBSYSTEM:CONSOLE user32.lib ntdll.lib advapi32.lib
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
echo BUILD OK
