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

## Local validation — 2026-12-02

**Branch:** `design/nexus-classic-refinement` · **before:** `f75dd294` ·
**after:** the commit containing this section.
**Build:** `cd 2_src_port && cmd /c build_port.bat` → `BUILD_OK`, render
gate `10/10`, 0 C4013 (three accepted pre-existing warnings).
**Environment:** Windows 11 10.0.26300, 2560×1440 at 125 % system scale,
WebView2 158.0.4370.45; host launched with `--menu --nohide` from
`classic-wt`. System `CoreRR.cfg` was backed up before the Save/Load test and
restored afterwards.

### Added in this pass

- Settings → Appearance: background animation toggle, panel opacity
  (60–100 %), compact UI scale (85–100 %), reduced motion, reset, appearance
  code export/import. Persisted under `localStorage["nx.classic.appearance.v1"]`.
- Appearance code is exactly four keys (`bg`, `opacity`, `scale`, `motion`);
  import clamps ranges and rejects non-object JSON. No credentials, tokens,
  HWID or game settings are included.
- Entry animation no longer owns `transform`, so the UI scale can apply;
  scaled hit forwarding divides the host fraction by the active scale.
- Icon rail tooltips open beside the icon; at ≤440 px the rail buttons shrink
  to 32 px so all eleven tabs (including Settings) fit at 150 % DPI.
- Settings keeps the existing Configuration Save/Load card and its native
  `act:save` / `act:load` actions.

### Observed results

| Check | Result | Evidence |
|---|---|---|
| 600 × 840 host | `innerWidth/Height` 600×840, `devicePixelRatio` 1, document scrollWidth 600 = clientWidth 600 | `docs/ui/evidence/classic/host-600-window.png`, `host-600-players.png`, `host-600-settings.png` |
| 125 % DPI | temporary host build with `--force-device-scale-factor=1.25`: 480×672 CSS, DPR 1.25, no horizontal overflow | `host-125-players.png` |
| 150 % DPI | temporary host build with `--force-device-scale-factor=1.5`: 400×560 CSS, DPR 1.5, rail 400/400, Settings icon right edge 376 < 400 | `host-150-players.png`, `host-150-settings.png` |
| 420 × 700 layout | scrollWidth 420 = clientWidth 420; top icon rail; footer keeps F1 only | `layout-420-settings.png` |
| 980 × 840 layout | scrollWidth 980 = clientWidth 980; two-column settings | `layout-980-settings.png` |
| Appearance controls | opacity 60 → card `rgba(14,25,17,.416)`; scale 90 → app rect 540×756; reduced motion → `animationName=none`; background off hides ambient animation | observed via CDP, `host-600-compact-90.png` |
| Persistence | set `{"bg":false,"opacity":70,"scale":95,"motion":true}`, kill/relaunch host → same store, datasets and controls restored | observed via CDP |
| Import validation | valid code applied; `not json` leaves the modal open and storage unchanged | observed via CDP |
| Export dialog | read-only code, Copy/Close; no native action needed | `appearance-code-modal.png` |
| Tooltip | label appears beside the Settings icon | `host-600-tooltip.png` |
| Save/Load | with `enabled` off, Save wrote `enabled=0`; toggling on and Load restored off; backup restored and Load returned on | observed via CDP + `C:\Nexus\CoreRR.cfg` |
| Animation cost | 31 ms CPU / 6 s with animation, 31 ms off, 0 ms reduced motion; ~145 rAF/s | measured with `Get-Process.TotalProcessorTime` |
| V1 fallback | `menu_v2=0` loads `Nexus — Overlay`; legacy pages preserved | `v1-fallback-150.png` |

### Remaining problems / limits

- The shipped host still pins `--force-device-scale-factor=1`; a real 125 %
  session therefore lays out at 600 CSS px (the page is not physically
  enlarged). The 125/150 % images above come from **temporary QA builds** with
  that one browser argument changed; the host source was restored afterwards.
  Deciding whether to ship host-side DPI rasterisation is left to review.
- UI scale is compact-only (85–100 %). At 90 % the native window is unchanged,
  so the scaled app leaves a dark margin on the right/bottom. Values above
  100 % were removed because WebView2 clips the transformed root.
- The menu-only host does not register the F1 menu hotkey. Close hides the
  window and relaunching restores it with persisted preferences; hide/show via
  F1 still needs the full overlay or a game session. Full overlay without a
  game did not expose the menu, so that path is **BLOCKED** in this pass.
- V1 fallback is intentionally untouched: at 150 % its legacy horizontal tab
  strip scrolls and clips labels. Classic itself has no clipped labels.
- No automated Classic UI suite was added; layout, tooltip, appearance and
  persistence checks were driven through CDP against the real WebView2 host.

### Rollback

- Classic → V2 default: `menu_v2=1` (default).
- Classic → V1: `menu_v2=0`; verified title and page load.
- V4 (`menu_v4`) is independent and remains off in this branch.
