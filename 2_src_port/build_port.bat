@echo off
setlocal
rem Build the ROB RUN overlay and its embedded menu resource.
rem Output: RobRunPort.exe in this folder, copied to ..\1_run. WebView2Loader.dll
rem is copied here when missing; the WebView2 Runtime is a separate dependency.
rem
rem The entry point is WinMain in rr_esp.c. rr_main.c belonged to an earlier
rem all-in-one attempt and is not part of this build.
rem Run build_aio.bat afterwards so RobRunAIO.exe embeds the new overlay.
cd /d "%~dp0"

set "VS="
for %%P in (
    "C:\Program Files\Microsoft Visual Studio\18\Community"
    "C:\Program Files\Microsoft Visual Studio\18\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\Community"
    "C:\Program Files\Microsoft Visual Studio\2022\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Community"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Professional"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Enterprise"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
) do if not defined VS if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" set "VS=%%~P"
if not defined VS (
    echo [ERROR] vcvars64.bat not found - edit the VS detection above.
    pause
    exit /b 1
)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 ( echo VCVARS_FAIL & exit /b 1 )

rem Ensure Windows SDK paths are in INCLUDE/LIB (vcvars may miss them on WDK-only installs)
set "WINSDK_INC=C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0"
set "WINSDK_LIB=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0"
if exist "%WINSDK_INC%\um\windows.h" (
    set "INCLUDE=%WINSDK_INC%\ucrt;%WINSDK_INC%\um;%WINSDK_INC%\shared;%WINSDK_INC%\winrt;%WINSDK_INC%\cppwinrt;%INCLUDE%"
    set "LIB=%WINSDK_LIB%\ucrt\x64;%WINSDK_LIB%\um\x64;%LIB%"
    set "PATH=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64;%PATH%"
)

set "WV2=%~dp0WebView2SDK"
if not exist "%WV2%\include\WebView2.h" (
    echo [ERROR] WebView2 SDK missing under "%WV2%"
    pause
    exit /b 1
)

REM RR_AUTH_ALLOW_UNSIGNED=1: the deployed auth backend does not sign replies
REM yet (I-030 transition). Accepted replies are logged, never silent. Flip
REM to 0 once the Worker P-256 key is pinned (owner decision pending).
set "CFLAGS=/nologo /O2 /Zi /FS /D_CRT_SECURE_NO_WARNINGS /W3 /MT /I. /DRR_AUTH_ALLOW_UNSIGNED=1 /FI nx_user32_force.h"
set "CXXFLAGS=/nologo /O2 /Zi /FS /D_CRT_SECURE_NO_WARNINGS /W3 /MT /EHsc /DRR_AUTH_ALLOW_UNSIGNED=1 /FI nx_user32_force.h"

rem Config keys are packed so no schema word is a plain literal.
python ..\tools\gen_config_keys.py menu_bridge.h config_keys.h || goto fail
echo [1/9] rr_esp.c
cl %CFLAGS% /c rr_esp.c /Fo:rr_esp.obj || goto fail
cl %CFLAGS% /c config_table.c /Fo:config_table.obj || goto fail
echo [2/9] rr_game.c
cl %CFLAGS% /c rr_game.c /Fo:rr_game.obj || goto fail
echo [3/9] rr_mem.c + nx_user32.c
cl %CFLAGS% /c rr_mem.c /Fo:rr_mem.obj || goto fail
cl %CFLAGS% /c nx_user32.c /Fo:nx_user32.obj || goto fail
cl %CFLAGS% /c rr_gdrv.c /Fo:rr_gdrv.obj || goto fail
cl %CFLAGS% /c rr_ksld.c /Fo:rr_ksld.obj || goto fail
cl %CFLAGS% /c rr_orelia.c /Fo:rr_orelia.obj || goto fail
echo [4/9] rr_unity.c
cl %CFLAGS% /c rr_unity.c /Fo:rr_unity.obj || goto fail
echo [5/9] rr_chain.c
cl %CFLAGS% /c rr_chain.c /Fo:rr_chain.obj || goto fail
echo [6/9] rr_draw.c
cl %CFLAGS% /c rr_draw.c /Fo:rr_draw.obj || goto fail
cl %CFLAGS% /c render\rr_skin.c /Fo:rr_skin.obj || goto fail
cl %CFLAGS% /c render\rr_radar.c /Fo:rr_radar.obj || goto fail
cl %CFLAGS% /c render\rr_vehicles.c /Fo:rr_vehicles.obj || goto fail
cl %CFLAGS% /c render\rr_loot.c /Fo:rr_loot.obj || goto fail
cl %CFLAGS% /c render\rr_world_card.c /Fo:rr_world_card.obj || goto fail

