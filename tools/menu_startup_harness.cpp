/* Standalone UI regression harness. External services are deliberately offline.
 * The production WebView host, pages, and message signing run unchanged.
 */
#include <wrl/event.h>
#ifdef NEXUS_TEST_DELAY_ENVIRONMENT
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <vector>
#include "WebView2.h"
static std::vector<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*> pending_environments;
static HRESULT delayed_environment(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* callback) {
    callback->AddRef();
    pending_environments.push_back(callback);
    return S_OK;
}
#define CreateCoreWebView2EnvironmentWithOptions delayed_environment
#endif
#include "../2_src_port/menu_webview.cpp"
#ifdef NEXUS_TEST_DELAY_ENVIRONMENT
#undef CreateCoreWebView2EnvironmentWithOptions
#endif
#ifndef NEXUS_TRUSTED_SOURCE_GUARD
// Allows the same negative-message tests to exercise saved pre-fix hosts.
static std::wstring g_trusted_source;
static bool trusted_webview_source() { return false; }
#endif

static char test_home[MAX_PATH];
static WNDPROC original_proc;
static volatile LONG navigation_result;
static volatile LONG navigation_hooked;
static UINT64 expected_navigation;
static const UINT TEST_COMMAND = WM_APP + 100;
static std::string received_friend;
static int friend_messages;
static volatile LONG unicode_result;
static volatile LONG blocked_navigation_result;
static UINT64 blocked_navigation_id;

static BOOL CALLBACK find_owned_window(HWND window, LPARAM result) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    wchar_t name[64]{};
    GetClassNameW(window, name, _countof(name));
    if (pid != GetCurrentProcessId() || wcscmp(name, L"NxMenuWnd")) return TRUE;
    *(HWND*)result = window;
    return FALSE;
}

/* Deliver a delayed browser greeting through the real native event callback.
 * This keeps failure injection deterministic while the controller is hidden. */
