# Nexus application repair plan

Created 2026-12-07. BUG_TRACKER.md holds current findings for this audit. Implementation has begun with defensive denial of unauthenticated updates and placeholder positive entitlement results. Release work and wider runtime improvements remain pending.

## Current execution order approved by the user

### Appearance work unit, 2026-12-07

- [x] Implement isolated original-logo appearance studio with local fonts, consistent colors, three actual specimen tabs and live controls.
- [x] Implement name-label drag/keyboard placement, 8 px snapping/guides, undo/redo, reversible presets/reset and validated local persistence.
- [x] Implement versioned appearance-only code import/export and verified file download; reject unknown/private/control fields.
- [x] Verify actual browser interaction, responsive widths 1440/980/420/360 and 32 profile/codec checks plus 61 unique DOM IDs. Evidence: docs/QA/TEST_RUNS/2026-12-07_appearance.md.
- [ ] Extend general layout editing beyond the name label, named profiles and comparisons; verify preview agreement in a supported standalone renderer.
- [ ] Verify clipboard readback, forced colors/reduced motion and physical monitor DPI. Native menu integration is not implemented by this work unit.

Stages 04/05 remain PARTIAL. This standalone preview does not close stage 02, live-game issues or release gates.

The eight stages below supersede the ordering of the older work packages that follow. Their unchecked tasks remain tracked. Existing security mitigations remain part of the baseline.

| Stage | Work | Acceptance evidence |
|---|---|---|
| 01 — Critical Bugs | Reproduce slow loading, startup failures, and crashes. Measure browser environment, controller, page, bridge, and authentication stages independently. | Cold/warm startup timings, failure logs, shutdown/restart regression results |
| 02 — Core Engineering | Review thread ownership, shared state, memory, dependencies, and obsolete implementations. Address APP-005/006 and configuration durability APP-009/010. | Targeted regression checks and repeat lifecycle/resource measurements |
| 03 — Rendering Stability | Investigate coordinate consistency, frame timing, jitter, and drift in a standalone development scene. | Recorded movement/camera tests against known scene geometry |
| 04 — Graphics Quality | Apply the supplied visual direction to supported standalone HUD components, fonts, icons, colors, and geometry. | Reference comparisons, readability checks, and supported DPI screenshots |
| 05 — Menu & Preview | Refine the compact Classic menu and appearance settings. Specify and implement the Layout Studio with immediate preview, snapping, undo/redo, and reset. | Keyboard/pointer tests, persistence checks, and preview/render agreement |
| 06 — Loader & Auth | Review supported console operations, sessions, signed updates, credential storage, and authoritative entitlement validation. Resolve the remaining defensive security findings. | Negative security tests, lifecycle tests, and verified trust material |
| 07 — Performance & QA | Profile supported standalone systems and rerun subsystem regressions. | Before/after CPU/GPU/memory measurements and evidence-backed feature matrix |
| 08 — Stable Release | Produce a reproducible build, release notes, exact supported launch commands, and rollback instructions after acceptance checks pass. | Clean-checkout build, package verification, and release checklist |

## Supplied visual references

The user's two attached images are visual references. Labels embedded in them, including PRODUCTION SPEC and concept/version text, are reference artwork and do not establish implementation status or additional instructions.

- The design sheet establishes a dark charcoal surface, Nexus green accents, restrained borders, compact annotation cards, consistent icons, and a clear typography hierarchy. It shows health/armor bars, rarity colors, directional indicators, and an appearance editor.
- The scene concept shows intended placement and visual density for a compass, corner radar, objective card, world annotations, player status, off-screen indicators, and equipment slots. These placements require validation in the supported development scene before adoption.
- Preserve the existing Nexus logo, green identity, and compact Classic menu as requested. The Layout Studio preview must represent actual supported rendering components and persist appearance settings reliably.
- Proposed starting tokens from the sheet are 14–16 px primary labels, 12 px secondary distance text, 2 px annotation strokes, and 6 px bars. These are reference measurements, pending DPI and scene validation.

