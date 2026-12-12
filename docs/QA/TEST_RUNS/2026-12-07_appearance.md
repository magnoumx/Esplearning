# Standalone appearance studio — 2026-12-07

## Scope and changes

Added `design-preview/nexus-appearance.html`, `appearance.css`, `appearance.js`, local assets and README, plus `tools/test_appearance_profiles.mjs`. Updated the four permanent trackers. No shipping C/C++ source, native menu, game integration, driver, mapper, or injection path was changed or launched in this work unit.

The supplied design sheet informs the charcoal surfaces, restrained green/cyan accents, 2 px default corner frame, health/armor rails, 14 px annotation text, 12 px secondary text and compact spacing. The original embedded Nexus logo is preserved. The mannequin, example labels and object rows are fixed data. This preview does not establish agreement with any native renderer.

Implemented actual Character/Objects/Typography tab content; local font selection; color, size, stroke, opacity and visibility controls; compact/comfortable spacing; draggable and keyboard-movable name label with guides and 8 px snapping; bounded undo/redo; reversible presets/reset; validated browser persistence; appearance-only import/export and downloadable codes.

## Automated checks

`node --check design-preview/appearance.js` and `node tools/test_appearance_profiles.mjs` exited 0 after the final UI source edit. The latter checks the actual source validator and codec: 32 cases cover preset round trips, canonical field order, schema/type/color/dimension limits, malformed codes/UTF-8, oversize input and rejection of extra private/control fields. Static DOM checks pass for 61 unique IDs and associated labels/panels.

During development, a real UI failure exposed SVG symbol IDs colliding with Undo/Redo and the armor control. The DOM test reproduced duplicate IDs; prefixing all SVG symbols with `icon-` fixed the cause. The actual Undo/Redo buttons and armor checkbox were retested successfully afterward. This was a defect in the new preview, not a claim about an older shipping implementation.

## Browser interaction checks

Test URL: `http://127.0.0.1:30738/nexus-appearance.html`, ChatGPT in-app browser, Windows. A Python ThreadingHTTPServer binds only loopback and serves only `design-preview`. No game or native host was involved.

| Check | Result | Observed evidence |
|---|---|---|
| Tabs and keyboard navigation | VERIFIED | Distinct panels and headings; End selects Typography; tab ARIA state follows content |
| Colors, font and text size | VERIFIED | Green changed to #4ade80; Space Grotesk and 18 px selected; export and reload retained changes |
| Stroke, opacity and spacing | VERIFIED | Controls set 3 px, 40%, Comfortable; DOM styles/state reflect these values |
| Component visibility | VERIFIED | Name and armor hide; hiding both rails hides vitals; corner frame toggles; Reset restores defaults |
| Object detail controls | VERIFIED | Icons hide/restore; rarity and distance text disappear when unchecked |
| Pointer and keyboard placement | VERIFIED | Pointer drag yielded x=24/y=16; ArrowRight yielded x=8; position is snapped and bounded |
| Undo/Redo and presets | VERIFIED | Actual buttons reverse/reapply icon visibility; presets visibly change specimen; Reset restores Classic |
| Save/reload/import | VERIFIED | Modified appearance returns after reload; exported code restores it after Reset |
| Invalid import | VERIFIED | Extra fixture sessionToken field rejected with visible error; prior appearance retained |
| Download | VERIFIED | Actual downloaded nexus-appearance.txt read back; trimmed bytes equal the displayed export code |
| Clipboard | PARTIAL | Page write promise resolves, but independent browser clipboard API returned empty text; OS clipboard contents not verified |
| Responsive layout | VERIFIED | Widths 1440, 980, 420, 360 have scrollWidth equal clientWidth; labels within scene bounds; narrow navigation horizontal |
| Fonts and console | VERIFIED | document.fonts.status loaded; no captured console warnings/errors in final browser check |
| Forced colors/reduced motion | NOT TESTED | CSS provisions present; OS modes and runtime media emulation not exercised |
| Physical monitor DPI/native host | NOT TESTED | Browser viewport checks do not verify Windows per-monitor DPI or WebView integration |
| Full accessibility | NOT TESTED | Keyboard/focus semantics checked selectively; no complete accessibility certification |

## Evidence

`2026-12-07_appearance/desktop-character.jpg`, `desktop-objects.jpg`, `desktop-typography.jpg`; `character-1440.jpg`, `character-980.jpg`, `character-420.jpg`, `character-360.jpg`; `responsive-metrics.json`; `exported-appearance.txt`. Screenshots are actual browser captures, not generated designs. Source hashes are recorded in `source-hashes.json` in that directory.

## Rollback and remaining work

Pre-work tracker copies and HEAD are in `C:/Users/hgjk/AppData/Local/Temp/nexus-appearance-f53ped1x`. The prior historical prototype was saved there for comparison. The new page was not substituted for the shipping UI. Rollback this unit by removing only its added files after checking for subsequent edits and restoring only the corresponding tracker additions. Preserve all unrelated local changes; do not use a repository reset.

The native menu, native rendering stability, broader stage-02 races/resources, configuration protection migration and release gates remain open. This page does not implement all requested Layout Studio features: only the name label is draggable; generic multi-label positioning, named profile management, profile comparisons and native renderer agreement remain unimplemented. No full application build or stable-release claim is made for this static page.