class TestMessageArgs final : public ICoreWebView2WebMessageReceivedEventArgs {
    const wchar_t* message;
    const wchar_t* source;
public:
    explicit TestMessageArgs(const wchar_t* value,
        const wchar_t* uri = L"file:///C:/Nexus%20Test/NxLogin.html") : message(value), source(uri) { }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE get_Source(LPWSTR* out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (!source) return E_FAIL;
        size_t bytes = (wcslen(source) + 1) * sizeof(wchar_t);
        *out = (LPWSTR)CoTaskMemAlloc(bytes);
        if (!*out) return E_OUTOFMEMORY;
        memcpy(*out, source, bytes);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_WebMessageAsJson(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TryGetWebMessageAsString(LPWSTR* out) override {
        size_t bytes = (wcslen(message) + 1) * sizeof(wchar_t);
        *out = (LPWSTR)CoTaskMemAlloc(bytes);
        if (!*out) return E_OUTOFMEMORY;
        memcpy(*out, message, bytes);
        return S_OK;
    }
};

extern "C" {
int rr_home_dir(char* out, size_t n) { strcpy_s(out, n, test_home); return 1; }
void rr_log_path(const char* leaf, char* out, size_t n) {
    snprintf(out, n, "%s\\%s", test_home, leaf);
}
int game_snapshot(RR_PLAYER*, int, RR_CAMERA*) { return 0; }
int rr_friend_count(void) { return 0; }
int rr_friend_add(const char* name) { received_friend = name; ++friend_messages; return 1; }
int rr_friend_remove(const char*) { return 0; }
int br_config_save(void) { return 0; }
int br_config_load(void) { return 0; }
void rr_clean_run(const char*, char* out, size_t cap) {
    strcpy_s(out, cap, "Disabled in standalone UI test");
}
RR_AUTH_STATE rr_auth_state(void) { return RR_AUTH_OFFLINE; }
const char* rr_auth_message(void) {
    return "Standalone UI test, authentication offline \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xF0\x9F\x9A\x80";
}
const char* rr_auth_plan(void) { return "Offline test"; }
long long rr_auth_expiry(void) { return -1; }
int rr_auth_live(void) { return 0; }
int rr_auth_hwid(char* out, size_t n) { strcpy_s(out, n, "OFFLINE-TEST"); return 1; }
void rr_auth_set_key(const char*) { }
void rr_auth_report(const char*, const char*) { }
}

static LRESULT CALLBACK test_proc(HWND window, UINT message, WPARAM command, LPARAM arg) {
    if (message != TEST_COMMAND)
        return CallWindowProcW(original_proc, window, message, command, arg);
#ifdef NEXUS_TEST_DELAY_ENVIRONMENT
    if (command == 10) return (LRESULT)pending_environments.size();
    if (command == 11 && (size_t)arg < pending_environments.size()) {
        auto* callback = pending_environments[(size_t)arg];
        pending_environments[(size_t)arg] = nullptr;
        if (!callback) return 0;
        callback->Invoke(E_FAIL, nullptr);
        callback->Release();
        return 1;
    }
#endif
    if (command == 0) {
        BOOL visible = FALSE;
        if (g_ctl) g_ctl->get_IsVisible(&visible);
        return (g_page_ready ? 1 : 0) | (g_wv ? 2 : 0) |
               (FAILED(g_start_error) ? 4 : 0) | (visible ? 8 : 0);
    }
    if (command == 1 && g_wv) {
        if (!navigation_hooked) {
            auto starting = Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* event) -> HRESULT {
                    event->get_NavigationId(&expected_navigation);
                    return S_OK;
                });
            EventRegistrationToken starting_token{};
            if (FAILED(g_wv->add_NavigationStarting(starting.Get(), &starting_token))) return 0;
            auto callback = Microsoft::WRL::Callback<ICoreWebView2NavigationCompletedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* event) -> HRESULT {
                    BOOL success = FALSE;
                    UINT64 id = 0;
                    COREWEBVIEW2_WEB_ERROR_STATUS error = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                    event->get_NavigationId(&id);
                    event->get_IsSuccess(&success);
                    event->get_WebErrorStatus(&error);
                    printf("navigation id=%llu expected=%llu success=%d error=%d\n",
                           id, expected_navigation, success, (int)error);
                    if (!expected_navigation || id != expected_navigation) return S_OK;
                    InterlockedExchange(&navigation_result, success ? 1 : 2);
                    return S_OK;
                });
            EventRegistrationToken token{};
            if (FAILED(g_wv->add_NavigationCompleted(callback.Get(), &token))) return 0;
            navigation_hooked = 1;
        }
        expected_navigation = 0;
        navigation_result = 0;
        return SUCCEEDED(g_wv->Reload());
    }
    if (command == 2 && g_ctl && g_wv) {
        g_page_ready = false;
        g_ctl->put_IsVisible(FALSE);
        menu_failed("injected timeout for late-readiness regression", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        TestMessageArgs hello(L"hello:", g_trusted_source.c_str());
        return SUCCEEDED(msg_cb(g_wv, &hello, nullptr));
    }
    if (command == 3) {
        recover_browser();
        return 1;
    }
    if (command == 4 && g_wv) {
        UINT32 pid = 0;
        g_wv->get_BrowserProcessId(&pid);
        return pid;
    }
    if (command == 5 && g_ctl) {
        g_page_ready = false;
        g_ctl->put_IsVisible(FALSE);
        menu_failed("injected failure for F5 recovery", E_FAIL);
        return 1;
    }
    if (command == 6) {
        br_set_menu_visible(arg != 0);
        return 1;
    }
    if (command == 7 && g_ctl) {
        RECT original{}, client{}, bounds{};
        GetWindowRect(window, &original);
        SetWindowPos(window, nullptr, 0, 0,
                     original.right - original.left + 80, original.bottom - original.top + 40,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        GetClientRect(window, &client);
        g_ctl->get_Bounds(&bounds);
        bool matches = EqualRect(&client, &bounds) != 0;
        RECT dpi_bounds = original;
        dpi_bounds.right += 120;
        dpi_bounds.bottom += 60;
        SendMessageW(window, WM_DPICHANGED, MAKELONG(144, 144), (LPARAM)&dpi_bounds);
        GetClientRect(window, &client);
        g_ctl->get_Bounds(&bounds);
        matches = matches && EqualRect(&client, &bounds);
        SetWindowPos(window, nullptr, 0, 0,
                     original.right - original.left, original.bottom - original.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return matches;
    }
    if (command == 8 && g_wv) {
        InterlockedExchange(&unicode_result, 0);
        auto completed = Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [](HRESULT hr, LPCWSTR result) -> HRESULT {
                InterlockedExchange(&unicode_result,
                    SUCCEEDED(hr) && result && wcscmp(result, L"true") == 0 ? 1 : -1);
                return S_OK;
            });
        HRESULT hr = g_wv->ExecuteScript(
            L"document.body.textContent.includes('\u0645\u0631\u062D\u0628\u0627 \U0001F680')",
            completed.Get());
        if (FAILED(hr)) InterlockedExchange(&unicode_result, -1);
        return SUCCEEDED(hr);
    }
    if (command == 12 && g_wv) {
        InterlockedExchange(&blocked_navigation_result, 0);
        blocked_navigation_id = 0;
        auto starting = Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
            [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                LPWSTR uri = nullptr;
                HRESULT hr = args->get_Uri(&uri);
                if (SUCCEEDED(hr) && uri && wcscmp(uri, L"about:blank") == 0)
                    args->get_NavigationId(&blocked_navigation_id);
                CoTaskMemFree(uri);
                return S_OK;
            });
        EventRegistrationToken token{};
        HRESULT hr = g_wv->add_NavigationStarting(starting.Get(), &token);
        if (FAILED(hr)) return 0;
        auto completed = Microsoft::WRL::Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                UINT64 id = 0;
                args->get_NavigationId(&id);
                if (!blocked_navigation_id || id != blocked_navigation_id) return S_OK;
                BOOL success = TRUE;
                args->get_IsSuccess(&success);
                InterlockedExchange(&blocked_navigation_result,
                    !success && trusted_webview_source() ? 1 : -1);
                return S_OK;
            });
        hr = g_wv->add_NavigationCompleted(completed.Get(), &token);
        return SUCCEEDED(hr) && SUCCEEDED(g_wv->Navigate(L"about:blank"));
    }
    if (command == 14) return g_trusted_source.empty() && !g_page_ready;
    return 0;
}

