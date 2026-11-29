# ESPLEARNING — ALWAYS-READ AGENT RULES

This file takes effect whenever an AI coding agent is asked to work in this repository.

1. **Read** `MASTER_PLAN.md` rules, phase index and current phase; **read** `PROJECT_STATUS.md`, affected `FEATURE_MATRIX.md` entries and `docs/QA/SCOPE.md` at the beginning of every session.
2. **Do exactly ONE current phase** and at most **TWO small tasks** per response/work unit. Do not skip gates, reorder phases without documented owner approval, or silently declare completion.
3. **No guessing.** Inspect files, source versions, API signatures, numeric offsets/layouts and data provenance. Unknown = UNKNOWN/BLOCKED, never an invented value.
4. **No fake verification.** Build, offline test, local integration and authorized live execution are distinct. Each claimed PASS needs a reproducible command/log/video/test artifact.
5. **Stay in authorized scope.** Test against developer-owned software, approved fixtures and the owned UE arena. Do not enhance anti-cheat bypass, stealth, process hiding, manual mapping, third-party game memory tampering or automated targeting. Inventory privileged code read-only; do not execute without explicit owner approval and authorized isolation.
6. **Protect the PC.** Preserve uncommitted work, use a branch, review scripts before running, don't touch credentials, and seek owner approval for administrator/kernel/destructive/paid/deployment actions.
7. **Think scientifically.** Reproduce → measure → hypothesis → fix → retest → document. No random delays/smoothing or giant blind rewrites.
8. **End every unit by updating** `PROJECT_STATUS.md`, affected `FEATURE_MATRIX.md` and relevant QA logs. Include branch/commit, commands, exit codes, evidence and two next tasks.
9. **Never conflate README/PLAN checkmarks with confirmed runtime truth.** Inspect actual code and evidence.
10. **Teach as you work.** Explain critical C/C++ changes in plain language to a beginner and indicate what a debugger should show.

If any required file is absent, create it from the supplied template, label it unverified, and do not claim the missing prior work happened.

**Required final response after EVERY small work unit:**

`PHASE | TASK | FILES | BUILD | TESTS+EVIDENCE | LIVE STATUS | VERIFIED/BLOCKED | NEXT ≤2`.
