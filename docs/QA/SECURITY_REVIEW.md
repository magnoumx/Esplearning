# SECURITY REVIEW — Phase 11, read-only

**Scope:** user-mode binaries, build scripts, configuration persistence, and a
read-only look at the privileged components. Nothing was loaded or executed
except the user-mode overlay and its offline harness.

## User-mode surface

| Item | Finding | Severity |
|---|---|---|
| Build scripts | `build_port.bat` elevates only to kill a running overlay (`taskkill` via `RunAs`); every other step is user-mode | P3 (by design) |
| Post-link hash stamp | `stamp_hash.ps1` writes a `.text` hash into the binary; the loader refuses a modified build. Means builds are **not bit-reproducible** | P3 (documented) |
| Config file | `CoreRR.cfg` is parsed with `sscanf`/`atoi` and clamped to `[min,max]` per key (`config_table.c`); unknown keys rejected. No unbounded copy in the key path | none found |
| Loader payloads | Payloads embedded from `1_run` at build time; a **missing** payload fails the build with `pack: cannot read <path>` (exit 1, tested). A **stale** payload still ships silently — content freshness is not checked | P2 (I-013, narrowed) |
| Secrets in tree | none found in tracked source (`SECRETS_SCAN.md`) | none |
| Runtime secrets | `C:\Nexus\key.txt`, `id.txt` outside the repository | none |
| Network | licence check to `tickets.thenexus.cc` (`rr_auth.c`), update URL `thenexus.cc`. No TLS pinning visible | P2 |
| Input | Low-level hooks, `WM_LBUTTONDOWN`, poller; 300 ms dedupe. Untested live | P2 |

## Privileged surface (read-only, not executed)

| Item | Finding | Severity |
|---|---|---|
| `driver.sys` (WmPort) | 13 IOCTLs including **write**, **allocate**, **process unlink/relink**, **thread context**, **mouse injection**. Unlink/relink is the "stealth" surface explicitly excluded from new work | P1 if loaded outside an isolated VM |
| `RTCore64.sys` | Known vulnerable driver (arbitrary physical write) shipped as a mapping carrier | P1 if loaded |
| Mapper | `kdmapper` build + 40 checked-in intermediates containing local paths | P3 |
| Signing | Not verified (no `signtool verify` run) | UNKNOWN |
| Driver copies | Three byte-identical `driver.sys` under three names | P3 (I-017) |

## Recommendations (no code changed in this phase)

1. Keep driver/mapper out of the user-mode release pipeline (they already are).
2. Add a payload freshness check: loader build fails if `1_run/RobRunPort.exe`
   is older than `2_src_port/rr_esp.c` (closes the stale half of I-013).
3. Remove the mapper build intermediates (I-018).
4. Decide whether the TLS endpoint should be pinned.
