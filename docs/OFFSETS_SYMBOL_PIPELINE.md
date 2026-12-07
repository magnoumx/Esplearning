# Per-patch RVA migration — workflow

**Goal:** after a game patch, move only the RVAs that actually changed, using symbol names from the previous dump. No manual walk of GameAssembly unless a symbol was renamed or removed.

## Files

| File | Purpose |
|---|---|
| `tools/dump_robrun.ps1` | Find the game install and run Il2CppDumper into a dated folder. Never overwrites a dump. |
| `tools/migrate_rvas.py` | Stream old/new `script.json`, map `old RVA -> symbol -> new RVA`, patch only RVA values >= 1 MiB. |
| `offsets/robrun_offsets.json` | Field offsets + static-field global RVAs. Small values are struct offsets and are left alone. |
| `offsets/rva_catalog.json` | Function/static-global RVAs collected from reverse engineering. Descriptive labels; the real symbol is resolved through the old dump. |
| `offsets/migrations/YYYY-MM-DD_HHMMSS/` | Backup, `report.json`, `unresolved.txt`. |
| `dumps/YYYY-MM-DD_HHMMSS/` | A full Il2CppDumper output for one build, including `script.json` and `build.json`. |

## Dump naming rule

One dump per patch, named by the capture time, plus the hashes in `build.json`.
Never replace an existing `script.json`. The migration chain breaks if a dump is overwritten.

```powershell
powershell -ExecutionPolicy Bypass -File tools/dump_robrun.ps1 `
  -Dumper C:\Tools\Il2CppDumper\Il2CppDumper.exe
```

This creates `dumps/2026-12-07_153000/` with `script.json`, `dump.cs`, `fields.csv` and `build.json`.
Keep the folder even after the migration; it is the source of the *next* old-to-new chain.

## Migrate after a patch

1. Capture the new dump.
2. Dry-run first:

```powershell
python tools/migrate_rvas.py `
  --old dumps/2026-11-25_120000/script.json `
  --new dumps/2026-12-07_153000/script.json
```

3. Read `offsets/migrations/<stamp>/unresolved.txt`. That is the manual to-do list.
4. If the counts look right, apply:

```powershell
python tools/migrate_rvas.py `
  --old dumps/2026-11-25_120000/script.json `
  --new dumps/2026-12-07_153000/script.json `
  --write
```

5. Run the consistency check and rebuild:

```powershell
python tools/check_offsets.py
cd 2_src_port
build_port.bat
```

## What the tool does

- Streams `script.json` line by line (`"Address": N`, `"Name": "..."`); does not load 260 MB as JSON.
- Builds `old address -> symbol` and `new symbol -> address`.
- Walks `offsets/robrun_offsets.json` and `offsets/rva_catalog.json`.
- Updates only keys named `rva` / `address` / `va` whose value is >= 1 MiB (`--rva-floor`).
- Leaves struct field offsets below 1 MiB untouched.
- Handles VA-form dumps: if an address is above the image base, it also tries the RVA form.
- Writes `report.json` with moved/unchanged/fuzzy/unresolved counts and a backup of every replaced file.
- `--write` is required to modify anything; default is dry-run.

## Renamed symbols

A patch can rename a method without moving the code. The tool reports:

- `suggestions`: the closest new names with a similarity score.
- `reason = symbol renamed or removed` for the manual list.

Optional auto-accept, only after reviewing the suggestions:

```powershell
python tools/migrate_rvas.py ... --accept-fuzzy 0.92 --write
```

Use a high threshold. False matches silently point a feature at the wrong function.
Everything below the threshold stays unresolved and is re-reversed by hand.

## Unresolved list = work queue

`unresolved.txt` has one line per failed entry:

```text
label<TAB>old_rva<TAB>old_symbol<TAB>reason
```

Do not guess a replacement. For each line:

1. Check the new `dump.cs` for the old symbol or an obvious rename.
2. If renamed, add `"symbol": "New.Symbol"` to the catalog entry and rerun, or use the fuzzy report.
3. If removed, delete the reader/feature or replace it with a new supported method.
4. If the old address was never in the old script (native Unity function), the entry stays manual; native UnityPlayer RVAs are a separate module and need their own catalog.

## Native Unity functions

The pasted function list includes GameAssembly and native Unity functions. Only GameAssembly entries belong in `rva_catalog.json`.
Native UnityPlayer functions need a second catalog and a separate dump (`UnityPlayer.dll` symbol map); do not merge them into GameAssembly RVAs.

## Verification after migration

- `tools/migrate_rvas.py` report: `unresolved = 0` or an explicit reviewed list.
- `tools/check_offsets.py` passes for field offsets.
- Overlay builds.
- Live game: `0 players` becomes >0, ESP renders, no crash.
- Record the dump folder, report folder, commit SHA and live pids in `PROJECT_STATUS.md`.

## Integration into the agent mission

The next agent must:

1. Recover the working v1.3.0 object-scan fallback for class discovery first (see `PROJECT_STATUS.md`).
2. Use this pipeline for every new patch.
3. Keep `dumps/` and `offsets/migrations/` out of the shipped binary; they are development data.
4. Never edit RVAs by hand when a dump pair can resolve them.
