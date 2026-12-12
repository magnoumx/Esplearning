/* Host-only resource sampling for the standalone WebView regression harness. */
#include <psapi.h>
#include <processsnapshot.h>
#include <map>
#pragma comment(lib, "psapi.lib")

static bool resource_handle_types(FILE* log, int cycle, const char* stage) {
    HPSS snapshot = nullptr;
    DWORD status = PssCaptureSnapshot(GetCurrentProcess(),
        PSS_CAPTURE_HANDLES | PSS_CAPTURE_HANDLE_BASIC_INFORMATION, 0, &snapshot);
    if (status != ERROR_SUCCESS) { printf("FAIL handle_snapshot error=%lu\n", status); return false; }
    HPSSWALK marker = nullptr;
    status = PssWalkMarkerCreate(nullptr, &marker);
    std::map<std::wstring, unsigned> counts;
    if (status == ERROR_SUCCESS) {
        PSS_HANDLE_ENTRY entry{};
        while ((status = PssWalkSnapshot(snapshot, PSS_WALK_HANDLES, marker,
                                         &entry, sizeof(entry))) == ERROR_SUCCESS) {
            std::wstring type = entry.TypeName && entry.TypeNameLength
                ? std::wstring(entry.TypeName, entry.TypeNameLength / sizeof(wchar_t)) : L"Unknown";
            ++counts[type];
        }
    }
    DWORD marker_status = marker ? PssWalkMarkerFree(marker) : ERROR_SUCCESS;
    DWORD free_status = PssFreeSnapshot(GetCurrentProcess(), snapshot);
    if (status != ERROR_NO_MORE_ITEMS || marker_status || free_status) {
        printf("FAIL handle_walk error=%lu marker=%lu free=%lu\n", status, marker_status, free_status);
        return false;
    }
    // Record type counts only. No object names, addresses, credentials, or dumps.
    for (const auto& count : counts)
        fprintf(log, "%d,%s,%ls,%u\n", cycle, stage, count.first.c_str(), count.second);
    fflush(log);
    return !ferror(log);
}

static bool resource_sample(FILE* log, int cycle, const char* stage, DWORD origin) {
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    DWORD handles = 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&memory,
                              sizeof(memory)) ||
        !GetProcessHandleCount(GetCurrentProcess(), &handles) ||
        !GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return false;
    ULARGE_INTEGER k{}, u{};
    k.LowPart = kernel.dwLowDateTime; k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime; u.HighPart = user.dwHighDateTime;
    fprintf(log, "%d,%s,%lu,%lu,%lu,%lu,%llu,%llu,%llu\n", cycle, stage,
            GetTickCount() - origin, handles,
            GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS),
            GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS),
            (unsigned long long)memory.PrivateUsage,
            (unsigned long long)memory.WorkingSetSize,
            k.QuadPart + u.QuadPart);
    fflush(log);
    return !ferror(log);
}

static int run_resource_probe(int cycles) {
    char path[MAX_PATH];
    sprintf_s(path, "%s\\probe-handle-types.csv", test_home);
    FILE* log = nullptr;
    if (fopen_s(&log, path, "w") || !log) return 2;
    fprintf(log, "cycle,stage,type,count\n");
    int failures = 0;
    for (int cycle = 0; cycle < cycles; ++cycle) {
        DWORD before = 0, after = 0;
        failures += !GetProcessHandleCount(GetCurrentProcess(), &before);
        failures += !resource_handle_types(log, cycle, "probe");
        failures += !GetProcessHandleCount(GetCurrentProcess(), &after);
        printf("INFO snapshot_probe=%d handles_before=%lu handles_after=%lu\n", cycle, before, after);
        Sleep(25);
    }
    if (fclose(log)) ++failures;
    printf("RESULT probe_failures=%d no_browser_created=1\n", failures);
    return failures ? 1 : 0;
}

static int run_menu_resources(bool settings, int cycles) {
    char path[MAX_PATH];
    if (sprintf_s(path, "%s\\resources.csv", test_home) < 0) return 2;
    FILE* log = nullptr;
    if (fopen_s(&log, path, "w") || !log) return 2;
    FILE* types = nullptr;
    sprintf_s(path, "%s\\handle_types.csv", test_home);
    if (fopen_s(&types, path, "w") || !types) { fclose(log); return 2; }
    FILE* settled = nullptr;
    sprintf_s(path, "%s\\settled.csv", test_home);
    if (fopen_s(&settled, path, "w") || !settled) { fclose(types); fclose(log); return 2; }
    fprintf(log, "cycle,stage,elapsed_ms,handles,gdi,user,private_bytes,working_set_bytes,cpu_100ns\n");
    fprintf(settled, "cycle,stage,elapsed_ms,handles,gdi,user,private_bytes,working_set_bytes,cpu_100ns\n");
    fprintf(types, "cycle,stage,type,count\n");
    DWORD origin = GetTickCount();
    int failures = !resource_sample(log, -1, "baseline", origin);
    failures += !resource_handle_types(types, -1, "baseline");
    for (int cycle = 0; cycle < cycles && !failures; ++cycle) {
        DWORD started = GetTickCount();
        if (settings ? br_start_menu() : br_start_login()) { ++failures; break; }
        HWND window = nullptr;
        while (!window && GetTickCount() - started < 5000) {
            EnumWindows(find_owned_window, (LPARAM)&window);
            Sleep(20);
        }
        if (window)
            original_proc = (WNDPROC)SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)test_proc);
        bool ready = window && wait_state(window, 15, 11, 20000);
        printf("%s resource_cycle=%d mode=%s ready_ms=%lu\n", ready ? "PASS" : "FAIL",
               cycle, settings ? "settings" : "login", GetTickCount() - started);
        failures += !ready;
        if (ready) {
            failures += !resource_sample(log, cycle, "ready", origin);
            Sleep(1000);
            failures += !resource_sample(log, cycle, "idle", origin);
            if (cycle % 3 == 2) {
                SendMessageW(window, TEST_COMMAND, 3, 0);
                bool recovered = wait_state(window, 15, 11, 20000) != 0;
                printf("%s resource_recovery_cycle=%d\n", recovered ? "PASS" : "FAIL", cycle);
                failures += !recovered;
            }
        }
        br_stop_menu();
        // Only inspect UI-owned globals after the thread handle was reaped.
        bool joined = g_thread == nullptr;
        bool closed = joined && !IsWindow(window) && !g_wv && !g_ctl && !g_env &&
                      !g_mouse_hook && !g_login_key_hook && !g_posts;
        printf("%s resource_shutdown_cycle=%d thread_joined=%d\n",
               closed ? "PASS" : "FAIL", cycle, joined);
        failures += !closed;
        Sleep(1000);
        failures += !resource_sample(log, cycle, "closed", origin);
        failures += !resource_handle_types(types, cycle, "closed");
        navigation_hooked = 0;
        fflush(stdout);
    }
    if (!failures) {
        failures += !resource_sample(settled, cycles, "closed", origin);
        Sleep(5000);
        failures += !resource_sample(settled, cycles, "settled_5s", origin);
        failures += !resource_handle_types(types, cycles, "settled_5s");
        printf("INFO resource_settling_5s\n"); fflush(stdout);
        Sleep(25000);
        failures += !resource_sample(settled, cycles, "settled_30s", origin);
        failures += !resource_handle_types(types, cycles, "settled_30s");
    }
    if (fclose(settled)) ++failures;
    if (fclose(types)) ++failures;
    if (fclose(log)) ++failures;
    printf("RESULT resource_failures=%d cycles_requested=%d\n", failures, cycles);
    return failures ? 1 : 0;
}
