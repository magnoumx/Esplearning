"""Check menu message thread affinity, ownership, and shutdown isolation.

The production dispatch block is compiled against a recording browser sink.
No browser or game is linked. Run in an x64 MSVC developer environment.
"""
import pathlib
import subprocess
import sys
import tempfile

repository = pathlib.Path(__file__).resolve().parent.parent
source_path = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else repository / '2_src_port/menu_webview.cpp'
source = source_path.read_text(encoding='utf-8-sig')
start = source.index('/* Public post for other modules:')
end = source.index('/* Integer setting fields', start)
dispatch = source[start:end]
if 'open_menu_posts' not in dispatch:
    dispatch += '\nstatic void open_menu_posts() {}\nstatic void close_menu_posts() {}\nstatic void drain_menu_posts() {}\n'

harness = r'''
#include <windows.h>
#include <cstdio>
#include <string>
#include <new>
#include <mutex>
#include <thread>
#include <vector>
static DWORD owner;
static LONG wrong_thread;
static std::mutex test_mutex;
static std::vector<std::string> received;
static void wv_send(const std::string& message) {
    if (GetCurrentThreadId() != owner) InterlockedIncrement(&wrong_thread);
    std::lock_guard<std::mutex> lock(test_mutex);
    received.push_back(message);
}
@@DISPATCH@@
static void produce(int id, int count) {
    for (int i = 0; i < count; ++i) {
        char text[64];
        snprintf(text, sizeof(text), "%d:%d", id, i);
        br_menu_post(text);
        memset(text, 'x', sizeof(text));
    }
}
int main() {
    owner = GetCurrentThreadId();
    MSG message;
    PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    open_menu_posts();
    std::vector<std::thread> producers;
    for (int id = 0; id < 8; ++id) producers.emplace_back(produce, id, 128);
    for (auto& thread : producers) thread.join();
    drain_menu_posts();
    bool affinity = wrong_thread == 0;
    bool complete = received.size() == 1024;
    int next[8]{};
    for (const auto& text : received) {
        int id = -1, sequence = -1;
        if (sscanf_s(text.c_str(), "%d:%d", &id, &sequence) != 2 ||
            id < 0 || id >= 8 || sequence != next[id]++) complete = false;
    }
    printf("%s UI_thread_affinity wrong_calls=%ld\n", affinity ? "PASS" : "FAIL", wrong_thread);
    printf("%s owned_payloads_and_producer_order count=%zu\n", complete ? "PASS" : "FAIL", received.size());
    size_t before = received.size();
    br_menu_post("pending-before-close");
    close_menu_posts();
    br_menu_post("posted-after-close");
    open_menu_posts();
    drain_menu_posts();
    bool isolated = received.size() == before;
    printf("%s shutdown_and_reopen_isolation\n", isolated ? "PASS" : "FAIL");
    close_menu_posts();
    for (int cycle = 0; cycle < 10; ++cycle) {
        open_menu_posts();
        received.clear();
        std::thread racing(produce, 0, 1024);
        close_menu_posts();
        racing.join();
        open_menu_posts();
        drain_menu_posts();
        if (!received.empty()) isolated = false;
        close_menu_posts();
    }
    printf("%s producer_shutdown_races\n", isolated ? "PASS" : "FAIL");
    return affinity && complete && isolated ? 0 : 1;
}
'''.replace('@@DISPATCH@@', dispatch)

with tempfile.TemporaryDirectory(prefix='nexus-dispatch-test-') as directory:
    directory = pathlib.Path(directory)
    cpp = directory / 'dispatch_test.cpp'
    exe = directory / 'dispatch_test.exe'
    cpp.write_text(harness, encoding='utf-8')
    subprocess.run(['cl', '/nologo', '/W3', '/EHsc', '/MT', str(cpp),
                    f'/Fo:{directory / "dispatch_test.obj"}', f'/Fe:{exe}', 'user32.lib'], check=True)
    raise SystemExit(subprocess.run([str(exe)]).returncode)