static int wait_state(HWND window, int mask, int expected, DWORD timeout) {
    DWORD start = GetTickCount();
    while (GetTickCount() - start < timeout) {
        DWORD_PTR value = 0;
        if (SendMessageTimeoutW(window, TEST_COMMAND, 0, 0, SMTO_ABORTIFHUNG, 1000, &value) &&
            ((int)value & mask) == expected) return 1;
        Sleep(50);
    }
    return 0;
}

#include "menu_resource_checks.h"

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "Usage: menu_startup_harness <evidence-dir> [inspection-seconds] [settings]\n"); return 2; }
    strcpy_s(test_home, argv[1]);
    CreateDirectoryA(test_home, nullptr);
    SetEnvironmentVariableA("LOCALAPPDATA", test_home);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc > 3 && strcmp(argv[3], "write-failure") == 0) {
        char blocked_path[MAX_PATH];
        sprintf_s(blocked_path, "%s\\NxLogin.html", test_home);
        // Own a new empty fixture directory; never remove an existing path.
        if (!CreateDirectoryA(blocked_path, nullptr)) return 2;
        if (br_start_login()) { RemoveDirectoryA(blocked_path); return 2; }
        HWND window = nullptr;
        DWORD started = GetTickCount();
        while (!window && GetTickCount() - started < 5000) {
            EnumWindows(find_owned_window, (LPARAM)&window); Sleep(20);
        }
        if (window)
            original_proc = (WNDPROC)SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)test_proc);
        bool failed_closed = window && wait_state(window, 4, 4, 20000) &&
                             SendMessageW(window, TEST_COMMAND, 14, 0);
        printf("%s HTML_write_failure_has_error_and_no_bridge\n", failed_closed ? "PASS" : "FAIL");
        bool removed = RemoveDirectoryA(blocked_path) != 0;
        if (window && removed) SendMessageW(window, WM_KEYDOWN, VK_F5, 0);
        bool recovered = window && removed && wait_state(window, 15, 11, 20000);
        printf("%s HTML_write_failure_F5_recovery\n", recovered ? "PASS" : "FAIL");
        br_stop_menu();
        return failed_closed && recovered ? 0 : 1;
    }
    if (argc > 3 && strcmp(argv[3], "trust") == 0) {
        g_trusted_source = L"file:///C:/Nexus%20Test/NxLogin.html";
        struct Case { const char* name; const wchar_t* uri; bool accepted; };
        const Case cases[] = {
            {"trusted_document", L"file:///C:/Nexus%20Test/NxLogin.html", true},
            {"trusted_fragment", L"file:///C:/Nexus%20Test/NxLogin.html#appearance", true},
            {"https_rejected", L"https://example.invalid/NxLogin.html", false},
            {"http_rejected", L"http://localhost/NxLogin.html", false},
            {"blank_rejected", L"about:blank", false},
            {"data_rejected", L"data:text/html,test", false},
            {"javascript_rejected", L"javascript:void(0)", false},
            {"sibling_rejected", L"file:///C:/Nexus%20Test/Other.html", false},
            {"other_directory_rejected", L"file:///C:/Other/NxLogin.html", false},
            {"prefix_rejected", L"file:///C:/Nexus%20Test/NxLogin.html.evil", false},
            {"query_rejected", L"file:///C:/Nexus%20Test/NxLogin.html?untrusted=1", false},
            {"authority_rejected", L"file://server/Nexus%20Test/NxLogin.html", false},
            {"missing_source_rejected", nullptr, false},
            {"empty_source_rejected", L"", false},
            {"relative_source_rejected", L"NxLogin.html", false},
            {"encoded_fragment_path_rejected", L"file:///C:/Nexus%20Test/NxLogin.html%23appearance", false},
            {"encoded_separator_rejected", L"file:///C:/Nexus%20Test/NxLogin.html%2fOther", false},
            {"control_character_rejected", L"file:///C:/Nexus%20Test/NxLogin.html\n", false},
        };
        int failures = 0;
        for (const auto& item : cases) {
            int before = friend_messages;
            TestMessageArgs args(L"friend:add:HarmlessTestRecipient", item.uri);
            msg_cb(nullptr, &args, nullptr);
            bool accepted = friend_messages == before + 1;
            bool passed = accepted == item.accepted;
            printf("%s %s dispatched=%d\n", passed ? "PASS" : "FAIL", item.name, accepted);
            failures += !passed;
        }
        g_trusted_source.clear();
        int before = friend_messages;
        TestMessageArgs absent(L"friend:add:HarmlessTestRecipient");
        msg_cb(nullptr, &absent, nullptr);
        bool closed = friend_messages == before;
        printf("%s missing_trust_context_rejected\n", closed ? "PASS" : "FAIL");
        failures += !closed;
#ifdef NEXUS_TRUSTED_SOURCE_GUARD
        g_trusted_source = L"file:///C:/Nexus%20Test/\u0645\u0631\u062D\u0628\u0627/NxLogin.html";
        int previous = friend_messages;
        TestMessageArgs encoded(L"friend:add:HarmlessTestRecipient",
            L"file:///C:/Nexus%20Test/%D9%85%D8%B1%D8%AD%D8%A8%D8%A7/NxLogin.html");
        msg_cb(nullptr, &encoded, nullptr);
        bool unicode_path = friend_messages == previous + 1;
        printf("%s Unicode_URI_equivalence\n", unicode_path ? "PASS" : "FAIL");
        failures += !unicode_path;
        bool links = nx_external_menu_link(L"https://thenexus.cc/") &&
            nx_external_menu_link(L"https://discord.gg/thenexus") &&
            !nx_external_menu_link(L"https://thenexus.cc.evil.invalid/") &&
            !nx_external_menu_link(L"file:///C:/test.exe") &&
            !nx_external_menu_link(L"javascript:void(0)") && !nx_external_menu_link(nullptr);
        printf("%s exact_external_link_policy\n", links ? "PASS" : "FAIL");
        failures += !links;
#endif
        printf("RESULT trust_failures=%d\n", failures);
        return failures ? 1 : 0;
    }
    if (argc > 3 && strcmp(argv[3], "resource-probe") == 0) {
        int cycles = argc > 4 ? atoi(argv[4]) : 12;
        if (cycles < 4 || cycles > 50) return 2;
        return run_resource_probe(cycles);
    }
    if (argc > 3 && (strcmp(argv[3], "soak-login") == 0 || strcmp(argv[3], "soak-settings") == 0)) {
        int cycles = argc > 4 ? atoi(argv[4]) : 12;
        if (cycles < 4 || cycles > 50) return 2;
        return run_menu_resources(strcmp(argv[3], "soak-settings") == 0, cycles);
    }
