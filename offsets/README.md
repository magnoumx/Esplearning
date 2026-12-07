# Offsets and symbol migration

- `robrun_offsets.json` — verified field offsets and static-field global RVAs.
- `rva_catalog.json` — function/global RVAs collected from analysis.
- `migrations/` — reports from `tools/migrate_rvas.py`; backups are local only.

Every game patch:

```powershell
# 1. new dated dump (never overwrite the old one)
powershell -ExecutionPolicy Bypass -File tools/dump_robrun.ps1 -Dumper C:\Tools\Il2CppDumper\Il2CppDumper.exe

# 2. dry-run
py -3 tools/migrate_rvas.py --old dumps/<old>/script.json --new dumps/<new>/script.json

# 3. apply reviewed moves
py -3 tools/migrate_rvas.py --old dumps/<old>/script.json --new dumps/<new>/script.json --write

# 4. verify
py -3 tools/check_offsets.py
```

`unresolved.txt` is the manual work queue. Values below 1 MiB are struct offsets and are left untouched.

Full guide: `docs/OFFSETS_SYMBOL_PIPELINE.md`.