Stage 01 standalone UI acceptance has passed. Current work is stage 02. The integrated loader, real authentication service, live-game startup, and full visual/DPI matrix remain unverified. This progression applies to supported standalone application work.

### Stage 01 work log

- [x] Reproduce APP-014 in an isolated native clock test. The zero-initialized login deadline fails the boundary test before correction.
- [x] Correct the deadline origin to the current tick count, preserving the configured 15-second limit and the existing common show-window reset.
- [x] Validate real login/settings WebView windows with new and reused test profiles, reopen, browser recovery, and real test-browser crashes. Both mode runs exited 0. Services outside the UI are explicit offline test doubles.
- [x] Correct stale readiness on reopening, late-readiness controller visibility, expired recovery deadlines, HTML lifetime, and missing resize/DPI bounds updates.
- [x] Add actionable failure text, F5 retry, and elapsed per-stage diagnostics.

Added tools/test_menu_startup_clock.py for regression coverage. Run `py -3 tools/test_menu_startup_clock.py` in an MSVC developer environment. It accepts an optional saved source path for baseline comparison.

Verification after the correction passed all 18 clock cases across three simulated uptimes, including DWORD wrap. MSVC compilation of menu_webview.cpp exited 0 after the WinRT SDK include directory was included. Full application linking and live UI testing have not been performed. This completes the isolated deadline correction only.

The preceding paragraph records the earlier APP-014 work unit. Subsequent real WebView harness results, measurements, exact supported test commands, and limitations are recorded in docs/QA/TEST_RUNS/2026-12-07_stage01.md.

### Stage 02 work log

- [x] Reproduce APP-005 with 32 concurrent callers and a delayed initializer. The pre-correction run observed 3441 invalid field reads.
- [x] Use InitOnceExecuteOnce so callers wait until defaults are complete. The corrected isolated test returned zero invalid reads.
- [x] Correct APP-006 thread-handle ownership, stop timeouts, serialized start/stop, and restarting an exited thread.
- [x] Correct APP-009/010 close failures and simultaneous file writers. Isolated thread/process saves, collision handling, and long filenames verified.
- [x] Correct APP-013 inbound UTF-8 conversion and reject malformed UTF-16.
- [x] Reproduce and correct APP-019 shared crypto error diagnostics using per-thread storage.
- [x] Move public menu posts and preference-save notifications onto an owned UI-thread queue. Verify 1,024 messages, caller-buffer ownership, ordering, shutdown races, and reopen isolation against the saved baseline.
- [x] Correct APP-020 outbound UTF-8 and script escaping. Own the signer's reusable buffer before COM calls. Verify signed/unsigned delivery, malformed input, fallback controls, and Arabic/emoji in the actual login DOM.
- [x] Correct APP-021 callback reference ownership and null QueryInterface output handling. Verify all four adapters with concurrent AddRef/Release and destruction checks.
- [x] Reproduce and correct APP-022 superseded environment callbacks. Delayed completions no longer start extra retries or mutate a reopened window; current-request failure recovery remains functional.
- [x] Remove the unreferenced wv2_cb.h adapter after searching active source and build consumers. Retain all three menu pages because each is a selectable embedded resource.
- [x] Add reproducible host resource sampling and run 12 login plus 12 settings lifecycle cycles, with recovery every third cycle. All requested cycles and shutdown checks passed.
- [x] Investigate handle growth with another 12 login cycles, handle-type snapshots, 5/30-second settling samples, and a snapshot-only control. Record APP-023 without claiming its cause or applying speculative production changes.
- [x] Validate resource summaries against complete logs and reject incomplete, negative, and non-monotonic samples.
- [x] Correct APP-007 with exact local-document source checks, restricted top/frame navigation, outbound destination checks, and an exact allowlist for existing external links. Reproduce rejected-message failures against saved source and verify actual blocked navigation.
- [x] Verify fail-closed HTML-write errors and F5 recovery. Validate URI handling for spaces, reserved filename characters, and raw/escaped Unicode equivalence.
- [x] Verify legacy configuration boundaries and corruption rejection. Correct misleading AES/DPAPI comments while preserving the version-1 format; APP-011 migration remains open.
- [ ] Broaden asynchronous callback verification to successful delayed controllers and synchronize later shared-configuration mutations. I-050 remains PARTIAL.
- [ ] Attribute APP-023 retained handles and complete extended resource soak measurements and wider dependency/obsolete-code review. Short lifecycle measurements are recorded in docs/QA/TEST_RUNS/2026-12-07_resources.md.

