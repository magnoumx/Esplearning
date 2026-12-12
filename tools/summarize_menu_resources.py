"""Summarize host-only WebView lifecycle samples without diagnosing leaks.

Usage: py -3 tools/summarize_menu_resources.py resources.csv [cycles=12]
The first two cycles are warmup. Output is JSON; invalid/incomplete data fails.
"""
import csv
import json
from pathlib import Path
import statistics
import sys

path = Path(sys.argv[1])
cycles = int(sys.argv[2]) if len(sys.argv) > 2 else 12
if cycles < 4:
    raise SystemExit('At least four cycles required')
with path.open(newline='', encoding='utf-8-sig') as stream:
    rows = list(csv.DictReader(stream))
for row in rows:
    for key in row:
        if key != 'stage':
            row[key] = int(row[key])
    if any(row[key] < 0 for key in row if key not in ('stage', 'cycle')):
        raise SystemExit('Negative resource value')
if len(rows) != 1 + 3 * cycles or rows[0]['stage'] != 'baseline':
    raise SystemExit('Incomplete resource samples')
for cycle in range(cycles):
    group = rows[1 + 3 * cycle:4 + 3 * cycle]
    if [row['stage'] for row in group] != ['ready', 'idle', 'closed'] or any(
            row['cycle'] != cycle for row in group):
        raise SystemExit('Unexpected cycle ordering')
for previous, current in zip(rows, rows[1:]):
    if current['elapsed_ms'] < previous['elapsed_ms'] or current['cpu_100ns'] < previous['cpu_100ns']:
        raise SystemExit('Non-monotonic timing sample')
closed = [row for row in rows if row['stage'] == 'closed' and row['cycle'] >= 2]
summary = {'source': str(path), 'cycles': cycles, 'warmup_cycles': 2,
           'duration_ms': rows[-1]['elapsed_ms'], 'scope': 'host process only',
           'closed_after_warmup': {}}
for key in ('handles', 'gdi', 'user', 'private_bytes', 'working_set_bytes'):
    values = [row[key] for row in closed]
    summary['closed_after_warmup'][key] = {
        'first': values[0], 'last': values[-1], 'min': min(values), 'max': max(values),
        'delta': values[-1] - values[0]}
cpu = []
for cycle in range(cycles):
    ready, idle = rows[1 + 3 * cycle:3 + 3 * cycle]
    elapsed = idle['elapsed_ms'] - ready['elapsed_ms']
    if elapsed <= 0:
        raise SystemExit('Invalid idle interval')
    cpu.append((idle['cpu_100ns'] - ready['cpu_100ns']) / (elapsed * 100))
summary['idle_cpu_percent_one_core'] = {
    'median': statistics.median(cpu), 'min': min(cpu), 'max': max(cpu)}
print(json.dumps(summary, indent=2))
