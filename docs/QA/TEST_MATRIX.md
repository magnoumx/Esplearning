# TEST MATRIX — scenario × subsystem × environment

**Status:** Phase 00-C. Rows are tests that exist; empty cells are gaps, not passes.

| Scenario | Projection | Frame timing | Pose | Renderer | UI | Lifecycle |
|---|---|---|---|---|---|---|
| 14 synthetic scenes (`rr_scene.c`) | `--proj-test` | via harness | `--pose-test` windows | `--digest` ×10 | — | — |
| Delivery plans (5) | — | gap counters | — | — | — | — |
| Shipped binary self-test | ✓ | ✓ | ✓ | ✓ | config round-trip only | window+D3D init |
| Rapid UI toggles | — | — | — | — | **NOT BUILT** | — |
| Device lost/resize | — | — | — | **NOT BUILT** | — | — |
| Start/stop × 100 | — | — | — | — | — | **NOT BUILT** |
| Owned UE arena live | — | — | — | — | — | — |

Environment column is implicit: every existing row is OFFLINE or INTEGRATION.
No row is LIVE.
