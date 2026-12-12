"""Test actual menu start/stop APIs against a deliberately delayed worker.

Run in an MSVC developer environment. No browser, game, or external service is
linked. An optional source path permits checking the saved pre-fix host.
"""
import pathlib
import subprocess
import sys
import tempfile

repository = pathlib.Path(__file__).resolve().parent.parent
source_path = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else repository / '2_src_port/menu_webview.cpp'
source = source_path.read_text(encoding='utf-8-sig')
marker = '/* Menu thread lifecycle. */'
start = source.index(marker) if marker in source else source.index('int br_start_login(void)')
end = source.index('void br_request_toggle(void)', start)
api = source[start:end]
harness = r'''
#include <windows.h>
#include <stdio.h>
#include <string.h>
static HANDLE g_thread, release_worker;
static DWORD g_thread_id;
static volatile LONG g_quit, worker_count;
static int g_login_mode, g_login_done;
static char g_hwid_hint[32];
static HWND g_hwnd;
static HHOOK g_mouse_hook, g_login_key_hook;
static void menu_log(const char* stage, HRESULT error) {
    printf("log: %s error=%08lX\n", stage, (unsigned long)error);
}
static int rr_auth_hwid(char* out, size_t capacity) {
    strcpy_s(out, capacity, "OFFLINE-TEST"); return 1;
}
static DWORD WINAPI menu_thread(void*) {
    MSG message;
    PeekMessageW(&message, NULL, WM_USER, WM_USER, PM_NOREMOVE);
    InterlockedIncrement(&worker_count);
    WaitForSingleObject(release_worker, INFINITE);
    return 0;
}
@@LIFECYCLE@@
static bool wait_count(LONG expected) {
    DWORD start = GetTickCount();
    while (InterlockedCompareExchange(&worker_count, 0, 0) < expected &&
           GetTickCount() - start < 3000) Sleep(10);
    return InterlockedCompareExchange(&worker_count, 0, 0) >= expected;
}
int main(void) {
    release_worker = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!release_worker || br_start_menu() || !wait_count(1)) return 2;
    HANDLE original = NULL;
    if (!DuplicateHandle(GetCurrentProcess(), g_thread, GetCurrentProcess(), &original,
                         0, FALSE, DUPLICATE_SAME_ACCESS)) return 2;
    DWORD original_id = GetThreadId(original);
    br_stop_menu();
    bool retained = g_thread && GetThreadId(g_thread) == original_id;
    printf("%s retained_pending_thread\n", retained ? "PASS" : "FAIL");
    int restart = br_start_login();
    Sleep(200);
    bool refused = restart != 0 && worker_count == 1;
    printf("%s refused_overlapping_restart workers=%ld\n", refused ? "PASS" : "FAIL", worker_count);
    SetEvent(release_worker);
    if (WaitForSingleObject(original, 5000) != WAIT_OBJECT_0) return 2;
    /* Let any incorrectly created baseline worker finish before the next case. */
    if (g_thread) WaitForSingleObject(g_thread, 5000);
    LONG previous = worker_count;
    ResetEvent(release_worker);
    bool started = br_start_menu() == 0 && wait_count(previous + 1);
    printf("%s restarted_after_exit workers=%ld\n", started ? "PASS" : "FAIL", worker_count);
    SetEvent(release_worker);
    br_stop_menu();
    bool cleared = g_thread == NULL;
    printf("%s reaped_finished_thread\n", cleared ? "PASS" : "FAIL");
    CloseHandle(original);
    CloseHandle(release_worker);
    return retained && refused && started && cleared ? 0 : 1;
}
'''.replace('@@LIFECYCLE@@', api)

with tempfile.TemporaryDirectory(prefix='nexus-thread-test-') as directory:
    directory = pathlib.Path(directory)
    cpp = directory / 'lifecycle_test.cpp'
    exe = directory / 'lifecycle_test.exe'
    cpp.write_text(harness, encoding='utf-8')
    subprocess.run(['cl', '/nologo', '/W3', '/EHsc', '/MT', str(cpp),
                    f'/Fo:{directory / "lifecycle_test.obj"}', f'/Fe:{exe}', 'user32.lib'], check=True)
    raise SystemExit(subprocess.run([str(exe)]).returncode)
