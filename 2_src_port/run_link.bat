@echo off
cd /d "C:\podkladka\podkladka\2_src_port"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
set "WINSDK_INC=C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0"
set "WINSDK_LIB=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0"
set "WINSDK_BIN=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64"
set "INCLUDE=%WINSDK_INC%\ucrt;%WINSDK_INC%\um;%WINSDK_INC%\shared;%WINSDK_INC%\winrt;%WINSDK_INC%\cppwinrt;%INCLUDE%"
set "LIB=%WINSDK_LIB%\ucrt\x64;%WINSDK_LIB%\um\x64;%LIB%"
set "PATH=%WINSDK_BIN%;%PATH%"
echo Testing rc.exe...
where rc.exe
rc /nologo /fo app.res app.rc
echo RC exit=%ERRORLEVEL%
set "WV2=C:\podkladka\podkladka\2_src_port\WebView2SDK"
link /nologo /SUBSYSTEM:WINDOWS /MACHINE:X64 /OUT:RobRunPort.new.exe /MAP:RobRunPort.map ^
  rr_esp.obj config_table.obj rr_game.obj rr_mem.obj rr_gdrv.obj rr_ksld.obj rr_orelia.obj rr_unity.obj rr_chain.obj rr_draw.obj rr_skin.obj rr_radar.obj rr_vehicles.obj rr_loot.obj rr_boxes.obj rr_plates.obj rr_oof.obj rr_test_config.obj rr_icons.obj rr_icon_pack.obj rr_scene.obj rr_replay.obj rr_frame.obj rr_render.obj rr_paths.obj rr_aim.obj rr_auth.obj menu_message_signing.obj ^
  rr_los_geom.obj rr_los_capture.obj rr_los_runtime.obj rr_los.obj rr_spawn.obj ^
 rr_nodescan.obj rr_classscan.obj rr_find.obj rr_clean.obj rr_friends.obj rr_stealth.obj ^
  gpu.obj menu_webview.obj app.res ^
  kernel32.lib user32.lib gdi32.lib comctl32.lib advapi32.lib ole32.lib oleaut32.lib uuid.lib shell32.lib ws2_32.lib iphlpapi.lib psapi.lib ntdll.lib ^
  d3d11.lib dxgi.lib d2d1.lib dwrite.lib dcomp.lib windowscodecs.lib d3dcompiler.lib dbghelp.lib ^
  /LIBPATH:"%WV2%\lib\x64" WebView2Loader.dll.lib
echo LINK exit=%ERRORLEVEL%
