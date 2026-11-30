# Agent Task: Visual System V2 — Phase UI-01 ONLY

This is the next instruction for the local development agent. **Do not implement subsequent phases in this session.**

## Identity

- Repository: \`magnoumx/Esplearning\`
- Source branch: \`qa/phase00-baseline\`
- Baseline reported by GitHub: \`24e9166ce37de608ab8d3a305ed7a45c28b02669\`
- Design review branch: \`design/nexus-visual-system-v2\`
- Design preview: \`design-preview/nexus-visual-v2.html\`
- Main spec: \`docs/OVERLAY_VISUAL_SYSTEM_V2.md\`

## Mandatory reading order

1. \`AGENTS.md\`, if present locally
2. \`MASTER_PLAN.md\`, if present locally
3. \`PROJECT_STATUS.md\`, if present locally
4. \`docs/OVERLAY_VISUAL_SYSTEM_V2.md\`
5. \`design-preview/nexus-visual-v2.html\`
6. \`README.md\`, \`BUILD.md\` and relevant source files

Local markdown agent files may not be tracked on GitHub. If present, read them but do not overwrite them.

## Safety and workspace

1. Confirm the local checkout and \`git status\`; do not discard uncommitted work.
2. Fetch remote branch heads. Verify the source SHA instead of assuming it did not change.
3. Use a clean working branch/worktree for the UI task; do not reset, force-push or merge automatically.
4. Do not run privileged drivers, mappers, protected-game diagnostics, or intrusive memory tools for this task.
5. Keep this task presentation-only. For alignment/replay verification use synthetic fixtures or an owned UE test arena.

## Scope for Phase UI-01

### UI-01A — Inventory

Enumerate every visible settings control in the current \`menu.html\`; identify:

- Semantic section
- Label and help text
- Config key from \`menu_bridge.h\`
- Default, minimum, maximum
- Native host protocol command
- User-visible acknowledgment behavior
- Any dependency on another setting
- Current keyboard and mouse behavior

Write \`docs/ui/UI_CONTROL_INVENTORY.md\`. Don't guess missing mappings; mark UNKNOWN and show evidence.

### UI-01B — Prototype inspection

Open \`design-preview/nexus-visual-v2.html\` in a real browser. Record desktop screenshots at ~1440px and ~980px, plus a narrow viewport. Test:

- Navigation across six sections
- Toggle visual states
- Density switch
- Preview opacity slider
- Reset behavior
- Keyboard focus outlines
- Readability on high-contrast and dim displays

Log defects instead of silently hiding them.

### UI-01C — Integration strategy (NO implementation yet)

Propose the **smallest safe migration** from the current HTML to the new design. Account for:

- \`state:\`, \`state!:\`, \`ack:\` and the WebView2 host contract
- Preserved config keys, compatibility and defaults
- Existing saved settings
- Browser/host error recovery
- Embedded resource size and offline font loading
- Keyboard shortcuts and accessibility
- Detailed migration rollback
- Existing icons and graphics assets, with licensing/provenance
- Static preview versus actual native host states

Create \`docs/ui/UI_MIGRATION_PLAN.md\` with numbered subtasks. Avoid rewriting a 900KB embedded menu in one commit.

### UI-01D — Test plan

Create \`docs/ui/UI_TEST_MATRIX.md\` with at least:

- Every visible control mapped to a native config key
- Immediate click feedback vs committed host state
- Rapid alternating toggles
- Out-of-order acknowledgments
- WebView page reload
- Save/load config
- Missing or corrupt config
- DPI / resizing
- Keyboard focus and shortcut conflicts
- Known, unknown and stale icon states
- Label collision at different annotation densities
- Source-data validation without invented object types
- Synthetic camera motion visual test

Mark live integration NOT TESTED until actually run.

### UI-01E — Report and stop

Update \`PROJECT_STATUS.md\` if present. Write a concise report:

- Git SHA before/after
- Files inspected
- Files added or modified
- Exact commands and tests run
- Screenshots captured
- Findings with P0/P1/P2 severity
- What is confirmed vs only suspected
- Test outcomes with evidence paths
- One recommended UI-02 implementation subtask

**Stop after Phase UI-01. Do not start implementation automatically.**

## Quality bar

- No unverified "fixed" or "all working".
- No generic ideas substituted for actual repository references.
- Do not mark a test passing unless it ran.
- No undocumented rewrites.
- No unauthorized game access, anti-cheat bypass, concealment, or targeting automation.
- Explain unfamiliar C++/WebView2 concepts for the user in short, concrete terms.
- Preserve the original menu while the migration plan is under review.
