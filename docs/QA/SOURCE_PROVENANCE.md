# SOURCE PROVENANCE — where version-dependent values come from

**Status:** Phase 00-C initial. Nothing here is verified against a running game.

## Layout offsets

| File | Producer | Version key | Verification |
|---|---|---|---|
| `offsets/robrun_offsets.json` | `tools/gen_offsets.py` | none recorded in the JSON header at time of writing | NOT_TESTED — see Phase 08 |
| `offsets/robrun_sdk_offsets.json` | `tools/sdk_offsets.py` | none recorded | NOT_TESTED |
| `offsets/robrun_rig.json` | `tools/audit_unityentry_offsets.py` | none recorded | NOT_TESTED |
| `2_src_port/robrun_offsets.h` | generated from the JSON above | compiled constant | build confirms presence, not correctness |

The generated header is compiled evidence that the *mechanism* works; it is not
evidence that the offsets match any game build.

## Hard-coded structure offsets (examples, not exhaustive)

`rr_game.c` contains numeric reads such as camera `+0x48/+0x54`, mesh header
`+0x10/+0x38`, plot `_plots` `0xE8`, container inventory `0x168`, container
`IsEmpty` `0x38`. Each is an IL2CPP layout assumption. None is checked by an
automated test; a mismatch shows up as wrong values, not a crash.

**Phase 08 rule:** every such constant must get a provenance row (build ID,
source of truth, extractor, date) or be marked BLOCKED.

## Projection convention

`rr_project` (rr_render.c) documents right-handed world, +y up, degrees FOV as
*vertical*, NDC ±1.2 cull. The offline test asserts self-consistency; it does
not prove the game uses the same convention (that needs the owned-arena phase).

## Third-party internals

Rob Run / Unity internals are third-party. Under `MASTER_PLAN.md` §1.5 they stay
BLOCKED for *new* derivation; existing values are inventory only.

## Phase 08 — machine-checked consistency

`tools/check_offsets.py` compares the generated header with its JSON:

| Rule | Result at `00a0525` |
|---|---|
| 49 JSON fields present in the header with the same value | 49/49 pass |
| GameAssembly SHA-256 and metadata version in the header | match |
| Header macros with a JSON record | 49 of 53 |
| Header macros without any provenance | **4**, allowlisted in `offsets/allowlist.txt` |

The four unprovenanced macros are hand-added to a file whose first line says
"GENERATED ... Do not edit":

| Macro | Value | Used by |
|---|---|---|
| `RR_OFF_WORLD_VEHICLES` | 0x60 | `rr_game.c:7236` — **live code** |
| `RR_OFF_VWORLD_PARTIES` | — | no reader found |
| `RR_OFF_PARTIES_BY_ENTITY` | — | no reader found |
| `RR_OFF_PARTY_ENTITIES` | 0x10 | no reader found |

Recorded as ISSUES I-020. They cannot be verified without the original dump, so
the allowlist documents them instead of pretending they are proven. Any **new**
unprovenanced macro fails the check.

## What remains BLOCKED

The generator needs `types.csv`, `fields.csv`, `methods.csv`, `manifest.json`
and the matching `GameAssembly.dll` (dump path in the JSON header:
`C:\Users\hgjk\VantaLab\dumpcsv`). None of those inputs is in the repository, so
the JSON itself cannot be regenerated or re-verified here. Third-party internals
stay BLOCKED per `MASTER_PLAN.md` §1.5.

## Phase 09 hardening

`tools/check_offsets.py` now validates three sources:

1. `offsets/robrun_offsets.json` against the generated header (as before);
2. `robrun_offsets.h` comments (`Class.field`) against the dump by (class, field);
3. `robrun_sdk_offsets.h` comments, same rule, with property-name folding
   (`<X>k__BackingField`, `_x`, `_X`, `_x_1`).

Result at `2026-11-30`: 53/53 generated offsets match, 0 dump mismatches,
0 field-name drifts, 7 macros whose comment names a Cinemachine/Vector3 struct
rather than an IL2CPP field (reported as `UNVERIFIED_CLASS`, not a failure).

Three real defects were found and fixed by this check:

| Macro | Was | Dump |
|---|---|---|
| `RR_OFF_GAME_MODEL` | 0xD0 (BuiltInModel) | 0xD8 |
| `RR_OFF_CAR_ENGINE` | 0x38 (VehicleModel.Engine) | 0xF8 |
| `RR_OFF_WEM_PLOTS` | 0xE8 | 0x150 |
