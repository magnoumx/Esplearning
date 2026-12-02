# AI BUILD COMMAND — Nexus full feature parity, real offsets, real game proof

You are the senior reverse-engineering / C++ / C#-IL2CPP / WebView2 engineer for
`https://github.com/magnoumx/Esplearning`. Execute the work, do not just plan it.
Create a branch from the latest `main`, preserve all unmerged PRs/worktrees, and
implement the complete feature set below. Every claim needs runnable evidence. A
checkbox, a build or a synthetic demo is not proof of a live feature.

## Start state and safety

1. Fetch `main`, PR #6 and PR #7; inspect `AGENTS.md`, `MASTER_PLAN.md`,
   `PROJECT_STATUS.md`, `FEATURE_MATRIX.md`, `docs/QA/*`, `docs/PLAN_FEATURE_EXPANSION.md`.
2. Base the work on the newest `main` plus the useful parts of PR #7
   (`feat/feature-roadmap`, commit `fb606fa`); do not discard local/user changes.
3. Work only on developer-owned software, approved fixtures or the owned UE arena.
   Use the existing driver/mapper exactly as shipped. Do not add stealth, process
   hiding, mapper changes or anti-cheat bypass. EAC notes in
   `docs/QA/GAME_DUMP_2026-12-02.md` are context, not a request to evade EAC.
4. If the game updated, dump it again. Never invent offsets.
   - Metadata-v39 dumper: `C:\Users\hgjk\VantaLab\dumper\v39\bin\Release\net8.0\Il2CppDumper.exe`
   - Inputs: installed `GameAssembly.dll` and `global-metadata.dat`
   - Output: a dated folder under `C:\Users\hgjk\VantaLab\dump_<date>`
   - Record SHA-256 of both inputs, tool version, exact command and timestamp.
   - Update `offsets/robrun_offsets.json`, `*_sdk_offsets.h`, `FIELD_SPEC` and
     `tools/check_offsets.py`; run `check_offsets.py --dump` and keep the log.
   - Verify every offset against a live owned-game session or mark it `BLOCKED`.
5. Do not run the driver/mapper/loader elevated or change Windows security
   settings without explicit approval. The existing driver may be EAC-detected;
   document that, do not attempt to fix detection.

## Engineering rules

- One phase, at most two tightly related tasks per run. Build only after the
  batch of edits; run the relevant test after the last edit.
- Prefer modular code: `rr_automation`, `rr_inventory`, `rr_routes`, `rr_base_scan`,
  `rr_cosmetics`, `rr_aim_warning`; keep game reads/actions behind small APIs.
- Inventory/world actions serialise through one action queue: one action at a time,
  wait for the game's validation/ack or timeout, never parallel writes.
- Risky features default off. Always-on invariants have no optional switch.
- Every visible setting must be implemented, persisted and tested. No dead controls.
- No fake success, fabricated offsets, guessed price tables or synthetic-only claims.
  Unknown data → `BLOCKED`, with the exact missing dump/read.
- Preserve the Classic visual identity: logo, green tokens, Chakra Petch/Barlow,
  compact proportions, 600×840 window behavior. Do not redesign into a SaaS dashboard.
- Commit only your work; use eval `commit`/`commit.draft`, not `git add -A`.

## Menu and structure improvements

Target six top-level workspaces with compact horizontal sub-tabs (not a flat wall):

`Combat` · `Players` · `World` · `Automation` · `Cosmetics` · `System`

- Combat: Aim, Silent Aim, Triggerbot, Recoil, Exploit/No Flash, Aim Warning.
- Players: ESP, labels, chams, hitboxes, custom ESP layout.
- World: Loot, cargo, vehicles, radar/map, base scan, money.
- Automation: Auto loot/sell, Inventory Manager, Harvest, Routes.
- Cosmetics: outfits/body, masks/bags/keychains, weapons, vehicles, custom models.
- System: Settings, keybinds, profiles, diagnostics, stream proof, English text.

Requirements:
- Compact header/footer, no duplicated status text, no oversized cards or filler.
- Searchable preferences and collapsible **Advanced** groups; only supported controls.
- Live preview (owned sample character / vehicle) with draggable labels and snap guides;
  reuse `ui/hud-editor/index.html` tokens and state format; integrate its layout profile.
- Consistent switches, numeric sliders, colour wells, tooltips, toasts, status pills.
- Top tabs and sub-tabs must fit at 600, 420 and 400 CSS px (150% DPI) without clipping.
- Remove UI toggles only for true always-on invariants after documenting why (see below).
- Add **Stream Proof** using `SetWindowDisplayAffinity` (`WDA_EXCLUDEFROMCAPTURE`,
  fallback `WDA_MONITOR`) on the overlay/menu host; verify with a real screen capture.
  This is display affinity, not an anti-cheat bypass.

### Always-on settings decision

Inventory ordinary app/appearance and game settings first. For each: Essential system
invariant, user preference, advanced preference, duplicate, unsupported, requires
verification. Only make a feature unconditional when disabling it is meaningless or
breaks correctness (e.g. validation, config persistence, licence/status plumbing, base
render path). Remove its switch and from the schema/menu only after documenting it;
never remove a user preference just because it is enabled by default.

## Canonical feature backlog (deduplicated)

Implement every item; status is not a promise:

**Combat**
1. Aim assist: hold key, FOV, smoothing, signal calibration, max distance, sticky target,
   closest/head preference, multipoint + scale, weapon-aware range/bone priority.
2. Direct 3D aim via PlayerRotationInputModel (6B path).
3. Silent aim: own bind, redirect/hit chance, FOV/radius, head-only, prediction, target
   indicator, server-camera refinement, uses shared target filters.
