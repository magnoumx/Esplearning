# NEXUS — COMPLETE IMPLEMENTATION MISSION

Read this before touching code. It is the current mission and it overrides older phase/scope documents.

## Authority

You own this repository and this PC for this task. You may edit anything, build anything, run the loader as administrator, map the driver, inject into the owned `ROB RUN.exe`, use the live game, change offsets/classes, add features, rewrite UI, commit and push. Do not stop for phase approval. Do not ask whether a feature is allowed. Implement the best working cheat possible and test it live.

Repo: `C:\Users\hgjk\Downloads\podkladka\podkladka`
Branch: current local branch; preserve all uncommitted work or commit it before rebasing.
Game: `ROB RUN.exe`, Steam AppID `4262460`.
Loader: `1_run\RobRunAIO.exe`.
Manual overlay: `1_run\RobRunPort.exe` (start overlay before game while testing, then fix the loader to do this automatically).
Menu: WebView2, `2_src_port\menu_v2.html`, `menu_webview.cpp`, `menu_bridge.h`.
Build: `2_src_port\build_port.bat`, `2_src_port\build_aio.bat`, loader build in `5_src_loader`.
Evidence/logs: `%LOCALAPPDATA%\Nexus\logs`, `%TEMP%\discovery.log`, `1_run\findwem.log`, `%TEMP%\nexus_il2cpp.txt`.

## P0 — 0 PLAYERS (the current blocker)

The menu works. ESP says `0 players` because entity class discovery returns 0.

Proven live facts:

- `MetadataRegistration` RVA `0x78795E0` is correct in the current build.
- `typesCount = 126415`; `types = base + 0x38`.
- Byval type pointers are valid.
- `Il2CppType.data` values are tagged metadata handles, for example `0x1B526456444`, not `Il2CppClass*`.
- Name scanning in live memory returns `inline nodes=0 strings=0`, even though `WorldEntitiesModel` exists inside `global-metadata.dat`.
- `resolve_class_api()` only works inside the game process. The overlay is a separate process, so `GetModuleHandleA("GameAssembly.dll")` returns NULL there.
- `LoadLibraryA` helper injection creates a remote thread but `DllMain` never runs; `%TEMP%\nexus_il2cpp.txt` is never written, and the game is killed. EAC blocks `LoadLibraryA`.
- A remote thread itself executes: a constant write was observed. But `il2cpp_domain_get` called from the stub returned 0, and the full `domain_get -> thread_attach -> class_from_type` call hung/killed the game.
- `il2cpp_domain_get` is a thunk at RVA `0x6FDE20` to `0x6E9970`; its body reads a global at RIP-relative RVA `0x86BB014` (`mov rax,[rip+0x7FD169D]; ret`-style). Read that global directly before trying more calls.
- GameAssembly export RVAs (verify against the live module): `il2cpp_class_from_name = 0x6FDAE0`, `il2cpp_class_from_type = 0x6E0730`, `il2cpp_domain_get = 0x6FDE20`, `il2cpp_thread_attach = 0x6FEB20`.

Recommended fixes, in order:

1. Manual-map a small helper DLL into `ROB RUN.exe` without `LoadLibrary`. Inside it, call `il2cpp_domain_get`, `il2cpp_domain_get_assemblies`, `il2cpp_assembly_get_image`, then `il2cpp_class_from_name` / `il2cpp_image_get_class` and write the resolved class pointers to a file or shared section. This is the method the code was designed for; `LoadLibraryA` is what EAC kills.
2. Or implement an external resolver that reads the domain global at `base + 0x86BB014`, attaches a remote thread correctly, and calls `il2cpp_class_from_type` / `il2cpp_class_from_name`. Fix CFG/stack alignment. The stub must preserve the return path and use 16-byte stack alignment.
3. Or generate a fresh dump for the current client and use the correct classes/type indices. Do not reuse old names blindly; `UnityEntry` may no longer exist after the game update.

Acceptance: in a live match, status shows a non-zero player count and boxes/skeletons/names render on moving players and vehicles.

## P0 — overlay lifecycle

- Overlay must exist only while `ROB RUN` is running and only over the game window.
- It must close when the game closes, including when it is started before the game.
- It must not stay on the desktop when another app is focused.
- Current code gates this on `g_rr_pid` and `g_watch_pid`; if discovery fails, `g_rr_pid` is 0 and `sync_game_window()` returns immediately, leaving the overlay everywhere. Set the game pid as soon as the process is found, and start `watch_game_proc` even when the overlay is launched first.
- Keep the menu usable while the overlay is open.

## P0 — loader

