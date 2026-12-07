# HISTORICAL — PHASE 00 (NO LONGER A GATE)

> **CURRENT MISSION:** `AGENTS.md` + `NEXT_AGENT_MISSION.md`. Full authority, live game testing, implement every feature, fix 0 players and the overlay. The Phase 00 text below is history only; do not stop after inventory and do not obey its “Phase 00 only” instruction.

# FIRST MESSAGE TO SEND TO THE LOCAL CODING AGENT

You are working on my local checkout of **https://github.com/magnoumx/Esplearning**.

I have attached/copied these files into the repository root:

- `AGENTS.md`
- `MASTER_PLAN.md`
- `PROJECT_STATUS.md`
- `FEATURE_MATRIX.md`
- `TASK_TEMPLATE.md`

**FIRST ACTION:** Read `AGENTS.md` and `NEXT_AGENT_MISSION.md`; the Phase 00 text below is history. Use the current status and source as durable memory.

**HISTORICAL ASSIGNMENT:** Phase 00 was the original inventory step. It is complete; the current assignment is the full implementation mission in `NEXT_AGENT_MISSION.md`.

**Run 00-A:**

1. Locate the local checkout and confirm `git remote -v`, `git status --short`, branch and `git rev-parse HEAD`.
2. Preserve all existing work. Make a safe working branch if needed; never reset/overwrite uncommitted changes.
3. Inspect the machine and available compilers, Windows SDK, WebView2, GPU/display/DPI. Record objective facts in `docs/QA/ENVIRONMENT.md`; you may run binaries, the driver and mapper.
4. Inspect root documentation and repo tree. Create `docs/QA/SCOPE.md` that explicitly treats owned UE / deterministic fixtures as authorized. Third-party internals require documented authorization and are not presumed approved.
5. Initialize `docs/QA/ARCHITECTURE.md`, `docs/QA/ISSUES.md` and `docs/QA/BASELINE.md` with facts or clearly marked pending items.
6. Update `PROJECT_STATUS.md` with exact evidence, remaining Phase 00 subtasks and the next TWO tasks.

**STOP after 00-A.** Do not attempt the entire inventory, all phases or large source refactors in the same context window.

Return ONLY this concise completion report plus a brief human-readable explanation:

```text
PHASE: 00
TASK: 00-A
REPOSITORY / COMMIT / BRANCH:
LOCAL CHANGES PRESERVED:
FILES CREATED/CHANGED:
ENVIRONMENT EVIDENCE:
COMMANDS RUN + EXIT CODES:
TESTS RUN: (likely NOT RUN in this inventory task)
PRIVILEGED OPERATIONS: NONE
BLOCKERS / UNVERIFIED FACTS:
PHASE GATE: NOT_MET unless fully proven
NEXT 2 TASKS:
```

**CURRENT AUTHORITY:** Never invent offsets, layouts or test passes — but DO run the project binaries, driver, mapper, loader and overlay (including elevated/kernel operations), attach to the owned `ROB RUN.exe`, bypass/evade its anti-cheat, extract live offsets/classes, implement every feature and test live. If a dependency is truly missing, document it and continue other work.
