# Nexus Visual System V2 — Design and Verification Specification

**Branch:** \`design/nexus-visual-system-v2\` (based on \`qa/phase00-baseline\`, commit \`24e9166\`).

**Prototype:** [design-preview/nexus-visual-v2.html](../design-preview/nexus-visual-v2.html)

**Status:** design proposal, standalone browser preview only. **Not a production menu replacement. Not a runtime ESP fix.**

## 1. Evidence and scope

The supplied gameplay screenshots show small/overlapping labels, inconsistent information hierarchy, unreadable distant markers and an overlay that looks visually detached from certain moving objects. The existing menu contains densely packed toggles and long sections. A screenshot cannot prove *why* objects drift; camera state, snapshot age, projection, animation, clipping and renderer scheduling all remain hypotheses until recorded reference data exists.

Commit \`24e9166\` documents extrapolation from 20–40 Hz samples to 60+ Hz paint updates, clamped to 150 ms and 6 m. Treat this as an engineering hypothesis; it does not, by itself, prove alignment under acceleration, camera changes or missing samples. Evaluate against known test transforms before changing prediction logic again.

The prototype here is strictly presentation-only. No live game interaction, process access, input automation, memory scraping, offsets or protection bypasses.

## 2. Design principles

- **Readability is a feature.** Prefer short labels and meaningful icons over 10 fields around every object.
- **Semantic colors, never arbitrary status colors.** Green=open/available, red=closed/unavailable, amber=warning/stale, blue=vehicle/informational, neutral=unknown.
- **Unknown is a first-class state.** Never infer door state, item type or vehicle ownership from incomplete data.
- **A visual vocabulary, not repeated text.** Use one icon, primary name and one optional fact (distance, status or type). Expand only on focus or inside a developer panel.
- **Anchors are authoritative.** Render a marker only when its source anchor, frame ID and coordinate space are valid.
- **Clutter controls.** The object list may be rich, but the in-scene annotations must prioritize relevance and a density budget.
- **Faster rendering is not the goal unless verified alignment is preserved.**
- **No faux connectivity.** The static design's status explicitly says it is disconnected.

## 3. Tokens

These match the existing \`2_src_port/nexus_theme.h\` brand direction, with adjustments for reading on game imagery.

| Role | Token | Value | Usage |
| --- | --- | --- | --- |
| Background | bg | \`#070b09\` | application shell |
| Panel | surface | \`#101713\` | card body |
| Panel raised | surface-hi | \`#142019\` | interaction |
| Border | line | \`#263429\` | 1px hairline |
| Text | text | \`#edf6ee\` | primary |
| Muted | muted | \`#9aaea0\` | secondary |
| Brand | accent | \`#62e58c\` | selected/positive |
| Open | positive | \`#62e58c\` | verified open |
| Closed | negative | \`#ff766e\` | verified closed |
| Warning | warning | \`#efbe66\` | stale/degraded |
| Info | info | \`#83bbff\` | vehicle/informational |

Use these consistently, but never rely on color alone: shape or concise text must reinforce state. Check WCAG text contrast for panel UI; game-scene labels require outline or translucent backing.

## 4. Object annotation contract

Each visible annotation from an **owned or authorized scene source** should be represented as validated UI data, not a scattered string-builder.

Suggested *presentation* schema, not game memory metadata:

\`\`\`text
Annotation {
  stable_id: string
  category: character | vehicle | door | item | sensor | unknown
  display_name: string
  icon_key: string
  semantic_state: open | closed | available | unavailable | unknown
  anchor_screen: { x_px, y_px }
  distance_m?: number
  importance: low | normal | high
  frame_id: uint64
  sample_age_ms: number
  validity: valid | stale | invalid
}
\`\`\`

**Note:** this schema is for renderer/test harness inputs; do not use it to extract protected application internals.

In the preview:
- Open door — distinct door icon, green, \`Door · Open\`.
- Closed door — same shape, red, \`Door · Closed\`.
- Vehicle — distinct car icon, blue, \`Sedan\`.
- Item — package/category icon, neutral/green, \`Supply cache\`.
- Unknown category — generic diamond/box and \`Unknown object\`; no invented item names.

Icons should be based on documented data categories; maintain a mapping table and fallback with asset provenance.

## 5. Typography

- Interface: Segoe UI or local installed Inter with sensible fallbacks. Do not ship font files to users.
- Primary control: 12–13px, medium/semibold.
- Explanatory text: 11–12px.
- Section label: ~10px uppercase monospace.
- In-scene text: smallest readable size under realistic 1080p/1440p captures; use DPI-aware scale and backing/outline.
- Keep labels in one or two lines maximum. Cut or collapse secondary metadata; don't shrink labels to illegibility.
- Keep distance format consistent: \`12 m\` or \`1.2 km\`.

## 6. Collision and display-priority tests

Implement a **pure, standalone annotation layout library** backed by synthetic scenes. Do not wire it to a protected game.

For each test frame:
- Validate anchors and screen bounds.
- Project a single canonical reference coordinate set.
- Derive visual element bounds.
- Allocate space by importance, validity, distance and available viewport area.
- Group overlapping low-priority annotations into a cluster chip such as \`+7 nearby\`.
- Prefer stable placement between adjacent test frames; avoid oscillating label placement.
- Display explicit stale/unknown styles; do not extrapolate from invalid data.
- Reserve safe margins for menu and HUD overlap.
- Make collision tests deterministic for replay/golden screenshot comparison.

Test with 1, 10, 50, 100 synthetic objects, then with animated paths and variable camera FOV.

**Important:** readability/annotation layout is separate from the privileged data-acquisition or aim-control pipeline.

## 7. Menu architecture and migration

Existing production menu is an embedded HTML resource with a WebView2 host. The large \`menu.html\` includes embedded fonts and a live \`state:\`, \`state!:\`, \`ack:\` bridge. Avoid a blind full-file replacement.

Migration tasks:

1. Snapshot current \`menu.html\` and record all controls, associated config keys, state handlers, and JS event paths.
2. Extract a component/style inventory from the current menu, including settings schema from \`menu_bridge.h\`.
3. Rework **presentation only** with staged sections:
   - Overview/status
   - Characters & annotation presentation
   - Objects/vehicle/item visual labels
   - Visual style and density
   - Diagnostics
   - System/auth session view
4. Preserve known keys, default values, keyboard interactions, and bridge messages.
5. Introduce independent automated tests for UI interactions, including fast toggles and page reload.
6. Connect the new UI to the existing bridge in an authorized isolated harness; the prototype itself never sends native commands.
7. Gate rollout behind a preview flag so the old menu can be restored immediately.
8. Verify user-visible settings *after the host confirms the transaction*. Pending is not success.
9. Review any item/icon data mapping separately from presentation.

Do not copy the prototype's fake sample labels/statuses into production data.

## 8. Verification matrix

| Feature | Offline | Host integration | Authorized live test | Evidence |
| --- | --- | --- | --- | --- |
| Menu navigation | Required | Required | Optional | video + click trace |
| Menu toggles | Required | Required | Applicable where authorized | ack sequence log |
| Settings persistence | Required | Required | Applicable | clean restart test |
| Door open/closed icon | Required | Required | Owned test game only | known-value screenshots |
| Vehicle type icon | Required | Required | Owned test game only | reference type assertion |
| Item category fallback | Required | Required | Owned test game only | unknown-type fixture |
| Labels no overlap | Required | Required | Owned test game only | golden images + bounds |
| Alignment during motion | Required | Required | Owned test game only | screenshot difference vs reference |
| Device recreation | Required | Required | Optional | GPU lifecycle logs |
| Auth UI state | Required | Required | Authorized deployment | server response trace (redacted) |

A PASS requires evidence; do not mark a feature passing because the code path exists. Use FAIL, BLOCKED, NOT TESTED or UNSUPPORTED otherwise.

## 9. Defensive auth and licensing

There is no such thing as guaranteed uncrackable client-side code. A better design:

- Server-authoritative entitlement; never rely only on an editable local config flag.
- Short-lived signed access grants with validated expiry/audience; use standard crypto libraries.
- Per-user rate limits, revocation, account security and abuse monitoring.
- TLS with proper certificate verification; protect tokens in transit and on disk.
- Never embed private signing keys or admin secrets in the client or repository.
- Make offline grace behavior an explicit business decision.
- Keep audit logs with redaction and user privacy protections.
- Validate update artifacts with digital signatures; don't trust downloaded executables by filename.
- Recover gracefully from auth/network failure; don't corrupt local state or misrepresent access.
- Test replay, clock manipulation, malformed responses, interrupted network and rollback behavior in an isolated harness.

Avoid anti-debugging, stealth drivers or intrusive system hooks as a substitute for access control. Protection measures can create crashes and false positives without preventing a determined reverse engineer.

## 10. Performance/quality gates

Set targets only after establishing baseline:

- P95 label placement deviation relative to owned-scene ground truth.
- P95 UI action acknowledgment latency.
- Count and percentage of overlapping annotations at 1080p and 1440p.
- Number of unknown/invalid labels that are correctly suppressed or marked.
- CPU/GPU render timing P50/P95/P99.
- Resource leaks across repeated open/close and device reset.
- Consistency of config after rapid toggles and reload.
- Number of uncontrolled crashes in the test lifecycle suite.

Keep four separate statements in each report:

1. **Implemented**
2. **Built**
3. **Offline verified**
4. **Verified in authorized live test**

They are not interchangeable.

## 11. Incremental review gates

- **P1:** Prototype and tokens reviewed (current PR).
- **P2:** Extract menu inventory + build visual component tests, no native writes.
- **P3:** Integrate presentation into an isolated WebView2 harness.
- **P4:** Migrate one section at a time; verify config bridge and persistence.
- **P5:** Generate owned-UE sample scenes; check annotations with recorded reference transforms.
- **P6:** Performance, accessibility, error and auth state QA.
- **P7:** Acceptance review against screenshots and signed-off test results.

No merging of an unfinished UI into the active overlay just to make screenshots look better.

## 12. Next agent instruction

Read [NEXT_AGENT_PHASE.md](./NEXT_AGENT_PHASE.md), then act on that small phase only.
