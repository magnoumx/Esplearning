# NEXUS NOIR V3 — implementation handoff and release gates

**Base:** \`qa/phase00-baseline\` @ \`6d6ec605\` (2026-12-01)
**Branch:** \`design/nexus-noir-v3-stable-track\`
**Status:** SOURCE-LEVEL IMPLEMENTED; WINDOWS BUILD / VISUAL QA / LIVE QA NOT TESTED.

## What actually changed

1. **Real opt-in WebView2 page:** \`2_src_port/menu_v3.html\`. It derives from the actual V2 production DOM and preserves all JS bridge handlers, setting keys and color bindings.
2. **Premium dark slate/emerald theme:** cleaner console-like shell, two-column responsive cards on wide windows, stronger typography, consistent spacing, higher-contrast help text, restyled switches/ranges/section rail.
3. **Smaller HTML:** removes six embedded font declarations, using installed Windows font fallbacks. Original V2 contains ~911K characters; V3 ~184K.
4. **Resource and runtime selection:** \`IDR_MENU_V3=104\` registered in \`app.rc\` and \`app_resources.h\`. \`menu_webview.cpp\` checks \`[ui] menu_v3=1\`. Default remains V2; V1 remains selectable.
5. **Console UX:** simpler short header without forcing terminal dimensions; no change to authentication, networking, driver, mapper, or payload handling.
6. **Static regression script:** \`python tools/verify_nexus_v3.py\` compares bindings, embedded JS and resource wiring.

No \`rr_game.c\`, \`rr_draw.c\`, \`rr_aim.c\`, render module, memory transport, driver or mapper logic was modified in this branch.

## How to enable / roll back

In the existing app's \`Nexus.ini\`, under \`[ui]\`:

\`\`\`ini
[ui]
menu_v3=1
menu_v2=1
\`\`\`

- V3: \`menu_v3=1\` (explicit opt-in)
- V2: \`menu_v3=0\`, \`menu_v2=1\` (default)
- V1: \`menu_v3=0\`, \`menu_v2=0\`

Use an isolated development checkout and preserve user settings. Do **not** merge or enable by default until the QA matrix passes.

## Next local agent phase: DEV-01 — compile and test V3, no scope creep

1. Inspect current Git status and preserve uncommitted changes. Fetch design branch into a separate worktree.
2. Read \`AGENTS.md\`, \`PROJECT_STATUS.md\`, and this document.
3. Run \`python tools/verify_nexus_v3.py\`; capture exit code and output. Fix any failed static contract test before continuing.
4. Run existing \`2_src_port/build_port.bat\` in a normal developer environment after inspecting the build script. Verify \`app.rc\` includes V3 and the executable links. This is a compile/build gate, **not** a runtime-pass claim.
5. Launch the **user-mode menu host** in its supported test mode; enable \`menu_v3=1\` in a throwaway test config. Do not run a kernel mapper or change Windows protections to test a menu.
6. Inspect the actual WebView2 page in Windows at 100%, 125%, 150% display scales. Test all existing sections, focus, 420/980/1440 responsive widths where supported, rendering, keyboard navigation, colors and accessibility.
7. Test setting commit/ack, rejected ack, save/load, WebView2 recovery, fast repeated toggles, and a clean restart. The old V2 menu must behave identically under fallback.
8. Capture before/after screenshots and test logs. Do not mark controls working from static inspection alone.
9. Write \`docs/QA/V3_WINDOWS_QA.md\`, update project status, and **STOP**.

### Acceptance

- All 151 keyed control elements are accounted for; controls that are deliberately duplicated remain synchronized.
- No missing/renamed \`data-key\` or broken \`ack\` sequencing.
- No clipped text or unreachable controls at tested Windows DPI.
- Accessible checked/unchecked switches in forced-colors.
- Real host settings persist across restart.
- V2 fallback works after V3 testing.
- Build/run reports include evidence; failures are not silently downgraded.

## Console requirements for following phase DEV-02

Current change is intentionally cosmetic. NEXT steps:

- Preserve existing status event semantics; avoid claiming success until a step actually succeeded.
- Redact license keys, tokens and system identifiers from any log/report.
- Use one vocabulary for stages: initializing, connecting, verifying, ready, failed, recovery.
- Add tests for narrow terminals and terminals without ANSI support.
- Present clear errors and recovery instructions, without hidden retries or forced security-setting changes.
- Test all changes in standard user mode where possible.

## Auth/security release gate (P0)

**Do not publish a "protected / uncrackable" claim.** Client-side tamper resistance is not sufficient for trusted licensing.

Before any release, the owner must coordinate with the server administrator and security reviewer to verify:

- The production server's signature verification is fully configured at **both** client entry points and rejects absent/invalid signatures (fail closed).
- Tests cover signature mismatch, missing signature, expired/revoked entitlement, replayed response, clock skew, malformed JSON, network loss and version mismatch.
- Public key material is verified against the actual signing service; **never guess or invent signing keys.**
- Private signing keys never ship in client binaries or public repositories.
- Entitlements have server-side expiration/revocation and appropriate rate limits.
- Update artifacts have trusted publisher signatures and are checked before execution.
- Secrets are redacted from console, diagnostics and crash reports.
- Privileged operations are reviewed for principle of least privilege. Never silently disable Windows security protections to facilitate startup.

Do not alter production auth semantics without an independently verified staging environment and an owner-approved rollback plan.

## Motion and alignment gate (separate from UI)

A static screenshot can demonstrate visual clutter and detachment, but it cannot prove the root cause of motion jitter. The previous implementation introduced extrapolation; that must be measured, not assumed correct.

In an owned Unreal Engine arena or explicitly authorized test build:

1. Capture synchronized camera/entity state, sample times and render times.
2. Record stable object IDs, known 3D anchors, projected 2D reference positions and snapshots during turning, sprinting, vehicle acceleration and frame drops.
3. Produce per-frame error metrics (screen-space pixel deviation, stale-frame age, missed frames and discontinuities).
4. Separate data-acquisition delay, camera sampling mismatch, transform/animation mismatch, projection errors and compositor timing.
5. Compare baseline and candidate fix with the **same recorded dataset**.
6. Mark regression failures if alignment improves standing still but worsens while moving.
7. Do not guess version-specific data or obtain protected-game offsets through unauthorized access.

The rendering subsystem is NOT certified stable until it passes a real authorized test with measured ground truth, not just \`scene_test\`.

## Required handoff format

\`\`\`
PHASE | TASK | FILES | BUILD | TESTS+EVIDENCE | LIVE STATUS | VERIFIED/BLOCKED | NEXT ≤2
\`\`\`

Also state commit before/after, exact executed commands, visual evidence, changes that did not run, regressions and rollback path. No undocumented "all fixed" claims.
