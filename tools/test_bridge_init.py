"""Exercise concurrent callers of the actual menu configuration initializer.

Run from an MSVC developer environment. The delayed zero-fill makes early
publication deterministic without linking any game or browser subsystem.
"""
import pathlib
import subprocess
import sys
import tempfile

repository = pathlib.Path(__file__).resolve().parent.parent
source_path = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else repository / '2_src_port/menu_webview.cpp'
source = source_path.read_text(encoding='utf-8-sig')
start = source.index('/* Public menu bridge. */')
end = source.find('/* Menu thread lifecycle. */', start)
if end < 0:
    end = source.index('int br_start_login(void)', start)
initializer = source[start:end]
harness = r'''
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "menu_bridge.h"
static HANDLE start_gate;
static LONG failures;
static void delayed_zero(void* pointer, size_t size) {
    Sleep(100);
    memset(pointer, 0, size);
}
#undef ZeroMemory
#define ZeroMemory(pointer, size) delayed_zero(pointer, size)
INITIALIZER
static DWORD WINAPI read_defaults(void*) {
    WaitForSingleObject(start_gate, INFINITE);
    BR_Config* config = br_get();
    if (config->magic != BR_MAGIC || config->version != BR_VERSION)
        InterlockedIncrement(&failures);
#define CHECK_DEFAULT(field, initial, minimum, maximum) \
    if (config->field != initial) InterlockedIncrement(&failures);
    BR_SETTINGS(CHECK_DEFAULT)
#undef CHECK_DEFAULT
    return 0;
}
int main(void) {
    HANDLE threads[32];
    start_gate = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!start_gate) return 2;
    for (int i = 0; i < 32; ++i) {
        threads[i] = CreateThread(NULL, 0, read_defaults, NULL, 0, NULL);
        if (!threads[i]) return 2;
    }
    SetEvent(start_gate);
    if (WaitForMultipleObjects(32, threads, TRUE, 10000) != WAIT_OBJECT_0) return 2;
    for (int i = 0; i < 32; ++i) CloseHandle(threads[i]);
    CloseHandle(start_gate);
    printf("%s: 32 concurrent default reads, failures=%ld\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
'''.replace('INITIALIZER', initializer)

with tempfile.TemporaryDirectory(prefix='nexus-init-test-') as directory:
    directory = pathlib.Path(directory)
    cpp = directory / 'bridge_test.cpp'
    exe = directory / 'bridge_test.exe'
    cpp.write_text(harness, encoding='utf-8')
    subprocess.run(['cl', '/nologo', '/W3', '/EHsc', '/MT', '/I', str(repository / '2_src_port'),
                    str(cpp), f'/Fo:{directory / "bridge_test.obj"}', f'/Fe:{exe}'], check=True)
    raise SystemExit(subprocess.run([str(exe)]).returncode)
