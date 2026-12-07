# P1 security fixes: worker rate limiter, auth JSON, APP-012 verdict, digest determinism

2026-12-08. Scope: the three open P1 findings (APP-003, APP-004, APP-008) plus the APP-012 verdict and the render-gate repair they surfaced. No game, driver, mapper, injection, or anti-cheat operation. No deployment was performed; `worker.js` changes are source-verified only.

## APP-003 — limiter binding mismatch

- Baseline: `worker.js handleVersionCheck` read `env.AUTH_KV`, but `wrangler.toml` binds only `RATE_LIMIT_KV`, so the limiter never ran.
- Fix: shared `checkRateLimit(env, clientIP)` reads `RATE_LIMIT_KV`; all five endpoint handlers call it. Missing binding is logged (`[RateLimit] RATE_LIMIT_KV binding missing`) and fails open so version/download endpoints stay reachable; key validation denies every request independently of the limiter (APP-002 unchanged).

## APP-004 — limiter race and window semantics

- Baseline: separate `kv.get` then `kv.put` let concurrent requests read the same count and overwrite each other's increment; every write renewed the TTL (sliding expiry).
- Fix: fixed window — the window index is part of the KV key (`rate_limit:<ip>:<window>`) and the TTL is 2x the window (7200 s), so a write can neither extend a window nor expire a key mid-window. A synchronous per-isolate `pending` counter increments before the first `await`, so same-isolate concurrency cannot lose increments; the total is written through after every request. KV read/write errors degrade to local-only counting (logged) instead of erroring the endpoint. All endpoints share the per-IP budget. Cross-isolate counts stay approximate (Workers KV is eventually consistent) — documented in-source; exact global enforcement needs the Cloudflare Rate Limiting binding or a Durable Object.

## APP-008 — auth reply JSON parsing

- Baseline: `json_str`/`json_bool`/`json_int` scanned the whole body by substring; `"maintenance":truexyz` read as true, a `"success"` token inside a message value authorized the session, and truncated values were accepted.
- Fix (`2_src_port/rr_auth.c`): one structural pass (`json_find` + `json_skip_string`/`json_skip_value`). Only real top-level members match; string values must terminate with valid escapes (`\uXXXX` hex checked); overlong values reject instead of truncating; bool/int tokens must end on a value boundary; a malformed token makes every member after it read absent (fail-closed: garbage cannot front-load a denial or smuggle a success). Absent still means denied by the caller.

## APP-012 — verdict: message authenticity unsupported at the WebView layer

Receiver verification cannot exist in this menu:

- The HTML document cannot hold the HMAC key (`menu_message_signing` derives it from native process entropy), so the page can unwrap the envelope (`menu_v2.html` dispatch) but can never verify it.
- Every inbound message is page-originated: `msg_cb` handles only `set`/`col`/`friend`/`act`/`auth`/`clean`/`dbg` from the trusted document; no native-minted inbound message exists, and `verify_message` has no callers.
- The WebView-channel boundary is APP-007's origin enforcement (documented passing). Entitlement authenticity is enforced where it is possible: the signed `rr_auth` reply layer (I-030, pinned-key fail-closed).

`wv_send` now logs `menu message signing failed; sending unsigned` once per process instead of downgrading the wire format silently.

## Render digest gate repair (found while verifying)

The port build failed the `[10/10] render digest gate`, broken since commit `1ba77d2`:

1. `build_scene_test.bat` LIBS lacked `advapi32.lib` while `rr_paths.c` gained `apply_dir_acl` (advapi32); the harness also never linked `rr_auth_test.obj`, so rr_auth's `#pragma comment(lib, "advapi32.lib")` never reached this link. Every build since `1ba77d2` ran with `SKIP_VERIFY=1`, so the broken gate was silent.
2. The "THE NEXUS" branding wave and licence heartbeat in `rr_draw.c draw_esp` read `GetTickCount()` directly, so every digest and golden image was wall-clock-unique (identical `cmds=` counts, different hashes per run). Added `draw_pin_anim_ms()` (same pattern as `draw_set_license_bypass`): the harness pins the animation clock; production keeps `GetTickCount()`.
3. Baselines re-recorded once for the live-verified intended render (HUD restyle commits `1ba77d2`/`6869b71`, previously never re-baselined).

## Verification

| Check | Command | Result |
|---|---|---|
| Worker limiter regression | `node tools/test_worker_ratelimit.mjs` | PASS — 8 groups, exit 0, no network calls |
| Worker denial regression (pre-existing) | `node tools/test_security_denials.mjs` | PASS — 5 denials + health, exit 0 |
| Auth JSON regression | `tools\build_test_auth_json.bat` | PASS — 51 checks over the real `rr_auth.c` `apply_reply`, exit 0 |
| Digest determinism | two consecutive `tools/verify_render.ps1` runs | identical per-case hashes both runs (`all` f6b71106b1a27e4a, `boxes` 81410c2b400a24b7, `skeleton` 69250f3d3594d27d) |
| Render gate after re-baseline | `tools/verify_render.ps1` | 10/10 digest cases match, 0 golden mismatches |
| Port build with gate active | `2_src_port\build_port.bat` | see PROJECT_STATUS 2026-12-08 entry |
| AIO + loader | `build_aio.bat`, `build_loader.bat` | see PROJECT_STATUS 2026-12-08 entry |

The worker limiter tests use an in-memory KV double with injected read/write failures; the auth harness compiles the real `rr_auth.c` with `RR_AUTH_ALLOW_UNSIGNED=1` (transition build) so unsigned replies reach the field checks exactly as they do live. Remaining limits: `worker.js` is not deployed (Cloudflare deployment is an owner action with the account credentials); cross-isolate rate-limit precision remains approximate by design; live-game behavior of the rebuilt binaries is not re-tested in this unit.
