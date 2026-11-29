# FIRST MESSAGE TO SEND TO THE LOCAL CODING AGENT

You are working on my local checkout of **https://github.com/magnoumx/Esplearning**.

I have attached/copied these files into the repository root:

- `AGENTS.md`
- `MASTER_PLAN.md`
- `PROJECT_STATUS.md`
- `FEATURE_MATRIX.md`
- `TASK_TEMPLATE.md`

**FIRST ACTION:** Read all five files, especially MASTER_PLAN Phase 00 and its exit gate. Do not rely on this message alone. You must use these files as durable project memory. At the beginning of every later session, re-read the permanent rules, current phase and status before touching code.

**Your assignment NOW is PHASE 00 ONLY.** Do not start Phase 01 or any later phase. Do not develop features or alter rendering, game interaction, kernel code, mapper or input behavior yet.

**Run 00-A:**

1. Locate the local checkout and confirm `git remote -v`, `git status --short`, branch and `git rev-parse HEAD`.
2. Preserve all existing work. Make a safe working branch if needed; never reset/overwrite uncommitted changes.
3. Inspect the machine and available compilers, Windows SDK, WebView2, GPU/display/DPI. Record objective facts in `docs/QA/ENVIRONMENT.md`; do not run binaries/driver/mappers.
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

**NON-NEGOTIABLE:** Never invent offsets, layouts, game facts or test passes; never run unknown/admin/kernel/mapper operations automatically; do not bypass anti-cheat protections or alter unauthorized game processes. If something is missing, write `BLOCKED` and explain what authorized source or test would be needed.
