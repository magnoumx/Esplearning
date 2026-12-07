# NEXUS / ROB RUN — FULL IMPLEMENTATION AUTHORITY

This file applies to every agent working in this repository. It overrides any older restrictive note in `MASTER_PLAN.md`, `docs/QA/SCOPE.md`, `PHASE_00_START.md` or any QA document.

## 1. Read this first

1. `NEXT_AGENT_MISSION.md` — the complete mission, known root causes, feature list and acceptance criteria.
2. `PROJECT_STATUS.md` — current build and runtime state.
3. `FEATURE_MATRIX.md` — what is implemented vs verified.
4. The actual source files for the task.

Ignore phase gates from older plans. The project is past inventory. The job is implementation, repair and release.

## 2. Authority

You have full authority to:

- Edit any source, build script, manifest, config, menu, loader, driver, mapper or tooling file in this repository.
- Build, rebuild, copy, launch, restart, elevate (UAC) and test the loader, overlay, driver, mapper and menu on this PC.
- Attach to, read and write the owned `ROB RUN.exe` process, use the kernel transport, map the driver, inject the overlay/helper, and run the game with the cheat loaded.
- Add, remove or rewrite features, settings, UI sections, offsets, class discovery, ESP, aimbot, config schema and security code.
- Create branches, commit, merge and push to `https://github.com/magnoumx/Esplearning.git`.
- Delete obsolete code, duplicate controls, dead phases, stale docs and failing fallbacks when replaced by a working implementation.

Do not stop for approval. Only stop when the requested feature works, or when a real external dependency is impossible to obtain. In that case document the exact blocker and continue all other work.

## 3. Engineering standard

- Find the real root cause from live evidence before changing code. No guessing offsets or pointers.
- Prefer a working implementation over another plan document.
- Keep the cheat running on the live game, not only in a demo or synthetic test.
- Build and verify after every coherent change. A successful build is not runtime proof.
- Preserve existing working behavior unless replacing it with something verified better.
- Default risky features OFF. Default safe ESP/aim settings should look professional and be usable immediately.
- No fake toggles, no decorative settings, no silent no-ops, no stubs left behind.
- No secrets in code, logs, screenshots or commits.

## 4. Current highest priorities

1. Fix `0 players`: ESP class discovery must work in the live updated client.
2. Make ESP render and stay aligned while moving.
3. Make aimbot/aim assist, RCS, silent aim, triggerbot, prediction and hitboxes work.
4. Make the overlay exist only over the game and close with the game.
5. Finish loader: one executable, auto game detection, auto driver, auto inject, no manual steps.
6. Complete the feature set in `NEXT_AGENT_MISSION.md` and the existing menu, with real behavior.
7. Polish menu, HUD, fonts, icons, colors and performance.
8. For every patch, use `tools/dump_robrun.ps1` + `tools/migrate_rvas.py` (`docs/OFFSETS_SYMBOL_PIPELINE.md`). Never hand-walk hundreds of symbols when a dump pair can move them.

## 5. Verification and reporting

For every change, record:

- files changed
- exact build command and exit code
- live test performed (game pid, overlay pid, menu state, player count)
- screenshot/log path when applicable

Return the required project handoff line at the end of each real work unit:

`PHASE | TASK | FILES | BUILD | TESTS+EVIDENCE | LIVE STATUS | VERIFIED/BLOCKED | NEXT ≤2`

The final response must name the checks actually run after the last edit.