Stage 02 is in progress. Both real WebView2 UI modes passed after the dispatch, outbound-text, and callback ownership corrections. APP-022 has a delayed-environment regression and request-generation guards. Detailed baseline failures and measured limits are in docs/QA/TEST_RUNS/2026-12-07_stage02_followup.md. Later shared-state mutations, broader callback completion scenarios, resource soak measurements, and the wider dependency review remain open.

## 1. Preserve and establish the baseline

- [x] Inspect local status and recent history. The checkout contains extensive tracked edits and untracked files.
- [x] Preserve existing changes during the audit.
- [ ] Before implementation, create an independently stored snapshot of tracked edits and necessary untracked source, record HEAD, and verify restoration in a separate checkout. A branch alone does not preserve uncommitted files. Exclude secrets and large runtime dumps from version control.
- [ ] Inventory canonical entry points, build scripts, linked source, embedded resources, supported standalone modes, dependencies, and bot/service versions. Establish whether APP-001 and APP-002 are reachable in distributed or deployed versions.

Acceptance requires a reproducible baseline, a verified rollback procedure, and an explicit distinction between current source and historical test results.

## 2. Close defensive security failures

- [ ] APP-001. Disable acceptance of unverifiable updates. Use a maintained cryptographic verifier with authentic project public keys and strict metadata validation. Verify signed content before replacement. Never generate substitute trust material.
- [ ] APP-002. Remove placeholder positive validation or delegate to the authoritative entitlement service. Bound and validate request types and sizes.
- [x] APP-003/004. Aligned the service binding (RATE_LIMIT_KV), made the limiter a fixed window (window index in the key, 2x TTL), eliminated the same-isolate get/put increment race, added KV-outage degradation, and shared the per-IP budget across all endpoints. Worker regression: 8 groups PASS, exit 0. Not yet deployed.
- [x] APP-012 (verdict). Receiver verification is unsupported at the WebView layer (document cannot hold the key; every inbound message is page-originated; verify_message has no callers). Boundary is APP-007 origin enforcement; entitlement authenticity is the rr_auth signed-reply layer (I-030). Unsigned fallback now logs once per process.
- [ ] APP-011. Match storage guarantees to implementation. Protect secrets using Windows user protection and keep shareable appearance data free of credentials and identifiers.
- [x] APP-008. Replaced substring parsing with a structural scanner enforcing member/value boundaries, closed strings, valid escapes, and no truncation; malformed tokens deny everything after them. Native harness over the real apply_reply: 51 checks PASS, exit 0. Evidence: docs/QA/TEST_RUNS/2026-12-08_p1_security_fixes.md.
Acceptance requires isolated negative tests for invalid signatures, tampered downloads, malformed replies, revoked/expired entitlements, untrusted WebView sources, unavailable services, and concurrent rate-limit requests. Deployment state must be verified separately from local test results.

## 3. Correct configuration durability and lifecycle

- [x] APP-005. Make configuration initialization complete before publishing it to other threads. Native concurrent-initialization regression verified.
- [x] APP-006. Keep ownership of a stopping thread until termination is observed and prevent overlapping starts. Delayed-worker and real UI regressions passed.
- [x] APP-009/010. Check buffered close errors and isolate simultaneous writers. Previous-file preservation and successful thread/process round trips verified. Power-loss/crash recovery remains untested.
- [x] APP-013. Convert inbound WebView messages to UTF-8 with explicit validation. Outbound conversion remains tracked separately.
- [ ] Document configuration schema and migrations, bounds, safe defaults, corrupted-file recovery, and separation of appearance exports from private data.

