# UI-01B — Prototype review (browser evidence)

**Prototype:** `design-preview/nexus-visual-v2.html` @ `design/nexus-visual-system-v2` (`6674c12`), opened from a temp copy so the worktree stayed untouched.
**Browser:** headless Chromium via the session browser tool; screenshots in `docs/ui/evidence/`.
**Date:** 2026-12-01.
**Scope:** presentation only. No native host, no game, no driver.

## Test log (all executed)

| # | Test | Action | Observed | Verdict |
|---|---|---|---|---|
| 1 | Navigation | clicked the 6 nav buttons | crumb and H1 change per section; `aria-selected`/active class move | PASS (headings only — see D-01) |
| 2 | Panel content per section | compared `.panel h2` before/after Characters and Objects | identical array `[Annotation preferences, Information hierarchy, Interaction contracts, Marker language, Meaningful statuses]` | FAIL as a page router — sections are headings, not pages |
| 3 | Object markers toggle | unchecked | all 4 `.sample-pin` get `hidden=true`, `display:none`; recheck restores `flex` | PASS |
| 4 | Distance labels toggle | unchecked | all `.sample-pin small` hidden | PASS |
| 5 | Expanded annotations | checked | pin padding `7px 9px` → `10px 12px`; no extra text shown | PASS but only padding (D-02) |
| 6 | Readable names | unchecked | checkbox flips; **no handler registered**; no DOM/visual change | FAIL (dead control) — D-03 |
| 7 | Panel density | Compact | `body.compact=true`; `.setting` min-height 62px → 49px; Comfortable restores | PASS |
| 8 | Overlay intensity | set 30% | label `30%`; pin opacity `0.35` (floor .35) | PASS |
| 9 | Overlay intensity | set 80% | label `80%`; pin opacity `0.8` | PASS |
| 10 | Reset preview | click | page reload; breadcrumb Overview; slider 55; compact false; 4 pins visible | PASS |
| 11 | Keyboard focus | Tab ×8 | focus ring `solid 2px rgb(98,229,140)` offset 3px on buttons; `:focus-visible` works | PASS |
| 12 | Narrow layout 420px | resize | app `display:block`; rail becomes horizontal; `scrollWidth 748` vs `clientWidth 392` → horizontal scroll | PASS with horizontal nav scroll |
| 13 | 980px layout | resize | `.columns` collapse to one column; right column becomes two-up grid (CSS @media 1100px) | PASS |
| 14 | Contrast (WCAG) | computed ratios | text 16.48, muted 7.74, accent 11.36, warning 9.95, danger 6.99, info 9.11, nav 7.32, **help text 4.37** | PASS except dim help text — D-04 |
| 15 | Dim display | `filter:brightness(.6)` screenshot | all text still legible; hierarchy holds | PASS (subjective, screenshot) |
| 16 | Forced colours | `emulateMediaFeatures(forced-colors:active)` | switches still `checked=true` but `background: rgb(0,0,0)`, knob `rgb(0,0,0)`; checked/unchecked visually identical | FAIL accessibility — D-05 |

## Defects

| ID | Severity | Finding | Evidence |
|---|---|---|---|
| D-01 | P1 (migration) | The six “sections” are one static page: only breadcrumb/H1/subtitle change. Panels are shared Overview content. Do not treat them as ready screens. | test 2; `preview-1440-characters.png` vs `preview-1440-overview.png` |
| D-02 | P2 | “Expanded annotations” only changes pin padding; the help text promises revealing secondary context. | test 5 |
| D-03 | P1 | “Readable names” switch has no listener. It is decorative today. | test 6; source has no `aria-label="Readable names"` handler |
| D-04 | P2 | Help text `--dim #6e8172` on `--surface #101713` = **4.37:1**, below WCAG AA 4.5 for 11px body text. | test 14 |
| D-05 | P1 (a11y) | Under Windows forced-colours the custom switch shows no checked state (both colours black). Needs a `@media (forced-colors: active)` block using `Highlight`/`ButtonText` and a visible knob or check. | test 16; `preview-1440-forced-colors.png` |
| D-06 | P2 | Nav `data-page` values are `Objects`/`System` while visible labels are “Objects & icons”/“System & access”; harmless now, but the migration must pick one identifier. | source + `observe` |
| D-07 | P2 | Prototype has no host bridge: every switch is local-only; “Reset preview” is `location.reload()` and would discard live host state if copied literally. | source script |
| D-08 | P2 | Sample markers/statuses are fabricated (`Door · Open`, `Sedan 21 m · parked`, “SAMPLE 04/04”). Must not be imported into production data paths. | source |

## What the prototype does well (measured)

- Semantic colour system: open/closed/vehicle/info are distinguishable and documented; contrast is strong except D-04.
- One-line labels with a single fact; density budget visible in the sample.
- Compact density actually reduces row height; keyboard focus is visible.
- No external assets or fonts: page is 24 KB, self-contained, offline-safe — a major improvement over the 905 KB production page with 807 KB of base64 fonts.

## Screenshots (exact paths)

| Path | What |
|---|---|
| `docs/ui/evidence/preview-1440-overview.png` | 1440×900 overview |
| `docs/ui/evidence/preview-980-overview.png` | 980×800, single-column |
| `docs/ui/evidence/preview-420-overview.png` | 420×900, block layout, horizontal rail |
| `docs/ui/evidence/preview-1440-characters.png` | after Characters click; panels unchanged (D-01) |
| `docs/ui/evidence/preview-1440-dim60.png` | 60% brightness simulation |
| `docs/ui/evidence/preview-1440-forced-colors.png` | forced-colours; switch state lost (D-05) |
| `docs/ui/evidence/prod-menu-1440-players.png` | current menu, Players |
| `docs/ui/evidence/prod-menu-1440-aim.png` | current menu, Aim |
| `docs/ui/evidence/prod-menu-980-aim.png` | current menu at 980 |
