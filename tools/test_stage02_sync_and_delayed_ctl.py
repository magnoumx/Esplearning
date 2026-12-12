"""Verify shared BR_Config mutation synchronization and delayed controller completions.

Exercises the real bridge lock/snapshot implementation and real
browser_request_current / delayed-controller guard extracted from
2_src_port/menu_webview.cpp.
"""
import pathlib
import subprocess
import tempfile

repository = pathlib.Path(__file__).resolve().parent.parent
source = (repository / '2_src_port/menu_webview.cpp').read_text(encoding='utf-8-sig')

bridge_start = source.index('/* Public menu bridge. */')
bridge_end = source.index('/* Menu thread lifecycle. */', bridge_start)
bridge_block = source[bridge_start:bridge_end]

guard_start = source.index('static UINT64 g_browser_generation;')
guard_end = source.index('static void recover_browser(void);', guard_start)
guard_block = source[guard_start:guard_end]

# Verify the exact delayed-controller guard exists in start_webview.
assert 'if (!browser_request_current(generation, owner)) {' in source
assert 'if (value) value->Close();' in source

harness = r'''
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <thread>
#include <vector>
#include "menu_bridge.h"

static HWND g_hwnd = NULL;
static volatile LONG g_quit = 0;

@@GUARD_BLOCK@@

@@BRIDGE_BLOCK@@

struct FakeController {
    std::atomic<int> close_calls{0};
    std::atomic<int> ready_calls{0};
    void Close() { close_calls.fetch_add(1); }
};

static FakeController* g_active_ctl = nullptr;

/* Mirrors start_webview's controller completion callback guard verbatim. */
static HRESULT simulate_controller_completion(
    HRESULT result, FakeController* value, UINT64 generation, HWND owner) {
    if (!browser_request_current(generation, owner)) {
        if (value) value->Close();
        return S_OK;
    }
    if (SUCCEEDED(result) && value) {
        g_active_ctl = value;
        value->ready_calls.fetch_add(1);
    }
    return S_OK;
}

static int test_concurrent_config_mutations() {
    BR_Config* cfg = br_get();
    std::atomic<bool> stop{false};
    std::atomic<long> torn_reads{0};
    std::atomic<long> snapshots{0};

    std::vector<std::thread> writers;
    for (int w = 0; w < 4; ++w) {
        writers.emplace_back([cfg, w, &stop]() {
            for (int iter = 0; iter < 12000; ++iter) {
                unsigned char v = (unsigned char)((w * 53 + iter) & 0xFF);
                int range = 25 + ((w * 37 + iter) % 400);
                br_config_lock_exclusive();
                cfg->color[0].rgb[0] = v;
                cfg->color[0].rgb[1] = v;
                cfg->color[0].rgb[2] = v;
                cfg->radar_range = range;
                cfg->esp_font = 8 + (range % 10);
                br_config_unlock_exclusive();
            }
        });
    }

    std::vector<std::thread> readers;
    for (int r = 0; r < 4; ++r) {
        readers.emplace_back([&stop, &torn_reads, &snapshots]() {
            BR_Config snap;
            while (!stop.load(std::memory_order_relaxed)) {
                br_config_snapshot(&snap);
                snapshots.fetch_add(1, std::memory_order_relaxed);
                unsigned char r0 = snap.color[0].rgb[0];
                if (snap.color[0].rgb[1] != r0 || snap.color[0].rgb[2] != r0) {
                    torn_reads.fetch_add(1);
                }
                if (snap.esp_font != 8 + (snap.radar_range % 10)) {
                    torn_reads.fetch_add(1);
                }
            }
        });
    }

    for (auto& t : writers) t.join();
    stop.store(true);
    for (auto& t : readers) t.join();

    bool ok = torn_reads.load() == 0 && snapshots.load() > 100;
    printf("%s concurrent_config_mutations snapshots=%ld torn=%ld\n",
           ok ? "PASS" : "FAIL", snapshots.load(), torn_reads.load());
    return ok ? 0 : 1;
}

static int test_delayed_successful_controllers() {
    int failures = 0;
    HWND win1 = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1001));
    HWND win2 = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x2002));

    /* Case 1: active current generation accepts controller without closing it. */
    g_hwnd = win1;
    InterlockedExchange(&g_quit, 0);
    g_browser_generation = 10;
    g_active_ctl = nullptr;
    FakeController live_ctl;
    simulate_controller_completion(S_OK, &live_ctl, 10, win1);
    bool c1 = (g_active_ctl == &live_ctl && live_ctl.ready_calls == 1 && live_ctl.close_calls == 0);
    printf("%s delayed_ctl_active_accepted\n", c1 ? "PASS" : "FAIL");
    failures += !c1;

    /* Case 2: delayed S_OK controller from previous generation after recovery/reopen is closed and ignored. */
    g_browser_generation = 11;
    FakeController stale_gen_ctl;
    simulate_controller_completion(S_OK, &stale_gen_ctl, 10, win1);
    bool c2 = (g_active_ctl == &live_ctl && stale_gen_ctl.ready_calls == 0 && stale_gen_ctl.close_calls == 1);
    printf("%s delayed_ctl_superseded_generation_closed\n", c2 ? "PASS" : "FAIL");
    failures += !c2;

    /* Case 3: delayed S_OK controller from previous HWND after window reopen is closed and ignored. */
    g_hwnd = win2;
    FakeController stale_hwnd_ctl;
    simulate_controller_completion(S_OK, &stale_hwnd_ctl, 11, win1);
    bool c3 = (g_active_ctl == &live_ctl && stale_hwnd_ctl.ready_calls == 0 && stale_hwnd_ctl.close_calls == 1);
    printf("%s delayed_ctl_previous_window_closed\n", c3 ? "PASS" : "FAIL");
    failures += !c3;

    /* Case 4: delayed S_OK controller arriving during shutdown (g_quit=1) is closed and ignored. */
    InterlockedExchange(&g_quit, 1);
    FakeController quitting_ctl;
    simulate_controller_completion(S_OK, &quitting_ctl, 11, win2);
    bool c4 = (g_active_ctl == &live_ctl && quitting_ctl.ready_calls == 0 && quitting_ctl.close_calls == 1);
    printf("%s delayed_ctl_during_shutdown_closed\n", c4 ? "PASS" : "FAIL");
    failures += !c4;

    return failures;
}

int main() {
    /* Seed coherent initial invariant before spawning readers. */
    BR_Config* cfg = br_get();
    br_config_lock_exclusive();
    cfg->color[0].rgb[0] = cfg->color[0].rgb[1] = cfg->color[0].rgb[2] = 42;
    cfg->radar_range = 150;
    cfg->esp_font = 8 + (150 % 10);
    br_config_unlock_exclusive();

    int f1 = test_concurrent_config_mutations();
    int f2 = test_delayed_successful_controllers();
    return (f1 || f2) ? 1 : 0;
}
'''.replace('@@GUARD_BLOCK@@', guard_block).replace('@@BRIDGE_BLOCK@@', bridge_block)

with tempfile.TemporaryDirectory(prefix='nexus-stage02-sync-') as directory:
    directory = pathlib.Path(directory)
    cpp = directory / 'sync_test.cpp'
    exe = directory / 'sync_test.exe'
    cpp.write_text(harness, encoding='utf-8')
    subprocess.run(['cl', '/nologo', '/W3', '/EHsc', '/MT', '/I', str(repository / '2_src_port'),
                    str(cpp), f'/Fo:{directory / "sync_test.obj"}', f'/Fe:{exe}'], check=True)
    raise SystemExit(subprocess.run([str(exe)]).returncode)
