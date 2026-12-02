# Nexus Classic — presentation refinement and local QA

Base: qa/phase00-baseline @ 6d6ec605. The V4 experiment is not part of this change.

## Implementation

- Restores the original Nexus green visual identity and original logo/font declarations from the existing menu.
- Uses visual tokens from the provided ImGui reference (green palette, dark glass, 40×22 toggles, 140/220/360 ms motion, 40 ms stagger).
- Compact 56px icon rail, accessible names and tooltips, top icon strip below 440px.
- Compact header/footer, denser readable settings rows, single internal content scroll, two-column layout only when enough width is available.
- A subtle background gradient animation, with reduced-motion support.
- A dedicated Settings tab containing the existing Save and Load buttons. No new native action or protocol.
- Original JavaScript, setting bindings, fonts and logo retained by source comparison. The initial licence text no longer claims success before state arrives.

This is a presentation-only change to 2_src_port/menu_v2.html. Native host, F1 handling, renderer, authentication, privileged components and existing runtime actions are not modified. No new game-related controls or functionality are implemented.

## Local QA

1. Preserve the current working tree. Fetch the branch into an isolated worktree; do not reset local work or merge automatically. Review the single HTML diff against the baseline and any local UI changes.
2. Run the existing build in its supported user-mode environment. Open the normal menu host using the documented menu-only mode, not a privileged launcher.
3. Capture the actual 600×840 window and 420×700, 980×840 layouts where supported. Check 100/125/150% DPI, no horizontal page overflow, all icons accessible, readable labels, visible focus rings and compact footer.
4. Verify navigation, Settings tab, and existing Save/Load for ordinary test preferences in an isolated configuration. Test hide/reopen and focus in the UI host. Verify original V1 fallback.
5. Check background animation with reduced motion enabled and when the page is hidden. Measure menu-only CPU/GPU/frame-time impact, and disable the effect if it exceeds the baseline budget.
6. Do not port the sample's simulated FPS, random telemetry, fabricated notifications, or unsupported actions. No changes to game access, automation, anti-cheat, driver or mapper.
7. Report the actual build, screenshots, tests, evidence paths, failures, and SHA. Keep the branch unmerged until reviewed.

Source comparison is not a Windows build or a live verification. Do not report the application as stable on the basis of this change.