4. Triggerbot: radius, delay, hit chance, auto-fire on same valid target, 40 ms
   missing-frame tolerance, only-aimlock option, per-target visibility, release on target
   change/loss.
5. Recoil family: 2D RCS, separate X/Y reduction, no spread, auto-pistol interval; risky.
6. No camera/optic shake.
7. Aim warning when another player is actually aiming at us (hysteresis; no false local
   camera positives).
8. No Flash under Exploit: block local VFX lookup once, no repeated state clearing.

**Visuals / Players**
9. Per-role ESP profiles (police/robbers/civilians/party/clan/friends), class colours,
   2D boxes, skeletons, 3D sphere/capsule hitboxes, off-screen arrows, snaplines,
   corpse/death markers, labels (name/role/clan/distance/weapon/armour/crouch/knockout),
   8-way outlined crisp font, tracers, chams, visibility-aware chams.
10. Custom player ESP layout: individual label toggles, drag positions, undo/reset,
    profiles; renderer consumes the saved layout.
11. Vehicle markers/occupants, police-vehicle and per-model filters, full-map layer,
    local vehicle suppression.
12. Loot/world: loose items, nodes, containers (empty/full, hide empty), doors, dropped
    and vehicle loot, cargo ESP by name/icon with filters/size, rarity filters, money
    tables/buyers (dirty/clean cash), plot panel.
13. Radar: range, role/clan/friend colours, hollow knocked dots, world markers,
    off-screen styles/colours.
14. Base scan ≤250 m: plot owner public ID, plants on grow tables, observable cargo,
    exact item ID/variant, rarity, known exchange-coin reward and sum. Hidden container
    inventories excluded; explicitly label the sum as observable, not total base value.

**Automation / inventory**
15. Auto loot from opened containers and auto sell at buyers. Category/item filters,
    minimum price, interval, priority by highest known sell value. Separate skip switches
    for own base, party bases, own vehicles, party vehicles (base skips default on,
    vehicle skips optional). Use the game validation path.
16. Inventory Manager (opt-in): equip higher-rarity weapons/healing/plates, organise
    useful items before sale items, replace cheaper eligible loot when full. Sorting and
    replacement off by default; wait for previous action to clear.
17. Auto harvest: one E press every 10 s only when game focused, menu closed, freecam off.
18. Routes: record movement/interactions, save/load multiple routes, select/play,
    optional repeat and wait-for-ready checks for only the growing tables in that route.

**Cosmetics / models**
19. Local cosmetic gallery for clothing/body, masks, bags, keychains, weapons and
    compatible vehicles; skin changer.
20. Custom character/vehicle models from OBJ or GLB; OBJ static, humanoid GLB follows
    pose, vehicle GLB clips loop; separate scale/rotation/height; report setup failure
    stage; use driven vehicle renderers.
21. Instant reveal/search and optional Tung Tung model.

**Systems / fixes**
22. Police slot HUD reads active + non-spawned rosters for occupied/available count.
23. Seated prediction uses vehicle position; occupant skeletons use newest pose without
    an extra smoothing delay.
24. Aim reads replicated dead flag (including police), excludes dead/arrested targets.
25. Visibility: vehicle glass profiles and terrain Hole surface type so tunnel openings
    are not solid heightfield triangles; Longhorn Van rear panels opaque.
26. Calibration learned locally and restored next launch; saving off the UI thread.
27. Skip party team fixed; companion menus in English; no duplicated settings/status.
28. Triggerbot/visibility fixes above, stream proof, strong/clean toggles.

## Execution order and gates

- **F0 Data/provenance:** updated dump, offset validation, game version/hashes,
  world/inventory/action chains. Gate: `check_offsets` OK and every read/action API has a
  named source offset + live/blocked evidence.
- **F1 Automation core:** action queue + auto loot/sell + inventory manager. Gate:
  serialised action log, in-game owned-fixture proof, no parallel actions, filters/skips.
- **F2 Routes/base:** recorder/player, repeat/wait-ready, base scan/value. Gate: real route
  replay and base summary in game.
- **F3 Combat:** silent/direct aim, trigger tolerance/aimlock, recoil family, warning,
  No Flash. Gate: controlled target/aim-state tests and live proof.
- **F4 Cosmetics:** gallery, OBJ/GLB loader, skins. Gate: owned assets load/render and
  failure stages are reported.
- **F5 Menu/UI:** six workspaces, preview, search/collapsible advanced, stream proof,
  always-on cleanup. Gate: 100/125/150 DPI, 420/600/980 layouts, focus, persistence.
- **F6 QA/release:** full matrix, regression, V1 fallback, performance. Gate: no `VERIFIED`
  without runtime evidence; PR reviewed, not auto-merged.

## Required evidence

For each feature record: branch/commit, files, exact build command/exit code, offline
tests, host/in-game test, screenshots/video, log path, and status
(`VERIFIED_AUTHORIZED_LIVE`, `VERIFIED_INTEGRATION`, `PARTIAL`, `BLOCKED`).
Minimum commands:
```
cd 2_src_port && cmd /c build_port.bat
scene_test.exe --ui-test
scene_test.exe --proj-suite
RobRunPort.exe --selftest --nohide --no-pause
powershell -File tools\verify_render.ps1
python tools/check_offsets.py --dump <new dump>
```
Also run the real WebView2 host at 600×840 and 100/125/150% DPI, test Save/Load,
appearance persistence, focused/unfocused automation, and a real owned-game session.

## Final report format

`PHASE | TASK | FILES | BUILD | TESTS+EVIDENCE | LIVE STATUS | VERIFIED/BLOCKED | NEXT ≤2`

Include the final commit SHA, evidence paths, confirmed fixes, remaining problems,
performance impact, stream-proof capture result, and rollback. Do not merge without an
explicit owner command.
