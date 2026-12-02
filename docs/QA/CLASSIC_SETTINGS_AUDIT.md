# Classic settings inventory and C03 classification

**Source:** `2_src_port/menu_v2.html` at `b152cab` (PR #6), real host DOM.
**Machine-readable inventory:** `docs/ui/evidence/classic/settings-inventory.json`
(197 controls, 193 settings keys, 21 colour wells, 9 Settings-tab + 6 Automation + 3 Base-scan controls).
**Classified list:** `docs/ui/evidence/classic/settings-classification.json`.
**Rule:** no setting was removed or defaulted differently. The three duplicate DOM controls
were removed; every setting key and default was retained. C02's footer cleanup remains.

## Categories used

- **Essential system invariant** — must work without an optional appearance switch.
- **User preference** — ordinary visual/feature choice, persisted by the existing host/UI.
- **Advanced preference** — numeric tuning, key binding or higher-risk aim/priority control.
- **Duplicate control** — a second DOM control bound to the same setting key.
- **Unsupported control** — visible control whose feature cannot work in this build.
- **Requires verification** — behaviour depends on live/partial data and has no live proof.

Counts after the dedupe: 147 user preferences, 42 advanced, **0 duplicate controls**,
3 essential mechanisms, 1 unsupported control, 1 requires verification. Gameplay controls are additionally
`NOT_TESTED` live in `FEATURE_MATRIX.md`; that does not make them removable.

## Application / appearance settings

| Setting / control | Current role | Class | Evidence / decision |
|---|---|---|---|
| Background animation | ambient `#app::before` animation | User preference | localStorage `nx.classic.appearance.v1`; reduced-motion overrides it |
| Panel opacity | 60–100 % card/glass alpha | User preference | CSS variables; persisted |
| UI scale | 85–100 % compact scale | User preference | transform scale; window unchanged; persisted |
| Reduced motion | disables ambient/panel transitions | User preference (accessibility) | also honours `prefers-reduced-motion` |
| Reset appearance | restores the four defaults | User preference action | never gates config Save/Load |
| Copy/import appearance code | four-key allowlist `bg,opacity,scale,motion` | User preference | no credentials, HWID, hotkeys or game settings |
| Save / Load (Configuration) | native `act:save` / `act:load` to `CoreRR.cfg` | **Essential system invariant** | must stay available regardless of appearance state |
| Clean environment | existing cleanup action, Environment tab | **Essential system invariant** | resource maintenance, not an optional visual switch |
| Session line / status pill / close | header shell | **Essential system invariant** (display/action) | session state and single live status |
| Footer shortcut hints | static F1 / Insert / End labels | **Requires verification** | keys are rebindable in Aim; static labels can become stale (proposal below) |

## Duplicate controls (implemented in this branch)

| Setting | Controls | Proposal |
|---|---|---|
| `radar_on` | Radar → "Radar enabled"; Radar → "Show radar" | **Done:** removed the second control; `radar_on` and its default are unchanged |
| `aa_target_clan` | Aim → Target clan members; Aim → Clan mates | **Done:** kept the class filter in "Who to target"; setting unchanged |
| `aa_target_police` | Aim → Target police coworkers; Aim → Police coworkers | **Done:** kept the class filter in "Who to target"; setting unchanged |

The settings stay; only the redundant DOM controls were removed. `scene_test --ui-test` now reports 193 keys, 0 drift.

## Unsupported / partial controls (proposed, NOT implemented)

| Control | Reason | Proposal |
|---|---|---|
| `show_name` | UI says remote names are not replicated in this build | Mark unsupported or hide until replication exists; do not change default `1` blindly |
| `show_health` | UI says local player only | Keep under verification until remote health is proven; do not remove |
| `hk_silent`, `show_fps_warn` | dead fields from `FEATURE_MATRIX.md`; no UI/reader | No control to remove; keep as schema debt |
| `player_list_range` | read by host, no UI binding | No control to remove |

## Advanced groups (proposed progressive disclosure, NOT implemented)

- Players: ESP/skeleton/name/weapon ranges, line width, cham opacity, free-cam speed,
  ESP priority, friend whitelist, hitbox and plot controls under a collapsible **Advanced**.
- Aim: FOV, smoothing, calibration, deadzone, prediction, trigger tuning, target classes,
  priority and key bindings under **Advanced**; keep the Aim master and mode visible.
- Radar: range, marker size and world markers under **Advanced**; keep the master visible.
- Settings: keep the four appearance controls and Save/Load visible; advanced appearance
  code import/export can stay in the compact action row.
- No default changes; `enabled=1` and all master-group defaults remain untouched.

## Reusable presentation components (design targets for the next phase)

Compact horizontal sub-tabs; one toggle switch with a single focus ring; range controls
with numeric output; colour wells with hex value; searchable preference filter; tooltip
beside icon rails; status pill; toast stack; collapsible advanced section; appearance
profile actions (save/load/reset/import/export). Existing CSS pieces are the source of
truth; do not introduce a second visual system.

## Verification state

- Appearance, Save/Load, persistence, focus, tooltips, shell layout and rollback were
  exercised in the real host (see `CLASSIC_SHELL_POLISH.md`).
- Gameplay settings remain `NOT_TESTED` live (no game session in this pass). No game
  setting, renderer, targeting, input or privileged code was changed.
