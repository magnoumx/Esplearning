# PHASE 06 — settings contract (WebView2 layer)

**Status:** the pure settings layer is verified. The WebView2 transport itself
is **not** tested (needs a live window); that part is recorded as a gap.

## What was done

`br_config_set` / `br_config_get` and the key→field table lived inside
`rr_esp.c`, the Win32 application file, so the offline harness could not reach
them. They moved to `2_src_port/config_table.c` (98 lines, no Windows calls) and
gained introspection: `br_config_count/key/range`.

Two defects surfaced during the move, both in the extraction itself:

1. `cfg_path` / `cfg_save_at` / `cfg_load_at` were sliced out with the table and
   had to be restored; the overlay failed to link until they were.
2. `cfg_save_at` iterated the table directly, so it broke once the table moved.
   It now uses `br_config_count/key/get`, which is also one less place that knows
   the struct layout.

## Verified (`scene_test --ui-test`, in the build gate)

```
keys=161 clamped_checks=322 roundtrip_checks=161 unknown=1 propagated=6/6 drift=0
RESULT OK
```

| Assertion | Count | Result |
|---|---|---|
| Every key clamps below its minimum | 161 | pass |
| Every key clamps above its maximum | 161 | pass |
| Every key reads back what was written | 161 | pass |
| Unknown key rejected (`set`→0, `get`→−1) | 1 | pass |
| Child switch wakes its master (player/world/loot/radar/aim/look) | 6 | pass |
| 2 000 random writes, none outside range | 2 000 | 0 drift |

Log: `TEST_RUNS/2026-11-30_config_contract.log`. Config round-trip through the
file format is separately covered by `--selftest` (39 checks).

## Not verified

| Item | Why |
|---|---|
| `ack:` sequencing, `state!` ordering, `get:` polling | live WebView2 message loop |
| Rapid toggle / double-click dedupe (300 ms window) | needs real input events |
| Reload after renderer crash (`Wv2FailCb`) | needs a WebView2 host |
| `menu.html` ↔ `NxMenu.html` canonical choice | ISSUES I-012, owner decision |

These require launching `RobRunPort.exe --menu`, which was not done in this
unit. Marked NOT_TESTED, not PASS.