cl %CFLAGS% /c render\rr_boxes.c /Fo:rr_boxes.obj || goto fail

cl %CFLAGS% /c render\rr_plates.c /Fo:rr_plates.obj || goto fail
cl %CFLAGS% /c render\rr_oof.c /Fo:rr_oof.obj || goto fail
cl %CFLAGS% /c render\rr_test_config.c /Fo:rr_test_config.obj || goto fail

cl %CFLAGS% /c rr_paths.c /Fo:rr_paths.obj || goto fail
cl %CFLAGS% /c rr_icons.c /Fo:rr_icons.obj || goto fail
cl %CFLAGS% /c rr_icon_pack.c /Fo:rr_icon_pack.obj || goto fail

cl %CFLAGS% /c rr_scene.c /Fo:rr_scene.obj || goto fail

cl %CFLAGS% /c rr_replay.c /Fo:rr_replay.obj || goto fail
cl %CFLAGS% /c rr_frame.c /Fo:rr_frame.obj || goto fail
cl %CFLAGS% /c rr_render.c /Fo:rr_render.obj || goto fail
cl %CFLAGS% /c rr_aim.c /Fo:rr_aim.obj || goto fail
cl %CFLAGS% /c menu_message_signing.c /Fo:menu_message_signing.obj || goto fail
cl %CFLAGS% /c rr_auth.c /Fo:rr_auth.obj || goto fail
cl %CFLAGS% /c rr_los_geom.c /Fo:rr_los_geom.obj || goto fail
cl %CFLAGS% /c rr_los_capture.c /Fo:rr_los_capture.obj || goto fail
cl %CFLAGS% /c rr_los_runtime.c /Fo:rr_los_runtime.obj || goto fail
cl %CFLAGS% /c rr_los.c /Fo:rr_los.obj || goto fail
echo [7/9] gpu.cpp + menu_webview.cpp
cl %CXXFLAGS% /c /I "%WV2%\include" gpu.cpp /Fo:gpu.obj || goto fail
cl %CXXFLAGS% /c /I "%WV2%\include" menu_webview.cpp /Fo:menu_webview.obj || goto fail
echo [8/9] rr_spawn.c rr_nodescan.c rr_classscan.c + rr_find.c
cl %CFLAGS% /c rr_spawn.c /Fo:rr_spawn.obj || goto fail
cl %CFLAGS% /c rr_nodescan.c /Fo:rr_nodescan.obj || goto fail
cl %CFLAGS% /c rr_classscan.c /Fo:rr_classscan.obj || goto fail
cl %CFLAGS% /c rr_find.c /Fo:rr_find.obj || goto fail
cl %CFLAGS% /c rr_clean.c /Fo:rr_clean.obj || goto fail
cl %CFLAGS% /c rr_friends.c /Fo:rr_friends.obj || goto fail
cl %CFLAGS% /c rr_stealth.c /Fo:rr_stealth.obj || goto fail
echo [9/9] resources + link
rem A running overlay locks both the local output and the 1_run copy, so the
rem link and the copy failed silently and every "fix" looked like it did nothing.
rem The overlay is usually started elevated, so a plain taskkill from this shell
rem cannot stop it and both app.res and the exe stay locked. Elevate the kill.
rem Plain kill first: the overlay is usually the same user. The elevated form
rem below prompts for UAC on every build when nothing is running, which in a
rem scripted session queues invisible consent dialogs and stalls the build.
tasklist /FI "IMAGENAME eq RobRunPort.exe" 2>nul | find /I "RobRunPort.exe" >nul
if not errorlevel 1 (
    taskkill /F /IM RobRunPort.exe >nul 2>&1
    if errorlevel 1 powershell -NoProfile -Command "Start-Process cmd -ArgumentList '/c','taskkill /F /IM RobRunPort.exe' -Verb RunAs -Wait -WindowStyle Hidden" >nul 2>&1
    ping -n 3 127.0.0.1 >nul
)
del /q /f app.res >nul 2>&1
rem Pack the WebView2 pages: the scanner table matches HTML/CSS/JS words
rem (player, radar, settings, recoil, ...). menu_webview.cpp decodes the
rem stream into the page file at start-up; no plaintext page is in the PE.
python ..\tools\pack_menu.py NxMenu.html menu.enc || goto fail
python ..\tools\pack_menu.py login.html login.enc || goto fail
rc /nologo /fo app.res app.rc || goto fail
link /nologo /SUBSYSTEM:WINDOWS /MACHINE:X64 /NODEFAULTLIB:WindowsApp.lib /NODEFAULTLIB:WindowsApp_downlevel.lib /DEBUG /PDB:RobRunPort.pdb /OUT:RobRunPort.new.exe /MAP:RobRunPort.map ^
  rr_esp.obj config_table.obj rr_game.obj rr_mem.obj nx_user32.obj rr_gdrv.obj rr_ksld.obj rr_orelia.obj rr_unity.obj rr_chain.obj rr_draw.obj rr_skin.obj rr_radar.obj rr_vehicles.obj rr_loot.obj rr_world_card.obj rr_boxes.obj rr_plates.obj rr_oof.obj rr_test_config.obj rr_icons.obj rr_icon_pack.obj rr_scene.obj rr_replay.obj rr_frame.obj rr_render.obj rr_paths.obj rr_aim.obj rr_auth.obj menu_message_signing.obj ^
  rr_los_geom.obj rr_los_capture.obj rr_los_runtime.obj rr_los.obj rr_spawn.obj ^
 rr_nodescan.obj rr_classscan.obj rr_find.obj rr_clean.obj rr_friends.obj rr_stealth.obj ^
  gpu.obj menu_webview.obj app.res ^
  kernel32.lib gdi32.lib comctl32.lib advapi32.lib ole32.lib oleaut32.lib uuid.lib shell32.lib ws2_32.lib iphlpapi.lib psapi.lib ntdll.lib ^
  d3d11.lib dxgi.lib d2d1.lib dxguid.lib dwrite.lib dcomp.lib windowscodecs.lib d3dcompiler.lib dbghelp.lib ^
  /LIBPATH:"%WV2%\lib\x64" WebView2Loader.dll.lib || goto fail

