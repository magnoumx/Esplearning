@echo off
rem verify_live.bat - Quick verification checklist for the live game.
rem Run this AFTER launching ROB RUN and starting the overlay.
rem
rem Expected results after the Phase 0 fixes:
rem   1. Overlay should appear over the game window within 2s
rem   2. Player count should show non-zero within 10s (was 2+ minutes)
rem   3. ESP boxes/names/skeleton visible on other players
rem   4. Overlay hides when you alt-tab away from the game
rem   5. Overlay closes when the game closes
rem
rem Steps:
rem   1. Launch ROB RUN via Steam
rem   2. Start the overlay: 1_run\RobRunPort.exe
rem   3. Join a match
rem   4. Check the following:

echo.
echo ============================================
echo   NEXUS V2 LIVE VERIFICATION CHECKLIST
echo ============================================
echo.
echo   Game: ROB RUN.exe (Steam 4262460)
echo   Overlay: 1_run\RobRunPort.exe
echo.
echo   [ ] Overlay appears over game window
echo   [ ] "THE NEXUS" RGB badge visible top-left
echo   [ ] Player count pill shows N PLAYERS (N ^> 0)
echo   [ ] ESP boxes visible on other players
echo   [ ] Health bars visible (enable in F1 menu)
echo   [ ] Skeleton lines visible (enable in F1 menu)
echo   [ ] Loot labels show rarity colors
echo   [ ] Radar shows contacts in bottom-left
echo   [ ] Alt-tab hides overlay
echo   [ ] Closing game closes overlay
echo.
echo   Log files to check on failure:
echo     %%TEMP%%\discovery.log
echo     %%LOCALAPPDATA%%\Nexus\logs\status.log
echo     %%LOCALAPPDATA%%\Nexus\logs\auth.log
echo.
echo   Key discovery.log lines:
echo     "world_by_name w=0xXXX" = world found (good)
echo     "world_sweep done none" = sweep failed (expected 1-2 times)
echo     "instscan kc=0xXXX w=0xXXX" = heap fallback active (good)
echo     "cache_world used=N" = N players in roster
echo.
pause
