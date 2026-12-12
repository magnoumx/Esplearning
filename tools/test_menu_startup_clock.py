"""Compile the menu's actual deadline expressions with a controlled Windows clock.

Run in an MSVC developer environment. An optional source path supports checking
the saved baseline. This exercises clock arithmetic, without starting WebView2.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

source_path = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else
                           '2_src_port/menu_webview.cpp')
source = source_path.read_text(encoding='utf-8-sig')
initializer = re.search(r'g_page_started\s*=\s*GetTickCount\(\);', source)
declaration = 'DWORD ' + initializer.group() if initializer else None
if not declaration:
    initializer = re.search(r'DWORD shown_at\s*=\s*[^;]+;', source)
    declaration = initializer.group() if initializer else None
condition = re.search(r'if\s*\((!g_page_ready[^\n]+15000)\)', source)
if not initializer or not condition:
    raise SystemExit('Menu deadline expressions missing. Review the test seam.')

harness = r'''
#include <stdio.h>
typedef unsigned long DWORD;
static DWORD fake_now;
static DWORD GetTickCount(void) { return fake_now; }
#define SUCCEEDED(value) ((value) >= 0)
static int expired(DWORD start, DWORD elapsed, int ready, int failed) {
    fake_now = start;
    INITIALIZER
    DWORD now = start + elapsed;
    int g_page_ready = ready;
    long g_start_error = failed ? -1 : 0;
    return CONDITION;
}
int main(void) {
    const DWORD starts[] = { 100, 120000, 0xFFFFFFF8UL };
    unsigned int i;
    for (i = 0; i < sizeof(starts) / sizeof(starts[0]); ++i) {
        DWORD start = starts[i];
        if (expired(start, 0, 0, 0) || expired(start, 14999, 0, 0) ||
            expired(start, 15000, 0, 0) || !expired(start, 15001, 0, 0) ||
            expired(start, 15001, 1, 0) || expired(start, 15001, 0, 1)) {
            fprintf(stderr, "FAIL: deadline at uptime %lu\n", start);
            return 1;
        }
    }
    puts("PASS: startup deadlines at three uptimes, including DWORD wrap");
    return 0;
}
'''.replace('INITIALIZER', declaration).replace('CONDITION', condition.group(1))

with tempfile.TemporaryDirectory(prefix='nexus-clock-test-') as directory:
    directory = pathlib.Path(directory)
    c_path = directory / 'clock_test.c'
    exe_path = directory / 'clock_test.exe'
    c_path.write_text(harness, encoding='ascii')
    subprocess.run(['cl', '/nologo', '/W4', str(c_path),
                    f'/Fo:{directory / "clock_test.obj"}', f'/Fe:{exe_path}'], check=True)
    raise SystemExit(subprocess.run([str(exe_path)]).returncode)