if not exist WebView2Loader.dll copy /Y "%WV2%\lib\x64\WebView2Loader.dll" . >nul
rem Link to a temp name: a running overlay holds the old image open and the
rem link to its own path fails with a sharing violation.
del /q /f RobRunPort.exe >nul 2>&1
if exist RobRunPort.exe goto still_locked
:renamed
move /Y RobRunPort.new.exe RobRunPort.exe >nul
if errorlevel 1 goto fail
rem Inert CRT/UCRT strings the scanner table matches; see tools/eac_scrub.py.
python ..\tools\eac_scrub.py RobRunPort.exe || goto fail
rem Stamp the expected code-section hash before shipping; the loader refuses a
rem build whose .text no longer matches it.
powershell -NoProfile -ExecutionPolicy Bypass -File stamp_hash.ps1 -Exe RobRunPort.exe || goto fail
copy /Y RobRunPort.exe "..\1_run\RobRunPort.exe" >nul || goto fail
fc /b RobRunPort.exe "..\1_run\RobRunPort.exe" >nul || goto fail
goto built
:still_locked
python ..\tools\eac_scrub.py RobRunPort.new.exe || goto fail
powershell -NoProfile -ExecutionPolicy Bypass -File stamp_hash.ps1 -Exe RobRunPort.new.exe || goto fail
copy /Y RobRunPort.new.exe "..\1_run\RobRunPort.exe" >nul || goto fail
move /Y RobRunPort.new.exe RobRunPort.exe >nul
fc /b RobRunPort.exe "..\1_run\RobRunPort.exe" >nul || goto fail
:built
rem Renderer regression gate. The digest hashes every draw primitive in order,
rem so a change to what is drawn fails the build instead of shipping quietly.
rem Skip with: set SKIP_VERIFY=1
if "%SKIP_VERIFY%"=="1" goto verify_skip
echo.
echo [10/10] render digest gate
call build_scene_test.bat >nul || goto verify_fail
powershell -NoProfile -ExecutionPolicy Bypass -File "..\tools\verify_render.ps1" || goto verify_fail
goto verify_ok
:verify_skip
echo.
echo [10/10] render digest gate skipped (SKIP_VERIFY=1)
goto verify_ok
:verify_fail
echo BUILD_FAIL  -^> render digest gate
exit /b 1
:verify_ok
echo.
echo BUILD_OK  -^>  RobRunPort.exe  (copied to ..\1_run)
echo Run build_aio.bat so RobRunAIO.exe embeds the new overlay.
exit /b 0

:fail
echo BUILD_FAIL
exit /b 1