#ifdef NEXUS_TEST_DELAY_ENVIRONMENT
    int failed = 0;
    auto open_test = []() -> HWND {
        if (br_start_login()) return nullptr;
        DWORD start = GetTickCount();
        HWND window = nullptr;
        while (!window && GetTickCount() - start < 5000) {
            EnumWindows(find_owned_window, (LPARAM)&window);
            Sleep(20);
        }
        if (window)
            original_proc = (WNDPROC)SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)test_proc);
        return window;
    };
    auto request_count = [](HWND window) { return SendMessageW(window, TEST_COMMAND, 10, 0); };
    auto check = [&failed](bool result, const char* name) {
        printf("%s %s\n", result ? "PASS" : "FAIL", name);
        failed += !result;
    };
    HWND window = open_test();
    if (!window) { br_stop_menu(); return 2; }
    check(request_count(window) == 1, "first_environment_request");
    SendMessageW(window, TEST_COMMAND, 3, 0);
    check(request_count(window) == 2, "recovery_supersedes_pending_request");
    SendMessageW(window, TEST_COMMAND, 11, 0);
    bool stale_ignored = request_count(window) == 2 &&
        (SendMessageW(window, TEST_COMMAND, 0, 0) & 4) == 0;
    check(stale_ignored, "superseded_failure_ignored");
    if (!stale_ignored) { br_stop_menu(); return 1; }
    SendMessageW(window, TEST_COMMAND, 11, 1);
    check(request_count(window) == 3, "current_request_retries_once");
    SendMessageW(window, TEST_COMMAND, 11, 2);
    check(request_count(window) == 3 && (SendMessageW(window, TEST_COMMAND, 0, 0) & 4),
          "fallback_failure_reports_error");
    SendMessageW(window, TEST_COMMAND, 3, 0);
    check(request_count(window) == 4, "pending_request_before_shutdown");
    br_stop_menu();
    window = open_test();
    if (!window) { br_stop_menu(); return 2; }
    check(request_count(window) == 5, "reopened_environment_request");
    SendMessageW(window, TEST_COMMAND, 11, 3);
    check(request_count(window) == 5 && (SendMessageW(window, TEST_COMMAND, 0, 0) & 4) == 0,
          "previous_window_failure_ignored");
    SendMessageW(window, TEST_COMMAND, 11, 4);
    check(request_count(window) == 6, "reopened_current_request_retries");
    SendMessageW(window, TEST_COMMAND, 11, 5);
    check((SendMessageW(window, TEST_COMMAND, 0, 0) & 4) != 0,
          "reopened_fallback_reports_error");
    br_stop_menu();
    for (auto* callback : pending_environments) if (callback) callback->Release();
    printf("RESULT failures=%d\n", failed);
    return failed ? 1 : 0;
