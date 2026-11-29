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
