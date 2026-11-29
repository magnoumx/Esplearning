# SECRETS SCAN — 2026-11-30, Phase 00-D

Read-only pattern scan over the repository. No value below is a secret; no
secret was found in tracked source.

## Patterns searched

| Pattern | Result |
|---|---|
| `sk-…`, `ghp_…`, `gho_…`, `AKIA…`, `AIza…` | none |
| PEM private key blocks | none |
| `https://user:pass@host` in repo source | none (only TypeScript example URLs inside `vanta/**/node_modules/@types/node`) |
| `api_key` / `secret` / `password` / `token` in `.c/.cpp/.h/.py/.js/.json/.bat/.ps1` | SDK enum names and event-token identifiers only (`WebView2.h`, `EventToken.h`), plus prose in `1_run/plan.md` |

## Local files outside the repository (never to be published)

| Path | Content (by name only) |
|---|---|
| `C:\Nexus\key.txt` | licence key |
| `C:\Nexus\id.txt` | hardware identity cache |
| `C:\Nexus\CoreRR.cfg` | settings |
| `C:\Nexus\logs\` | runtime logs |

These are created at runtime by the application; they are outside the git tree
and were not read or printed.

## Ignored tree worth knowing

`vanta/` is 5.7 GB of Node project with `node_modules`, ignored by
`.gitignore` (`/vanta/`). It is not part of the product and must not be packaged
or scanned into a release.

## Conclusion

No credential is committed in the tracked source at `9094cc3`. The scan cannot
prove absence of secrets in binary payloads (`1_run/*.sys`, `*.exe`); those are
treated as opaque artefacts.