#endif
    if (argc > 3 && strcmp(argv[3], "text") == 0) {
        g_trusted_source = L"file:///C:/Nexus%20Test/NxLogin.html";
        TestMessageArgs ascii(L"friend:add:Example");
        msg_cb(nullptr, &ascii, nullptr);
        bool ascii_ok = received_friend == "Example" && friend_messages == 1;
        TestMessageArgs unicode(L"friend:add:\u0645\u0631\u062D\u0628\u0627 \U0001F680");
        msg_cb(nullptr, &unicode, nullptr);
        bool unicode_ok = received_friend == "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xF0\x9F\x9A\x80" &&
                          friend_messages == 2;
        int before_invalid = friend_messages;
        std::wstring invalid = L"friend:add:";
        invalid.push_back((wchar_t)0xD800);
        invalid += L"User";
        TestMessageArgs malformed(invalid.c_str());
        msg_cb(nullptr, &malformed, nullptr);
        bool invalid_ok = friend_messages == before_invalid;
        printf("%s ASCII_message\n", ascii_ok ? "PASS" : "FAIL");
        printf("%s Arabic_and_supplementary_character\n", unicode_ok ? "PASS" : "FAIL");
        printf("%s malformed_UTF16_ignored\n", invalid_ok ? "PASS" : "FAIL");
        return ascii_ok && unicode_ok && invalid_ok ? 0 : 1;
    }
    int failures = 0;
    bool settings = argc > 3 && strcmp(argv[3], "settings") == 0;
    for (int cycle = 0; cycle < 2; ++cycle) {
        DWORD started = GetTickCount();
        if (settings ? br_start_menu() : br_start_login()) {
            fprintf(stderr, "FAIL: start menu thread\n"); return 1;
        }
        HWND window = nullptr;
        while (!window && GetTickCount() - started < 5000) {
            EnumWindows(find_owned_window, (LPARAM)&window);
            Sleep(20);
        }
        if (!window) { br_stop_menu(); fprintf(stderr, "FAIL: no window\n"); return 1; }
        original_proc = (WNDPROC)SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)test_proc);
        bool ready = wait_state(window, 15, 11, 20000) != 0;
        printf("%s cycle=%d mode=%s ready_ms=%lu\n", ready ? "PASS" : "FAIL", cycle,
               settings ? "settings" : "login", GetTickCount() - started);
        failures += !ready;
        if (ready && argc > 2) {
            SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            Sleep((DWORD)atoi(argv[2]) * 1000);
        }
        if (ready) {
            bool requested = SendMessageW(window, TEST_COMMAND, 12, 0) != 0;
            DWORD security_started = GetTickCount();
            while (requested && !InterlockedCompareExchange(&blocked_navigation_result, 0, 0) &&
                   GetTickCount() - security_started < 5000) Sleep(20);
            bool blocked = requested && InterlockedCompareExchange(&blocked_navigation_result, 0, 0) == 1;
            printf("%s untrusted_navigation_cancelled_document_preserved\n", blocked ? "PASS" : "FAIL");
            failures += !blocked;
            if (!settings) {
                DWORD text_started = GetTickCount();
                bool displayed = false;
                do {
                    SendMessageW(window, TEST_COMMAND, 8, 0);
                    DWORD query_started = GetTickCount();
                    while (!InterlockedCompareExchange(&unicode_result, 0, 0) &&
                           GetTickCount() - query_started < 1000) Sleep(20);
                    displayed = InterlockedCompareExchange(&unicode_result, 0, 0) == 1;
                    if (!displayed) Sleep(50);
                } while (!displayed && GetTickCount() - text_started < 3000);
                printf("%s outbound_Arabic_and_emoji_in_DOM\n", displayed ? "PASS" : "FAIL");
                failures += !displayed;
            }
            bool resized = SendMessageW(window, TEST_COMMAND, 7, 0) != 0;
            printf("%s resize_controller_bounds\n", resized ? "PASS" : "FAIL");
            failures += !resized;
            if (settings) {
                SendMessageW(window, TEST_COMMAND, 6, 0);
                bool hidden = wait_state(window, 8, 0, 3000) != 0;
                SendMessageW(window, TEST_COMMAND, 6, 1);
                bool shown = wait_state(window, 15, 11, 3000) != 0;
                printf("%s hide_show\n", hidden && shown ? "PASS" : "FAIL");
                failures += !(hidden && shown);
            }
            SendMessageW(window, TEST_COMMAND, 1, 0);
            DWORD reload_at = GetTickCount();
            while (!navigation_result && GetTickCount() - reload_at < 10000) Sleep(50);
            bool reloaded = navigation_result == 1;
            printf("%s page_reload result=%ld\n", reloaded ? "PASS" : "FAIL", navigation_result);
            failures += !reloaded;
            if (reloaded) {
                SendMessageW(window, TEST_COMMAND, 2, 0);
                bool late_ready = wait_state(window, 13, 9, 3000) != 0;
                printf("%s late_readiness_visible\n", late_ready ? "PASS" : "FAIL");
                failures += !late_ready;
            }
            if (cycle == 0) {
                Sleep(16000);
                SendMessageW(window, TEST_COMMAND, 3, 0);
                navigation_hooked = 0;
                Sleep(500);
                DWORD_PTR recovering_state = 0;
                SendMessageTimeoutW(window, TEST_COMMAND, 0, 0, SMTO_ABORTIFHUNG, 1000, &recovering_state);
                bool fresh_deadline = (recovering_state & 4) == 0;
                printf("%s fresh_recovery_deadline\n", fresh_deadline ? "PASS" : "FAIL");
                failures += !fresh_deadline;
                bool recovered = wait_state(window, 15, 11, 20000) != 0;
                printf("%s browser_recovery\n", recovered ? "PASS" : "FAIL");
                failures += !recovered;
                DWORD browser_pid = (DWORD)SendMessageW(window, TEST_COMMAND, 4, 0);
                HANDLE browser = browser_pid ? OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, browser_pid) : nullptr;
                bool terminated = browser && TerminateProcess(browser, 1);
                DWORD termination_error = terminated ? 0 : GetLastError();
                DWORD exit_wait = browser ? WaitForSingleObject(browser, 5000) : WAIT_FAILED;
                if (browser) CloseHandle(browser);
                DWORD crash_at = GetTickCount();
                DWORD replacement_pid = browser_pid;
                bool crash_recovered = false;
                while (terminated && GetTickCount() - crash_at < 30000) {
                    DWORD_PTR state = 0, pid = 0;
                    if (SendMessageTimeoutW(window, TEST_COMMAND, 0, 0, SMTO_ABORTIFHUNG, 1000, &state) &&
                        SendMessageTimeoutW(window, TEST_COMMAND, 4, 0, SMTO_ABORTIFHUNG, 1000, &pid)) {
                        replacement_pid = (DWORD)pid;
                        if (((int)state & 15) == 11 && replacement_pid && replacement_pid != browser_pid) {
                            crash_recovered = true;
                            break;
                        }
                    }
                    Sleep(50);
                }
                printf("%s actual_browser_crash old_pid=%lu new_pid=%lu terminate_error=%lu exit_wait=%lu\n",
                       crash_recovered ? "PASS" : "FAIL", browser_pid, replacement_pid, termination_error, exit_wait);
                failures += !crash_recovered;
                navigation_hooked = 0;
            }
            SendMessageW(window, TEST_COMMAND, 5, 0);
            SendMessageW(window, WM_KEYDOWN, VK_F5, 0);
            bool retried = wait_state(window, 15, 11, 20000) != 0;
            printf("%s F5_recovery\n", retried ? "PASS" : "FAIL");
            failures += !retried;
            navigation_hooked = 0;
        }
        DWORD stopped = GetTickCount();
        br_stop_menu();
        bool closed = !IsWindow(window);
        printf("%s shutdown_ms=%lu\n", closed ? "PASS" : "FAIL", GetTickCount() - stopped);
        failures += !closed;
        navigation_hooked = 0;
    }
    printf("RESULT failures=%d\n", failures);
    return failures ? 1 : 0;
}