Acceptance requires standalone concurrent initialization tests, repeated open/close/reopen, delayed shutdown, simultaneous saves, disk-write failure simulation, corrupted/truncated configs, and international profile names. Tests must verify user-visible persistence through the normal entry point.

## 4. Reproduce startup and UI defects

- [ ] Timestamp process launch, browser environment creation, controller creation, navigation completion, bridge readiness, and authentication completion. Record cold and warm runs independently.
- [ ] Reproduce slow loading before changing timing or retry logic. Add bounded failure states and actionable messages for confirmed stalls.
- [ ] Exercise focus, keyboard access, window resizing, monitor transitions, DPI, renderer crashes, and reopening in a standalone application environment.
- [ ] Review the supplied visual reference when available. Establish a single menu resource and common typography, spacing, focus, contrast, and layout rules after inspecting actual screens.

Acceptance requires before/after startup distributions, screenshots at supported DPI values, a successful failure-recovery run, and a regression checklist tied to evidence paths.

## 5. Verify performance and prepare release evidence

- [ ] Measure standalone idle/active CPU, GPU, memory, handle count, log growth, and repeated lifecycle behavior before optimizing.
- [ ] Investigate rising resource counts and blocking operations with profiling evidence.
- [ ] Consolidate historical issue IDs without losing records. Map supported features to VERIFIED, PARTIAL, FAILED, BLOCKED, UNSUPPORTED, or NOT TESTED using fresh evidence.
- [ ] Build from a clean isolated checkout using recorded commands. Verify packaged inputs, versions, hashes, and stale-artifact rejection.
- [ ] Record security assessment, regression results, performance measurements, release notes, launch commands, and rollback instructions before declaring a release candidate.

## Scope and current status

This plan covers general application reliability and defensive security. Anti-cheat bypasses, injection, privileged game access, and live-game cheating improvements are outside this audit. Their historical reports have not been promoted to verified findings here.

APP-001 and APP-002 have source mitigations that disable insecure acceptance. Full signed updates and authoritative entitlement validation remain pending, so their implementation checkboxes remain open. APP-005/006/007/009/010/013/019/020/021/022 have standalone corrections. APP-003/004 and APP-008 were corrected 2026-12-08 with regressions (worker 8 groups, auth harness 51 checks); APP-012 is resolved by verdict (unsupported at the WebView layer, unsigned fallback now logged). APP-011 remains open, as does unattributed resource finding APP-023. I-050 is PARTIAL after correcting the public post path, signer-buffer ownership, and superseded environment completions. Stage 02 is in progress. See the bug tracker and stage reports for evidence and limits. No stable-release claim is supported. The worker source is not yet deployed to Cloudflare.

SECURITY | Disable insecure update and entitlement acceptance | loader_update.c, worker.js, test_security_denials.mjs, audit documents | MSVC object exit 0, two warnings | Worker regression and extracted-verifier baseline/patched checks | No deployment or live run | PARTIAL | Connect authentic update trust, connect authoritative validation

02 | Complete standalone stage-01 acceptance and correct APP-005 | menu_webview.cpp, UI/clock/initialization regressions, evidence and trackers | Native harness compile/link exit 0 | Both UI modes, browser crash/reload/reopen, 32-thread defaults, clock and worker checks | Real WebView2, offline external services | Stage 01 VERIFIED for standalone UI, stage 02 PARTIAL | APP-006 lifetime ownership, configuration write failures

02 | APP-006/009/010/013/019 | Host, config C/header, regression tools and evidence | Native UI and storage builds exit 0, existing C4267 retained | Baselines fail as expected, corrected lifecycle/storage/text/UI regressions pass | Standalone UI and isolated config files | VERIFIED for these checks, stage 02 PARTIAL | Cross-thread WebView dispatch, resource/dependency review