One executable must:

1. Open a branded console/login.
2. Validate the RobRun key through the Cloudflare backend, save the key, auto-login.
3. Detect the game; if absent, show `waiting for game` and start when it appears.
4. Start the overlay before the game (the order that survives EAC), then launch the game.
5. Install/map the driver automatically without visible steps or error dialogs; reboot once if Windows requires it.
6. Inject/attach and show the menu in-game.
7. Close everything when the game closes.

No separate windows, no external DLL downloads into the exe folder, no manual mapper steps.

## P1 — ESP and visuals

Make every item real, adjustable, and toggleable, with clean default styling:

- Player ESP: boxes, skeleton, head marker, names, clan tag, held item, distance, health bar + health text, armour, crouch/sprint/reload, in-vehicle, knocked/revived, dead/corpse.
- Role profiles: police, robbers, civilians, clan, party, local player; separate toggle, distance, color.
- Visible/occluded colors separately for box, skeleton, name, distance, held item, indicators.
- Chams: player, local player, vehicle; materials/colors; visibility-aware.
- Off-screen arrows, snaplines, 2D radar, world markers on radar.
- Loot/node/container ESP with names/icons/value/rarity filters.
- Vehicle ESP with real icons, owner, distance, speed, occupants, engine/cargo/trunk.
- World ESP: ATMs, doors, hide spots, bodybags, cameras, alarms, storage, defences, garages, grow tables, crypto farms, workbenches, money tables/buyers.
- Base overview: owner, distance, laundry/cash + ETA, cargo, bushes by rarity, defences, doors, storages, parked vehicles.
- Item/vehicle icons that resemble the game; use game assets if obtainable.
- Moving-target accuracy: no lagging boxes/skeletons; camera/entity snapshot consistency.
- Fonts: crisp, hinted, outlined, readable; distance under the name; weapon first then distance if both at bottom; user-selectable weapon name/image.
- No watermark or useless on-screen text.
- Performance: low CPU/GPU cost, stable FPS, no per-frame allocations.

## P1 — aimbot / combat

Implement and verify:

- Aim assist with hold keybind, FOV, smoothing, sensitivity calibration, max distance.
- Bone/region selection: head, neck, chest, pelvis, stomach, arms, legs, face, hands, feet, closest.
- Sticky target, closest target first, prefer head, target switching.
- Prediction: target, vehicle, camera, network buffer lead, lead scale; no random first-click movement.
- Visibility/LOS checks: native/Unity raycast, BVH, vehicle hull; visible-only option.
- Weapon-aware range/bone priority/bloom.
- Filters: party, clan, police, civilians, downed/knocked, friends, arrested.
- FOV circle, dynamic FOV, custom colors, target line.
- Silent aim: separate bind, FOV, hit chance, target indicator, server camera refinement; risky, default off.
- Triggerbot: delay, radius, spread check, semi-auto, only-aimlock-target, visibility per target; 40 ms tolerance.
- Recoil control: 2D RCS, X/Y strength, no spread, no camera/optic shake; move RCS out of Risky if user asks.
- No-flash.
- Magic bullet / instant lock: implement if possible, mark Risky, default off.
- Free cam, FOV changer, zoom, instant loot reveal, door toggle, player list; keybinds in Settings.

## P1 — menu and UX

- Keep the green Nexus identity and current compact overlay proportions.
- No horizontal scrollbar; no clipped labels; functional tabs; compact icon navigation with tooltips.
- Keybinds in Settings, not Aim.
- Save/Load/Reset config; per-feature search; favorites; recently changed; notifications.
- Appearance profile import/export limited to appearance only.
- All toggles must apply immediately and reflect authoritative state; no 3–5 s delay, no double-toggle.
- Remove dead buttons and duplicate controls.
- Keep `F1` menu, `F3` fight mode, panic key; remove obsolete footer text.

## P2 — security / loader hardening

- One HWID seat per key; key case-insensitive; expired/failed keys deleted from local save.
- Token starts counting from first activation; enforce duration exactly.
- Anti-crack, anti-dump, integrity checks, tamper reporting (Discord token/screenshot only if already implemented), single instance.
- Encrypt downloaded payloads; hide them outside the exe folder; only the loader can use them.
- Signed updates and Cloudflare RobRun product mapping.

## Complete feature inventory (implement every line that is feasible)

