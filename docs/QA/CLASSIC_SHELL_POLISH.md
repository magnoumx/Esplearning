# Classic shell polish — QA and next design gate

Base: Classic commit 432c396. This is a CSS-only title/status bar polish; all existing HTML, JavaScript and native behavior are unchanged. The original logo and green brand are retained. The Windows build and screenshots have not been executed for this change.

## Shell acceptance

- Title bar: logo, brand, actual session and connection status, close button. No unrelated actions.
- Footer: compact status and existing shortcut hints, with truncation rather than overflow.
- No header or footer overlap at 420, 600 and 980 CSS pixels.
- Verify actual shipped WebView2 DPI at 100%, 125%, 150%; temporary test builds alone do not close the DPI issue.
- Verify contrast, keyboard focus, reduced-motion and animation cost. Keep existing fallback.
- Use a supported ordinary user-mode UI test host; no protected-game or privileged operations.

## Next design task: owned-game HUD editor

Develop the layout editor in a separate authorized game-development project.
Use a compact category tab strip, left property inspector, right character preview, accessible color/size controls, drag labels with snap guides, reset layout, and undo/redo. The preview displays the owned project's own sample character and metadata, with explicit source status. Use the same design tokens as Classic and a 600px stacked/narrow layout. Do not connect it to the protected game's runtime or automation.

## Settings audit

Classify ordinary interface settings as invariant, user preference, advanced, duplicate, or unsupported. Never remove a control just because it was enabled in a screenshot. Confirm ownership, user override, persistence and compatibility before consolidating controls. Keep appearance sharing allowlisted and exclude credentials and game-control data.

## Release status

Do not claim stable on build success alone. Open issues from 432c396: shipped DPI, menu-only reopen and V1 scrolling at 150%. Record exact commands, screenshots, failures and rollback. No changes to renderer, targeting, input automation, game data, privileged code or auth.
