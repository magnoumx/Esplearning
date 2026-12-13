@echo off
setlocal
rem Build the offline renderer harness (Phase 1).
rem
rem Links the real renderer and the real scene library, so what it measures is
rem what the overlay draws. No game, no driver, no WebView.
rem
rem Output: scene_test.exe in this folder.
cd /d "%~dp0"
python ..\tools\gen_config_keys.py menu_bridge.h config_keys.h >nul || goto fail

set "VS="
for %%P in (
    "C:\Program Files\Microsoft Visual Studio\18\Community"
    "C:\Program Files\Microsoft Visual Studio\18\Professional"
    "C:\Program Files\Microsoft Visual Studio\2022\Community"
    "C:\Program Files\Microsoft Visual Studio\2022\Professional"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
) do if not defined VS if exist "%%~P\VC\Auxiliary\Build\vcvars64.bat" set "VS=%%~P"
if not defined VS (
    echo [ERROR] vcvars64.bat not found - edit the VS detection above.
    pause
    exit /b 1
)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 ( echo VCVARS_FAIL & exit /b 1 )

set "CFLAGS=/nologo /O2 /W3 /MT /std:c++17 /D_CRT_SECURE_NO_WARNINGS /EHsc /I."
set "LIBS=d2d1.lib dxguid.lib d3d11.lib dxgi.lib dcomp.lib dwrite.lib windowscodecs.lib user32.lib gdi32.lib ole32.lib shell32.lib advapi32.lib"

echo [1/2] compile
cl %CFLAGS% /c scene_test.c /Fo:scene_test.obj || goto fail
cl %CFLAGS% /c rr_scene.c   /Fo:rr_scene_test.obj || goto fail
cl %CFLAGS% /c rr_replay.c  /Fo:rr_replay_test.obj || goto fail
cl %CFLAGS% /c rr_frame.c   /Fo:rr_frame_test.obj || goto fail
cl %CFLAGS% /c rr_render.c  /Fo:rr_render_test.obj || goto fail
cl %CFLAGS% /c rr_draw.c    /Fo:rr_draw_test.obj || goto fail
cl %CFLAGS% /c render\rr_skin.c /Fo:rr_skin_test.obj || goto fail
cl %CFLAGS% /c render\rr_radar.c /Fo:rr_radar_test.obj || goto fail
cl %CFLAGS% /c render\rr_vehicles.c /Fo:rr_vehicles_test.obj || goto fail
cl %CFLAGS% /c render\rr_loot.c /Fo:rr_loot_test.obj || goto fail
cl %CFLAGS% /c render\rr_world_card.c /Fo:rr_world_card_test.obj || goto fail

cl %CFLAGS% /c render\rr_boxes.c /Fo:rr_boxes_test.obj || goto fail

cl %CFLAGS% /c render\rr_plates.c /Fo:rr_plates_test.obj || goto fail
cl %CFLAGS% /c render\rr_oof.c /Fo:rr_oof_test.obj || goto fail
cl %CFLAGS% /c render\rr_test_config.c /Fo:rr_test_config_test.obj || goto fail
cl %CFLAGS% /c rr_icons.c   /Fo:rr_icons_test.obj || goto fail

cl %CFLAGS% /c rr_icon_pack.c /Fo:rr_icon_pack_test.obj || goto fail
cl %CFLAGS% /c rr_paths.c   /Fo:rr_paths_test.obj || goto fail
cl %CFLAGS% /c rr_auth.c    /Fo:rr_auth_test.obj || goto fail
cl %CFLAGS% /c rr_aim.c     /Fo:rr_aim_test.obj || goto fail

cl %CFLAGS% /c rr_friends.c /Fo:rr_friends_test.obj || goto fail
cl %CFLAGS% /c gpu.cpp      /Fo:gpu_test.obj || goto fail
cl %CFLAGS% /c rr_esp_stub.c /Fo:rr_esp_stub.obj || goto fail

cl %CFLAGS% /c config_table.c /Fo:config_table_test.obj || goto fail
if errorlevel 1 goto fail

echo [2/2] link
cl %CFLAGS% scene_test.obj rr_scene_test.obj rr_replay_test.obj rr_frame_test.obj rr_render_test.obj rr_draw_test.obj rr_skin_test.obj rr_radar_test.obj rr_vehicles_test.obj rr_loot_test.obj rr_world_card_test.obj rr_boxes_test.obj rr_plates_test.obj rr_oof_test.obj rr_test_config_test.obj config_table_test.obj ^
   rr_icons_test.obj rr_icon_pack_test.obj rr_paths_test.obj rr_aim_test.obj rr_friends_test.obj ^
   gpu_test.obj rr_esp_stub.obj /Fe:scene_test.exe /link /SUBSYSTEM:CONSOLE %LIBS% || goto fail

del /q *_test.obj scene_test.obj 2>nul
echo BUILD_OK  -  scene_test.exe
exit /b 0

:fail
echo BUILD_FAIL
exit /b 1
