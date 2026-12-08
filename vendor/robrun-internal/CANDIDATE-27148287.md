# ROB RUN 27148287 — experimental runtime

This is a test build for the installed Steam build `27148287`, not a
confirmed-stable ESP release. Run only the files in the
`newgg\candidate-27148287` subdirectory; the files directly under `newgg`
are for the old build.

1. Close ROB RUN and any previous injector instance; restart the game.
2. In `candidate-27148287`, run `RR-Injector.exe --check` to check DLL
   structure, then run
   `RR-Injector.exe --check-build "D:\SteamLibrary\steamapps\common\Rob Run\GameAssembly.dll"`
   to confirm the target build (expected exit code 0). Neither check injects.
3. If you decide to test injection, run `RR-Injector.exe` from this directory
   while `ROB RUN.exe` is running. This path may load the bundled driver and
   install the DLL's Present hook. Do not inject twice into one game process.
4. Try ESP only at first. If the game crashes, stop testing, restart it
   without the injector, and provide the latest
   `%LOCALAPPDATA%\RobRunInternal\rr_internal.log` plus approximate time.

The supplied SDK dump lacks binary provenance. Some managed method RVAs were
matched to executable file bytes, but full runtime object layouts and all
optional feature call sites were not validated. The scene camera hook and
silent input call-site hook remain disabled; other optional feature paths
may still use old native/Unity RVAs. A successful `--check` or
`--check-build` does not prove injection or ESP stability.

Source analysis: `OFFSETS-27148287-candidates.md` in the project.
