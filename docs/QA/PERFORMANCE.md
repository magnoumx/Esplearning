# PERFORMANCE — measured, not claimed

**Status:** Phase 00 baseline only. Numbers come from
`TEST_RUNS/2026-11-30_perf.log` and `BASELINE.md`.

## Measured (offline harness, CPU draw submission)

| Layer | avg ms | max ms |
|---|---|---|
| all | 2.788 | 9.798 |
| labels | 1.983 | 7.752 |
| boxes | 0.564 | 3.292 |

40 ticks, 1920×1080, 835 projected / 765 culled entities, RTX 3060 laptop.

## Measured (today's optimisation, A/B in one binary)

Text layout/width cache: `labels` 5.213 → 2.836 ms (1.84×), `all` 9.157 →
5.347 ms (1.71×), median of 5 runs. `PHASE7_TEXT_PIPELINE.md`.

## Not measured yet

GPU present interval, composition latency, device-lost recovery, memory growth,
UI message latency, sustained load. Phases 05, 06, 07, 10.
