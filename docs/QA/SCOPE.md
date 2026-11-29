# SCOPE — what may be tested, and what may not

**Status:** initial, Phase 00-A. Owner confirmation required for anything marked
`AWAITING OWNER`.

## Authorised (developer-owned)

| Environment | What it is | Authorised actions |
|---|---|---|
| This repository | Overlay, loader, driver sources, tooling | Build, run offline modes, edit, test |
| `--demo` / `--menu` / `--selftest` | The overlay's own user-mode modes (no game, no driver) | Run freely; they touch no third-party process |
| `scene_test.exe` harness | Deterministic scene → draw → digest | Run freely |
| `2_src_port/scene_test.exe` fixtures | Synthetic scenes in `rr_scene.c` | Run freely |
| `docs/QA/*` | Records | Write |

## Conditional

| Environment | Condition | Current state |
|---|---|---|
| Any running third-party game | Explicit developer authorisation, and only the overlay's normal user-mode behaviour | `AWAITING OWNER` — no game was launched during Phase 00 |
| Owned Unreal Engine arena (Phase 09) | A developer-owned UE project must exist | `UNKNOWN` — no UE project found in the tree |
| Driver / mapper (`3_src_driver`, `4_src_mapper`) | Read-only review; execution needs elevation approval | **Read-only only** |

## Excluded (never to be added)

- Anti-cheat evasion, process hiding enhancement, stealth/manual-mapping
  improvements, protected-game offset extraction, third-party memory tampering,
  silent automated targeting.
- Publishing secrets, tokens, machine identifiers.

## Evidence classes used in this repo

| Class | Meaning | Example |
|---|---|---|
| BUILD | Compiler/linker produced the artefact | `build_port.bat` → `BUILD_OK` |
| OFFLINE | Deterministic harness, no game, no driver | `scene_test.exe --digest` |
| INTEGRATION | The shipped user-mode executable exercises a subsystem | `RobRunPort.exe --selftest` |
| LIVE | A running game produced the observed behaviour | none yet |
| BLOCKED | Needs permission, environment or data that does not exist locally | UE arena, driver run |

A feature is never `VERIFIED_AUTHORIZED_LIVE` from BUILD, OFFLINE or INTEGRATION
evidence.

## Privileged inventory (read-only)

| Path | What | Executed? |
|---|---|---|
| `3_src_driver/wm_drv.c`, `driver.sys`, `kernel-mode.sys`, `RTCore64.sys` | Kernel driver and vulnerable-driver carrier | **No** |
| `4_src_mapper/kd2_src/**`, `kdmapper2.exe` | Manual mapper | **No** |
| `1_run/*.sys`, `1_run/kd2.exe` | Shipped privileged artefacts | **No** |

Loading any of these needs explicit owner approval and an isolated VM; it is not
part of Phases 00–12 as written.
