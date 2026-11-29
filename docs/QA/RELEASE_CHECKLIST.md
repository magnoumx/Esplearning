# RELEASE CHECKLIST

| Step | Command | Expected | Done |
|---|---|---|---|
| Overlay build | `2_src_port\build_port.bat` | `BUILD_OK`, gate PASS | yes (5a50bcd) |
| Harness build | `2_src_port\build_scene_test.bat` | `BUILD_OK` | yes |
| Full gate | `powershell -File tools\verify_render.ps1` | 10 digests + 6 suites + 10 goldens | yes |
| Self-test | `RobRunPort.exe --selftest --nohide --no-pause` | exit 0, 39 PASS | yes |
| Loader build | `5_src_loader\build_loader.bat` | `BUILD_OK`, copies to dist | yes |
| Checksums | `dist\release\CHECKSUMS.sha256` | present, matches files | yes |
| Offsets | `python tools\check_offsets.py` | RESULT OK (4 allowlisted) | yes |
| Secrets | `docs/QA/SECRETS_SCAN.md` | none in tracked source | yes |
| Live test | — | **not performed** | no |
