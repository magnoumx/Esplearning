# Nexus loader — console, self-contained

One executable, one console window. It asks for the licence key, verifies it
against the cloud, makes sure the kernel transport is up, then starts the
overlay. In game: `F1` menu, `INSERT` overlay on/off, `END` quit.

Nothing ships beside it. `RobRunPort.exe`, `kd2.exe`, `driver.sys` and
`WebView2Loader.dll` are RC4 blobs in the executable's resources
(`pack_payload.exe` produces them at build time), unpacked into a hidden
`%TEMP%\nx######` folder, and deleted once the image is mapped. No payload
strings appear in the loader's own image.

## Flow

1. Banner, then `key` (or `--key=` / `Nexus.ini`).
2. `POST https://tickets.thenexus.cc/api/keyauth/client-verify` with the same
   product and HWID derivation the overlay uses, so both agree on the machine.
3. Kernel transport: skipped when the device or `SYSTEM\NxPort` is already
   present; otherwise `kd2` maps the embedded driver image.
4. Overlay started with `--no-loader --key=...` so the key is not asked twice.
5. Startup is confirmed before the prize copies are removed; then the console
   prints the keybinds and stays open.

The overlay is external (it reads the game's memory), so "injection" here means
it attaches and starts drawing; it waits for the game by itself, which is why a
not-yet-open game is a warning and not a refusal.

## Build

```bat
..\2_src_port\build_port.bat
build_loader.bat
```

`build_loader.bat` encrypts the current `..\1_run` payloads, links
`Nexus.exe`, and copies it to `..\1_run` and `..\dist\release`. Build the
overlay first, otherwise the embedded copy is stale.

## Notes

- The manifest requests `requireAdministrator`; the mapper cannot run otherwise.
- HVCI / Memory Integrity must be off or the transport will not map.
- The transport persists until reboot, so only the first launch in a boot maps.