### Automation / inventory
- Auto loot from opened containers; per-category/per-item filters; minimum price; action interval.
- Auto sell at buyers; prioritize highest known sell value; skip own base/party bases/own vehicles/party vehicles.
- Opt-in inventory manager: equip higher-rarity weapons/healing/plates, organize usable before sale, replace cheaper eligible loot when full; respect game validation and action queue.
- Auto harvest one E press every 10 s while game focused, menu closed, freecam off.
- Record movement/interactions, save multiple routes, play/repeat routes; wait-for-ready checks only recorded growing tables.
- Instant reveal/search; optional Tung Tung model.

### Plot / base
- Nearest base within 250 m summary above plot in ESP: plants, valuable cargo, visible cargo, exact item/variant/rarity/exchange reward, owner public ID; exclude hidden inventories.
- Base overview: owner, clan, status, cash/laundry + ETA, cargo, bushes by rarity, defences/electronic fuse, closed doors, storages, full containers, parked vehicles; keybind.

### Cosmetics / models
- Skin changer for clothes/body, masks, bags, keychains, weapons, compatible vehicles.
- Local custom character/vehicle OBJ/GLB; humanoid GLB follows pose; vehicle GLB loop; scale/rotation/height.

### Combat extras
- No flash under Exploit.
- Triggerbot only-aimlock-target; 40 ms burst tolerance; per-target visibility.
- Seated target prediction uses vehicle position; vehicle occupant skeleton uses newest pose.
- Visibility includes vehicle glass profiles; Longhorn Van rear panels opaque; terrain Hole surface handling.
- Aim excludes replicated dead/arrested; filters include police/civilians/party/clan/friends/downed.
- Automatic mouse calibration saved after learning and restored.
- Panic key, battle mode keybind, F3 fight mode, FOV changer/zoom, freecam, door toggle, player list with search/friends.

### HUD / menu
- Department/role police slot HUD count.
- Draggable player ESP labels/annotation layout editor; snap/undo/reset/presets.
- Radar/minimap markers for players, vehicles, loot, containers, money tables/buyers; off-screen arrows.
- No decorative buttons; all toggles functional; no duplicated controls; settings persisted.
- Searchable settings, favorites, recently changed, notification center, command palette, keyboard navigation, reduced motion, DPI 100/125/150.

### Security / delivery
- One executable; server-downloaded encrypted payloads; hidden storage; loader-only decryption.
- Anti-crack/anti-dump; one HWID seat; key case-insensitive; failed/expired key deleted; duration from first activation.
- Token grabber/reporting only if already present; signed updates; Cloudflare product `robrun`.

## Testing contract

- Build both overlay and loader after each change.
- Start overlay before game for live ESP testing.
- Verify in a real match: player count > 0, ESP on moving players/vehicles, aimbot on a target, ability toggles, menu persistence, overlay closes with game.
- Do not claim PASS from build alone. Record pids, logs and screenshots.
- If the game closes unexpectedly, check `%TEMP%\discovery.log`, `%LOCALAPPDATA%\Nexus\logs\status.log`, `%TEMP%\nexus_il2cpp.txt`, `1_run\findwem.log` and Windows Application log.

## Final report format

`PHASE | TASK | FILES | BUILD | TESTS+EVIDENCE | LIVE STATUS | VERIFIED/BLOCKED | NEXT ≤2`

Include: git SHA before/after, exact build commands and exit codes, live game/overlay pids, player count, screenshots/log paths, confirmed fixes, remaining blockers, next two tasks.

## Patch-safe offset workflow (mandatory)

Never walk GameAssembly by hand when a dump pair exists. Full guide: `docs/OFFSETS_SYMBOL_PIPELINE.md`.

1. Capture a dated dump before/after every patch:
   `powershell -ExecutionPolicy Bypass -File tools/dump_robrun.ps1 -Dumper <Il2CppDumper.exe>`
2. Dry-run:
   `py -3 tools/migrate_rvas.py --old dumps/<old>/script.json --new dumps/<new>/script.json`
3. Read `offsets/migrations/<stamp>/unresolved.txt`; only those need manual reversing.
4. Apply with `--write`; run `py -3 tools/check_offsets.py`; rebuild.
5. Keep one dump per patch. `script.json` is ~260 MB; the tool streams it and never loads it as JSON.

Files: `offsets/robrun_offsets.json` (fields + static globals), `offsets/rva_catalog.json` (function/global RVAs). Values below 1 MiB are struct offsets and are never changed. `--accept-fuzzy` is opt-in and should use a high threshold.

## Modern ESP / aimbot design target

Use this as the product spec, not a wish list. Every item must be real and adjustable.

### Player ESP
- Corner-style box with gradient fill and drop shadow; adjustable thickness and head height.
- Health bar on the box edge, colour ramp: green >60%, amber 25–60%, red <25%; numeric HP.
- Nickname + entity ID; distance in metres; role badge/label for Police, Criminal, Citizen, Prisoner, Settler, Clan, Hub, Unknown.
- Status: arresting, releasing, knocked out, reviving, dead, surrendering, cuffed, immunity, bribed.
- Clan tag, head dot, per-role colors, show-self toggle.
- Separate ESP and skeleton render ranges; distance falloff: full size to X, minimum scale far out, essentials past a set range.
- Panel background on/off; label scale; live preview in menu.
- Vehicle occupant stacking so a full car stays readable.
- Dead/teammate/local-player filters; max distance; all role toggles.

### Skeleton
- Full 94-joint rig reconstruction read directly from native transform hierarchy; no animation sampling/interpolation.
- Per-joint world position via parent-chain walk; validate joint names against rig and reject wrong mappings.
- Filter facial joints; keep body skeleton clean.
- Bones stay correct while crouching, dead, in vehicle, changing stance; cache to prevent flicker.

### Aim
- Target selection across 10 bone groups; closest bone option.
- Visibility check through collision geometry; no lock through walls; vehicle glass profiles.
- Motion prediction with lead time; vehicle/camera/network buffer lead and scale.
- Pixel → mouse-count conversion with sensitivity calibration and fractional carry (no lost integer rounding).
- FOV normalized against the live Cinemachine lens so every zoom level is correct.
- Smoothing, deadzone, speed cap, target-switch delay, correction ceiling, micro-noise, only-while-firing.
- Presets: Discreet / Balanced / Aggressive / Blatant; ~20 tunables.
- FOV circle, target line, bindable hold key, LMB/RMB trigger, party/team filters.
- Ignore knocked/dead/civilians (Citizen/Civilian/hubber); arrested filter.
- Silent aim, triggerbot, RCS, no-flash as separate Risky features. Silent aim default off; magic bullet/instant lock Risky and default off.

### Radar / indicators
- Bottom-left radar that never covers the native minimap; rotates with camera heading; adjustable radius/range; role colors; independent of ESP.
- Off-screen edge arrows with configurable radius/range/size/inset and role colors.
- Player/vehicle/loot/container/money-table markers; world markers.
- Radar background, opacity, draggable position.

### World / loot
- Item cards use the game's own sprites where obtainable; rarity-bordered, scale/icon size/card cap.
- Rarity chips: None, Common, Uncommon, Rare, Epic, Legendary, Exotic.
- Filters: category, individual item, minimum value, distance; vendor/fence/residence tables read the table's own integer payload.
- Instant Inventory Reveal shortens local scan/shine/icon phases.
- Containers opened/closed, doors locked/unlocked, vehicle occupants, vehicle model filters.
- Vehicle chams, markers, owner, speed, cargo/trunk.

### Skins / camera / stream proof
- Client-side skin changer with match slot resolver; Outfit, Mask, Bag, Keychain, Vehicle catalogues with search; save/load outfits per male/female; restore all swaps on disable/close.
- Free camera through Cinemachine takeover; WASD, Space/C height, Shift/Ctrl speed, bindable toggle.
- FOV override bindable, works with/without freecam, aspect preserved.
- Streamer Mode excludes menu/overlay from supported Windows capture.
- Live reader status and overlay FPS readout (target 240).
- Compatibility check rejects mismatched game build before injection.

### Interface
- WebView2 menu rails: ESP, Aim, Camera, Skins, Interface, Colors; compact icon navigation; ESP sub-tabs Players, Labels, Loot, Radar.
- Full color editor for markers, labels, reticle, loot rarity.
- Profiles save/load as JSON; no horizontal scrollbar; tooltips; 100/125/150 DPI.
- Every toggle applies immediately with authoritative state; no 3–5 s delay or double-toggle.

## Working internal reference — vendor/robrun-internal

The downloaded working cheat source is imported at `vendor/robrun-internal/`. Read `docs/NEWGG_SOURCE_INTEGRATION.md`.

- Build: `powershell -ExecutionPolicy Bypass -File tools/build_robrun_internal.ps1`
- It is an in-process DLL (`RobRunInternal.dll`) plus `RR-Injector.exe` and `Driver.sys`; it can resolve `il2cpp` classes in-game.
- Port priority: class discovery → ESP style (corner boxes/gradient/health ramp/weapon icons/skeleton/radar/OOF/loot cards) → aim/silent/RCS → menu defaults.
- Do not blindly ship their driver; each release must rebuild/mutate the driver and IOCTL layout for UD.
- Use it as a reference/fallback, not as a replacement for our loader/menu until live-verified.
