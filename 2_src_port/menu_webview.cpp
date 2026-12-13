/* menu_webview.cpp - WebView2 host for the embedded HTML settings menu.
 *
 * A dedicated window thread hosts the page compiled into app.rc. BR_Config
 * provides settings shared with the overlay. Messages are strings:
 *   HTML -> host: set:<key>:<int>, col:<index>:r,g,b, act:save|load,
 *                 copy:<text>, drag:<x>,<y>,<dx>,<dy>, dragend:, close:, hello:
 *   host -> HTML: state:<json>, telem:<json>, toast:<text>
 * See msg_cb() for commands and build_state_json() for the returned fields.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <cstdlib>
#include <new>
#include <memory>
#include <vector>
#include <climits>
#include <cerrno>

#include "menu_bridge.h"
#include "rr_friends.h"
#include "rr_paths.h"
#include "app_resources.h"
#include "rr_game.h"
#include "rr_mem.h"
#include "rr_clean.h"
#include "rr_unity.h"
#include "rr_auth.h"
#include "menu_message_signing.h"
#include "menu_pack.h"

/* Include the COM declarations before the WebView2 SDK header. */
#include <objbase.h>
#include <rpc.h>
#include <rpcndr.h>
#include <combaseapi.h>
#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"
#include <wrl/client.h>
#include "wv2_cb_impl.h"
#include "menu_origin.h"
#include <wrl/event.h>
#include <shellapi.h>
#pragma comment(lib, "WebView2Loader.dll.lib")
#pragma comment(lib, "shell32.lib")
#define NEXUS_TRUSTED_SOURCE_GUARD 1

/* Menu window state. */
static HWND              g_hwnd   = NULL;
static ICoreWebView2Environment*         g_env  = nullptr;
static ICoreWebView2*                   g_wv   = nullptr;
static ICoreWebView2Controller*          g_ctl  = nullptr;
static std::wstring g_trusted_source;

static bool trusted_webview_source() {
    if (!g_wv) return false;
    LPWSTR source = nullptr;
    HRESULT hr = g_wv->get_Source(&source);
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(source, &CoTaskMemFree);
    return SUCCEEDED(hr) && nx_same_document(source, g_trusted_source);
}

static HANDLE  g_thread     = NULL;
static DWORD   g_thread_id  = 0;
static volatile LONG g_quit = 0;
static volatile LONG g_visible = 1;
/* Login shell: same host, compact window, different page, no close-on-launch. */
static int g_login_mode;
/* Set once the shell has handed over to the settings page. */
static int g_login_done;
static char g_hwid_hint[32];
static bool    g_dragging   = false;
static bool    g_page_ready = false;
static HRESULT g_start_error = S_OK;
static DWORD   g_page_started = 0;
static DWORD   g_menu_started = 0;
/* Browser-process recovery. ProcessFailed fires when the msedgewebview2 tree
 * dies; a Reload on a dead controller does nothing, so the host rebuilds the
 * environment/controller on the menu thread instead.
 */
static volatile LONG g_recover;
static wchar_t g_data_dir[MAX_PATH];
/* Owned by the menu STA; never reset across window/thread reopen cycles. */
static UINT64 g_browser_generation;
static bool browser_request_current(UINT64 generation, HWND owner) {
    return generation == g_browser_generation && owner && owner == g_hwnd &&
           !InterlockedCompareExchange(&g_quit, 0, 0);
}
static void recover_browser(void);
static HWND    g_prev_fg = NULL;
static POINT   g_drag_origin= {0,0};   /* Window position at the start of a drag. */

/* Default size scales with the screen and fills most of its height: the panels
 * are long and a 640 px window cut every section off at the fold.
 */
static int WIN_W = 980;
static int WIN_H = 640;

static void menu_log(const char* stage, HRESULT hr) {
    char lpath[MAX_PATH];
    rr_log_path("wv2_error.log", lpath, sizeof lpath);
    if (FILE* f = fopen(lpath, "a")) {
        DWORD now = GetTickCount();
        fprintf(f, "%lu Port menu: %s (0x%08lX) elapsed_ms=%lu\n",
                now, stage, static_cast<unsigned long>(hr), now - g_menu_started);
        fclose(f);
    }
}

static void menu_failed(const char* stage, HRESULT hr) {
    g_start_error = FAILED(hr) ? hr : E_FAIL;
    menu_log(stage, g_start_error);
    InvalidateRect(g_hwnd, NULL, TRUE);
}

static void menu_loading(const char* stage) {
    g_page_ready = false;
    g_start_error = S_OK;
    g_page_started = GetTickCount();
    menu_log(stage, S_OK);
    if (g_hwnd) InvalidateRect(g_hwnd, NULL, TRUE);
}

static HRESULT navigate_menu(ICoreWebView2* webview) {
    g_trusted_source.clear();
    menu_loading(g_login_mode ? "navigate login page" : "navigate cfg page");
    HMODULE module = GetModuleHandleW(NULL);
    /* UI-02 stage 1: the V2 skin is the default page. The original page stays
     * compiled in and can be selected with [ui] menu_v2=0 in <home>\Nexus.ini,
     * so a rollback needs no rebuild. */
    int use_v2 = 1;
    {
        char home[MAX_PATH], ini[MAX_PATH];
        if (rr_home_dir(home, sizeof home)) {
            _snprintf_s(ini, sizeof ini, _TRUNCATE, "%s\\Nexus.ini", home);
            use_v2 = GetPrivateProfileIntA("ui", "menu_v2", 1, ini) != 0;
        }
    }
    int page_id = g_login_mode ? IDR_LOGIN_HTML : (use_v2 ? IDR_MENU_V2 : IDR_MENU_HTML);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(page_id), MAKEINTRESOURCEW(10));
    if (!resource) return E_FAIL;
    HGLOBAL data = LoadResource(module, resource);
    const char* bytes = static_cast<const char*>(LockResource(data));
    int size = (int)SizeofResource(module, resource);
    if (!bytes || size <= 0) return E_FAIL;
    std::vector<char> page((size_t)size);
    memcpy(page.data(), bytes, (size_t)size);
    menu_unpack(page.data(), size);
    const char* text_bytes = page.data();
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text_bytes, size, NULL, 0);
    if (!count) return E_FAIL;
    /* The bridge accepts only the selected local resource document. */
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    DWORD path_length = GetModuleFileNameW(NULL, dir, _countof(dir));
    if (!path_length || path_length >= _countof(dir)) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    wchar_t* slash = wcsrchr(dir, L'\\');
    if (!slash) return E_FAIL;
    *slash = 0;
    if (_snwprintf_s(path, _countof(path), _TRUNCATE, L"%s\\%s", dir,
                    g_login_mode ? L"NxLogin.html" : L"NxMenu.html") < 0)
        return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    FILE* f = _wfopen(path, L"wb");
    if (!f) {
        unsigned long failure = 0;
        if (_get_doserrno(&failure) || !failure) failure = ERROR_OPEN_FAILED;
        return HRESULT_FROM_WIN32(failure);
    }
    bool written = fwrite(text_bytes, 1, (size_t)size, f) == (size_t)size;
    int close_result = fclose(f);
    if (!written || close_result) return HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
    wchar_t url[3 * MAX_PATH]{};
    DWORD url_length = _countof(url);
    HRESULT hr = UrlCreateFromPathW(path, url, &url_length, 0);
    if (FAILED(hr)) return hr;
    std::wstring validated;
    if (!nx_document_uri(url, validated)) return E_INVALIDARG;
    g_trusted_source = url;
    hr = webview->Navigate(g_trusted_source.c_str());
    if (FAILED(hr)) g_trusted_source.clear();
    return hr;
}

/* JSON serialization helpers. */
static void jcat_int(std::string& s, const char* k, long long v, bool first=false){
    char b[96]; snprintf(b,sizeof(b),"%s\"%s\":%lld", first?"":",",k,v); s+=b;
}
/* JSON-escapes a string. The licence message comes from the cloud and is the
 * only free text in the payload: one quote in it made every state frame
 * unparseable, which the page reports as "Bad state payload".
 */
static void jcat_value(std::string& s, const char* v) {
    s += "\"";
    for (const char* p = v ? v : ""; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        switch (c) {
        case '"':  s += "\\\""; break;
        case '\\': s += "\\\\"; break;
        case '\n': s += "\\n"; break;
        case '\r': s += "\\r"; break;
        case '\t': s += "\\t"; break;
        default:
            if (c < 0x20) { char e[8]; snprintf(e, sizeof e, "\\u%04x", c); s += e; }
            else s += (char)c;
        }
    }
    s += "\"";
}

static void jcat_str(std::string& s, const char* k, const char* v) {
    s += ",\"";
    s += k;
    s += "\":";
    jcat_value(s, v);
}

static std::string build_state_json(BR_Config* b) {
    std::string s("{");
#define BR_JSON(field, initial, minimum, maximum) jcat_int(s, br_config_key_for_offset(offsetof(BR_Config, field)), b->field, s.size() == 1);
    BR_SETTINGS(BR_JSON)
#undef BR_JSON
    s += ",\"colors\":{";
    for (int i = 0; i < BR_COLOR_COUNT; ++i) {
        char rgb[40];
        snprintf(rgb, sizeof(rgb), "%s\"%d\":[%u,%u,%u]", i ? "," : "", i,
                 (unsigned)b->color[i].rgb[0], (unsigned)b->color[i].rgb[1], (unsigned)b->color[i].rgb[2]);
        s += rgb;
    }
    s += "}";   /* the next field adds its own comma */
    /* Licence status travels with the state so the panel and the footer agree;
     * it is polled, never cached in the page. */
    jcat_int(s, "auth_state", (long long)rr_auth_state(), 0);
    jcat_int(s, "auth_expiry", rr_auth_expiry(), 0);
    jcat_int(s, "auth_live", rr_auth_live() ? 1 : 0, 0);
    jcat_str(s, "auth_msg", rr_auth_message());
    jcat_str(s, "auth_plan", rr_auth_plan());
    s += "}";
    return s;
}

/* Compact roster for the player-list window: id, name, role, distance, flags.
 * Built from the render snapshot so it costs no extra reads; capped so the
 * message stays small enough to post sixty times a second.
 */
static std::string build_telem_json(BR_Config* b) {
    std::string s("{");
    jcat_int(s,"pid",b->telem_game_pid,1);
    jcat_int(s,"targets",b->telem_targets);
    jcat_int(s,"los",b->telem_los_state);
    s += ",\"roster\":[";
    {
        RR_PLAYER snap[RR_TELEM_ROSTER_MAX];
        int n = rr_players_published(snap, RR_TELEM_ROSTER_MAX);
        int written = 0;
        for (int i = 0; i < n && written < RR_TELEM_ROSTER_MAX; ++i) {
            const RR_PLAYER* p = &snap[i];
            if (!p->valid || p->local || p->is_loot || p->is_vehicle) continue;
            if (b->player_list_range > 0 && p->dist > (float)b->player_list_range) continue;
            char row[192];
            /* Names are game text: drop quotes and control bytes. */
            char name[RR_NAME_MAX];
            size_t k = 0;
            for (const char* c = p->name; *c && k + 1 < sizeof name; ++c)
                if (*c != '"' && (unsigned char)*c >= 0x20) name[k++] = *c;
            name[k] = 0;
            snprintf(row, sizeof row,
                     "%s{\"id\":%d,\"name\":\"%s\",\"role\":\"%s\",\"dist\":%.0f,"
                     "\"hp\":%d,\"dead\":%d,\"clan\":%d,\"party\":%d}",
                     written ? "," : "", p->id, name, p->role, p->dist, p->health,
                     p->dead ? 1 : 0,
                     (p->relationships & RR_REL_CLAN) ? 1 : 0,
                     (p->relationships & RR_REL_PARTY) ? 1 : 0);
            s += row;
            ++written;
        }
    }
    s += "]";
    s += "}";
    return s;
}

/* WebView message encoding. */
static bool wide_message(const std::string& value, std::wstring& result) {
    if (value.empty()) { result.clear(); return true; }
    if (value.size() > INT_MAX) {
        SetLastError(ERROR_BUFFER_OVERFLOW);
        return false;
    }
    int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                   value.data(), (int)value.size(), nullptr, 0);
    if (!size) return false;
    result.resize((size_t)size);
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                              value.data(), (int)value.size(), &result[0], size) != 0;
}

static void wv_send(const std::string& msg){
    if (!g_wv || !trusted_webview_source()) return;

    /* Sign message with HMAC-SHA256 (Phase 1A integration) */
    size_t env_len = 0;
    char* envelope = sign_message(msg.c_str(), &env_len);

    /* APP-012: no receiver can verify this envelope - the document cannot
     * hold the HMAC key, and inbound commands must stay raw because the
     * page originates them. A signing failure therefore only downgrades the
     * wire format; log it once per process so the mode is never silent.
     * The full verdict (receiver verification is architecturally
     * unsupported) is recorded in BUG_TRACKER.md APP-012. */
    static bool logged_unsigned = false;
    if (!envelope && !logged_unsigned) {
        logged_unsigned = true;
        menu_log("menu message signing failed; sending unsigned", S_OK);
    }

    /* Own the signer's reusable buffer before calling COM, which may pump
     * callbacks. */
    std::string payload = envelope && env_len ? std::string(envelope, env_len) : msg;
    std::wstring w;
    if (!wide_message(payload, w)) {
        menu_log("decode outbound menu message", HRESULT_FROM_WIN32(GetLastError()));
        return;
    }

    HRESULT hr = g_wv->PostWebMessageAsString(w.c_str());
    if (SUCCEEDED(hr)) return;

    /* Web messages can be refused (they need IsWebMessageEnabled and a loaded
     * document). Script execution is the fallback and reaches the same handler.
     */
    static int logged;
    if (logged < 4) { logged++; menu_log("web message failed, using script", hr); }

    std::string js = "window.__nxRx && window.__nxRx(";
    jcat_value(js, payload.c_str());
    js += ");";
    std::wstring wjs;
    if (!wide_message(js, wjs)) {
        menu_log("decode menu script fallback", HRESULT_FROM_WIN32(GetLastError()));
        return;
    }
    g_wv->ExecuteScript(wjs.c_str(), nullptr);
}

/* Forces the browser to composite a new frame.
 *
 * WebView2 in a topmost tool window throttles its own rendering, and the page
 * then paints nothing new until the window is shown again - which is why closing
 * and reopening the menu made a switch finally update. Toggling visibility is
 * the documented way to make the controller re-present; it costs one frame and
 * does not touch layout.
 */
static void wv_nudge(const char* why) {
    if (!g_ctl) return;
    (void)why;
    g_ctl->put_IsVisible(FALSE);
    g_ctl->put_IsVisible(TRUE);
    if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
}

/* Public post for other modules: the overlay's hotkey layer uses it to drive
 * UI-only state (the player list window) without owning the WebView.
 */
static SRWLOCK g_posts_lock = SRWLOCK_INIT;
static std::vector<std::string>* g_posts = nullptr;
static DWORD g_posts_owner = 0;

static void open_menu_posts() {
    auto* fresh = new (std::nothrow) std::vector<std::string>;
    if (!fresh) {
        OutputDebugStringA("Nexus could not allocate the menu message queue\n");
        return;
    }
    AcquireSRWLockExclusive(&g_posts_lock);
    auto* previous = g_posts;
    g_posts = fresh;
    g_posts_owner = GetCurrentThreadId();
    ReleaseSRWLockExclusive(&g_posts_lock);
    delete previous;
}

static void close_menu_posts() {
    AcquireSRWLockExclusive(&g_posts_lock);
    auto* previous = g_posts;
    g_posts = nullptr;
    g_posts_owner = 0;
    ReleaseSRWLockExclusive(&g_posts_lock);
    delete previous;
}

static void drain_menu_posts() {
    std::vector<std::string> pending;
    AcquireSRWLockExclusive(&g_posts_lock);
    if (g_posts) pending.swap(*g_posts);
    ReleaseSRWLockExclusive(&g_posts_lock);
    for (const auto& message : pending) wv_send(message);
}

void br_menu_post(const char* msg) {
    if (!msg || !*msg) return;
    AcquireSRWLockExclusive(&g_posts_lock);
    if (g_posts) {
        try {
            bool wake = g_posts->empty();
            g_posts->emplace_back(msg);
            if (wake) PostThreadMessageW(g_posts_owner, WM_NULL, 0, 0);
        } catch (const std::bad_alloc&) {
            OutputDebugStringA("Nexus could not copy a menu message\n");
        }
    }
    ReleaseSRWLockExclusive(&g_posts_lock);
}

/* Integer setting fields are resolved by name through the shared schema. */
/* Low-level mouse hook. WebView2's render child swallows button-down and the
 * child is created asynchronously in another process, so subclassing it from
 * here is a race. A global hook sees every click regardless of window ownership
 * and maps it to the page's own hit test.
 */
static HHOOK g_mouse_hook;
static int g_prev_lmb;
static HHOOK g_login_key_hook;

/* Forwards one click in normalised client coordinates.
 *
 * Three independent sources call this: the low-level hook, WM_PARENTNOTIFY from
 * the WebView2 child, and a plain WM_LBUTTONDOWN on the host window. Any one of
 * them is enough to toggle a control, which is what makes the menu usable when
 * the hook cannot be installed (no elevated hook, secure desktop, and so on).
 */
static DWORD g_last_hit_tick = 0;
static int   g_last_hit_x = -1;
static int   g_last_hit_y = -1;

static void forward_hit_client(int cx, int cy) {
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    if (cx < 0 || cy < 0 || cx >= rc.right || cy >= rc.bottom) return;
    /* Multiple Win32 sources (LL hook, timer, PARENTNOTIFY, subclass) can report
     * the same physical click within a few milliseconds. Coalesce duplicates
     * here so only one hitf reaches the page and zero disk I/O runs on click.
     */
    DWORD now = GetTickCount();
    int dx = cx - g_last_hit_x, dy = cy - g_last_hit_y;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    if ((DWORD)(now - g_last_hit_tick) < 120 && dx <= 6 && dy <= 6) return;
    g_last_hit_tick = now;
    g_last_hit_x = cx;
    g_last_hit_y = cy;

    char msg[64];
    snprintf(msg, sizeof msg, "hitf:%.6f,%.6f",
             (double)cx / (double)rc.right,
             (double)cy / (double)rc.bottom);
    wv_send(msg);
}

static BOOL CALLBACK nx_streamproof_window(HWND h, LPARAM lp) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    DWORD want = (DWORD)lp;
    if (want) {
        if (!SetWindowDisplayAffinity(h, want))
            SetWindowDisplayAffinity(h, WDA_MONITOR);
    } else {
        SetWindowDisplayAffinity(h, WDA_NONE);
    }
    return TRUE;
}

/* Affinity is a window property, so it must be re-applied whenever the menu
 * setting changes rather than only at creation. The overlay is a separate
 * top-level window from the menu, and setting only g_hwnd left the ESP
 * visible in screenshots; apply the affinity to every top-level window this
 * process owns. */
static void nx_apply_streamproof(void) {
    if (!g_hwnd || g_login_mode) return;
    int on = br_config_get(br_get(), "streamproof");
    if (getenv("NX_STREAMPROOF") && getenv("NX_STREAMPROOF")[0] == '0') on = 0;
    EnumWindows(nx_streamproof_window, (LPARAM)(on ? (DWORD)0x00000011 : (DWORD)WDA_NONE));
}

static void forward_hit(POINT screen_pt) {
    if (!g_hwnd || !IsWindowVisible(g_hwnd)) return;
    HWND target = WindowFromPoint(screen_pt);
    if (!target || (target != g_hwnd && !IsChild(g_hwnd, target) && GetAncestor(target, GA_ROOT) != g_hwnd))
        return;
    POINT pt = screen_pt;
    if (!ScreenToClient(g_hwnd, &pt)) return;
    forward_hit_client(pt.x, pt.y);
}

/* Enter submits the sign-in form. The browser child consumes key events when it
 * has focus, and it does not always have it, so the key is read here instead.
 */
static LRESULT CALLBACK login_key_proc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && (w == WM_KEYDOWN || w == WM_SYSKEYDOWN) && g_login_mode &&
        InterlockedCompareExchange(&g_visible, 0, 0)) {
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
        if (k->vkCode == VK_RETURN) wv_send("submit:");
        else if (k->vkCode == VK_ESCAPE) wv_send("close:");
    }
    return CallNextHookEx(g_login_key_hook, code, w, l);
}

static LRESULT CALLBACK mouse_hook_proc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && w == WM_LBUTTONDOWN && g_hwnd) {
        const MSLLHOOKSTRUCT* ms = (const MSLLHOOKSTRUCT*)l;
        forward_hit(ms->pt);
        /* The click must also hand keyboard focus to the browser, or the page
         * focuses an input and then never sees a key event.
         */
        if (g_login_mode) {
            SetForegroundWindow(g_hwnd);
            SetFocus(g_hwnd);
            if (g_ctl) g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
    }
    return CallNextHookEx(g_mouse_hook, code, w, l);
}

/* Messages sent from the HTML page. */
static HRESULT STDMETHODCALLTYPE msg_cb(ICoreWebView2* sender,
    ICoreWebView2WebMessageReceivedEventArgs* args, void* ctx)
{
    (void)sender;(void)ctx;
    if(!args) return S_OK;
    LPWSTR source = nullptr;
    HRESULT source_result = args->get_Source(&source);
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> message_source(source, &CoTaskMemFree);
    if (FAILED(source_result) || !nx_same_document(source, g_trusted_source)) return S_OK;
    LPWSTR w = nullptr;
    if(FAILED(args->TryGetWebMessageAsString(&w)) || !w) return S_OK;
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> message_text(w, &CoTaskMemFree);
    int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, NULL, 0, NULL, NULL);
    if (!bytes) {
        menu_log("decode menu message as UTF-8", HRESULT_FROM_WIN32(GetLastError()));
        return S_OK;
    }
    std::string msg((size_t)bytes, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, &msg[0], bytes, NULL, NULL)) {
        menu_log("decode menu message as UTF-8", HRESULT_FROM_WIN32(GetLastError()));
        return S_OK;
    }
    message_text.reset();
    msg.resize((size_t)bytes - 1);
    BR_Config* b = br_get();

    /* Split the message at the first colon into command and body. */
    size_t c1 = msg.find(':');
    if(c1==std::string::npos) return S_OK;
    std::string cmd = msg.substr(0,c1), body = msg.substr(c1+1);

    if (cmd == "reset") {
        br_config_reset_defaults(b);
        br_config_save();
        nx_apply_streamproof();
        wv_send("state!:" + build_state_json(b));
    }
    else if (cmd == "set") {
        size_t c2 = body.find(':');
        if (c2 != std::string::npos) {
            std::string keyName = body.substr(0, c2);
            std::string rest = body.substr(c2 + 1);
            size_t c3 = rest.find(':');
            int v = atoi((c3 == std::string::npos ? rest : rest.substr(0, c3)).c_str());
            unsigned long seq = (c3 == std::string::npos) ? 0UL : strtoul(rest.substr(c3 + 1).c_str(), nullptr, 10);
            int ok = br_config_set(b, keyName.c_str(), v);
            int stored = br_config_get(b, keyName.c_str());
            if (keyName == "streamproof") nx_apply_streamproof();
            char ack[192];
            snprintf(ack, sizeof ack, "ack:%s:%d:%d:%lu", keyName.c_str(), ok, stored, seq);
            wv_send(ack);
            wv_send("state!:" + build_state_json(b));
        }
    }
    else if (cmd == "col") {
        int index, red, green, blue;
        if (sscanf(body.c_str(), "%d:%d,%d,%d", &index, &red, &green, &blue) == 4 &&
            index >= 0 && index < BR_COLOR_COUNT &&
            (unsigned)red <= 255 && (unsigned)green <= 255 && (unsigned)blue <= 255) {
            b->color[index].rgb[0] = (unsigned char)red;
            b->color[index].rgb[1] = (unsigned char)green;
            b->color[index].rgb[2] = (unsigned char)blue;
        }
    }
    /* friend:add:<name> / friend:remove:<name> - the player list and the
     * settings page both use this; the whitelist lives in friends.txt.
     */
    else if (cmd == "friend") {
        size_t c2 = body.find(':');
        std::string action = (c2 == std::string::npos) ? body : body.substr(0, c2);
        std::string who = (c2 == std::string::npos) ? std::string() : body.substr(c2 + 1);
        int changed = 0;
        if (!who.empty()) {
            if (action == "add") changed = rr_friend_add(who.c_str());
            else if (action == "remove" || action == "del") changed = rr_friend_remove(who.c_str());
        }
        char ack[160];
        snprintf(ack, sizeof ack, "ack:friend:%d:%d:%d", changed, rr_friend_count(), 0);
        wv_send(ack);
    }
    else if (cmd == "act" && body == "paste") {
        /* Read the clipboard here: navigator.clipboard is blocked on file://. */
        if (OpenClipboard(g_hwnd)) {
            std::string text;
            if (HANDLE h = GetClipboardData(CF_TEXT)) {
                if (const char* p = static_cast<const char*>(GlobalLock(h))) {
                    text.assign(p);
                    GlobalUnlock(h);
                }
            }
            CloseClipboard();
            while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) text.pop_back();
            wv_send("clip:" + text);
        }
    }
    else if (cmd == "dbg") {
        /* Only log genuine JS errors to disk; never block the UI thread on verbose traces. */
        if (body.compare(0, 3, "ERR") == 0)
            menu_log(("dbg " + body).c_str(), S_OK);
    }
    else if (cmd == "auth") {
        /* body: the typed key, or "report" for a diagnostic push. */
        if (body == "report") rr_auth_report("user_report", "requested from menu");
        else rr_auth_set_key(body.c_str());
    }
    else if (cmd == "act") {
        if (body == "save") {
            /* Persist config asynchronously so MOVEFILE_WRITE_THROUGH never stalls UI frames. */
            static volatile LONG saving;
            if (InterlockedCompareExchange(&saving, 1, 0) == 0) {
                HANDLE h = CreateThread(NULL, 0, [](LPVOID) -> DWORD {
                    int ok = br_config_save();
                    const char* msg = ok ? "toast:ok|Saved" : "toast:err|Could not save CoreRR.cfg";
                    br_menu_post(msg);
                    InterlockedExchange(&saving, 0);
                    return 0;
                }, NULL, 0, NULL);
                if (h) CloseHandle(h);
                else InterlockedExchange(&saving, 0);
            }
        } else if (body == "reinstall") {
            wv_send("toast:info|Reinstall requested");
        } else if (body == "load") {
            if (br_config_load()) {
                wv_send("state!:" + build_state_json(b));
                wv_send("toast:ok|Loaded");
            } else {
                wv_send("toast:err|Could not load CoreRR.cfg");
            }
        }
    }
    else if (cmd == "clean") {
        /* Run off the UI thread: the cleaner closes the game and Steam, deletes
         * locked caches and schedules a reboot. The report is posted back to the
         * Environment tab when every step has finished. */
        static volatile LONG cleaning = 0;
        if (InterlockedCompareExchange(&cleaning, 1, 0) == 0) {
            std::string* mask = new std::string(body.empty() ? "auto" : body);
            HANDLE h = CreateThread(NULL, 0, [](LPVOID pv) -> DWORD {
                std::string* m = (std::string*)pv;
                char report[65536] = {0};
                rr_clean_run(m->c_str(), report, sizeof report);
                std::string msg = "clean:";
                msg += report[0] ? report : "clean finished";
                br_menu_post(msg.c_str());
                delete m;
                InterlockedExchange(&cleaning, 0);
                return 0;
            }, mask, 0, NULL);
            if (h) CloseHandle(h);
            else {
                delete mask;
                InterlockedExchange(&cleaning, 0);
                br_menu_post("clean:cleaner could not start");
            }
        } else {
            br_menu_post("clean:cleaner is already running");
        }
    }
    else if(cmd=="drag"){
        /* The page sends total displacement from the start of the drag. Apply it
         * to the original window position; adding it to the current position would
         * count earlier movement again.
         */
        int sx=0, sy=0, dx=0, dy=0;
        if(sscanf(body.c_str(),"%d,%d,%d,%d",&sx,&sy,&dx,&dy)==4){
            if(!g_dragging){
                g_dragging=true;
                /* Remember the window position once, when the drag begins. */
                RECT wr; GetWindowRect(g_hwnd,&wr);
                g_drag_origin.x=wr.left; g_drag_origin.y=wr.top;
            }
            SetWindowPos(g_hwnd,NULL,
                         g_drag_origin.x+dx, g_drag_origin.y+dy,
                         0,0, SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
            (void)sx; (void)sy;
        }
    }
    else if(cmd=="dragend"){
        g_dragging=false;
        g_drag_origin.x=g_drag_origin.y=0;
    }
    else if (cmd == "get") {
        /* The page asks for the truth every two seconds. Replying from the live
         * config is the only way a switch can never be left showing a value the
         * host no longer holds.
         */
        /* state! : requested on demand (right after a click), so it is applied
         * without the "keep the user's pick" delay.
         */
        wv_send("state!:" + build_state_json(b));
    }
    else if(cmd=="close"){
        br_set_menu_visible(0);
    }
    else if (cmd == "hello") {
        if (!g_page_ready) menu_log("embedded menu ready", S_OK);
        g_page_ready = true;
        g_start_error = S_OK;
        /* A page may finish after a timeout hid its controller. Restore the
         * surface only while the user has the host window open. */
        if (g_ctl && IsWindowVisible(g_hwnd) && InterlockedCompareExchange(&g_visible, 0, 0))
            g_ctl->put_IsVisible(TRUE);
        InvalidateRect(g_hwnd, NULL, TRUE);
        if (!g_mouse_hook) {
            g_mouse_hook = SetWindowsHookExW(WH_MOUSE_LL, mouse_hook_proc, GetModuleHandleW(NULL), 0);
            if (g_login_mode) g_login_key_hook = SetWindowsHookExW(WH_KEYBOARD_LL, login_key_proc, GetModuleHandleW(NULL), 0);
            menu_log(g_mouse_hook ? "mouse hook on" : "mouse hook FAILED", S_OK);
        }
        wv_send("state:" + build_state_json(b));
        wv_send("telem:" + build_telem_json(b));
        /* Reload and renderer recovery navigate to this file again. Keep the
         * generated page available while the browser can still reference it. */
    }
    return S_OK;
}

/* The WebView2 event handler above applies page commands to shared settings. */

/* Window messages and dragging. */
static LRESULT WINAPI wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l){
    switch(m){
    case WM_SIZE:
        if (g_ctl) {
            RECT bounds;
            GetClientRect(h, &bounds);
            g_ctl->put_Bounds(bounds);
        }
        return 0;
    case WM_MOVE:
        if (g_ctl) g_ctl->NotifyParentWindowPositionChanged();
        break;
    case WM_DPICHANGED: {
        const RECT* suggested = reinterpret_cast<const RECT*>(l);
        SetWindowPos(h, NULL, suggested->left, suggested->top,
                     suggested->right - suggested->left, suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_F5 && FAILED(g_start_error)) {
            recover_browser();
            return 0;
        }
        break;
    case WM_DESTROY: PostQuitMessage(0); break;
    /* Browser tree died: rebuild environment -> controller -> page. */
    case WM_APP + 9:
        if (InterlockedCompareExchange(&g_recover, 0, 0)) {
            InterlockedExchange(&g_recover, 0);
            recover_browser();
        }
        return 0;
    /* WM_APP+7/+8 (clean report/toast relay) removed with rr_clean. */
    case WM_MOUSEACTIVATE: return MA_ACTIVATE;
    /* Poll the physical button instead of trusting delivery.
     *
     * In this host the browser child can swallow a press and a global hook can
     * be refused outright, so neither path is dependable on its own. Reading the
     * button state needs no hook and no message routing; it works from an
     * elevated process and cannot be covered by another window taking the click.
     */
    case WM_TIMER:
        if (w == 2) {
            static int logged;
            if (!logged) { logged = 1; menu_log("click poller on", S_OK); }
            int down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            /* Gate on the window, not on the shared flag: menu_open can drift
             * while the window is still on screen, and then the poller would be
             * switched off exactly when the user is clicking.
             */
            if (down && !g_prev_lmb && IsWindowVisible(g_hwnd)) {
                POINT pt;
                if (GetCursorPos(&pt)) forward_hit(pt);
            }
            g_prev_lmb = down;
        }
        return 0;
    /* Child windows owned by another process still send PARENTNOTIFY for a
     * button press. This arrives reliably where a plain WM_LBUTTONDOWN does
     * not, because the browser container consumes the latter.
     */
    case WM_PARENTNOTIFY: {
        if (LOWORD(w) == WM_LBUTTONDOWN) {
            POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            ScreenToClient(h, &pt);
            forward_hit_client(pt.x, pt.y);
        }
        break;
    }
    /* Forward the hit test instead of trusting WebView2 to translate input. In
     * this host the browser gets WM_MOUSEMOVE (hover works) but no button-down,
     * so the page resolves the point and clicks it itself.
     */
    case WM_LBUTTONDOWN:
        /* Client pixels already; the page works in fractions. */
        forward_hit_client(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(h, &paint);
        RECT rect;
        GetClientRect(h, &rect);
        /* Always fill, not only while loading: the page's own background is
         * painted by the compositor under the rounded frame, so the window
         * corners showed the desktop before this ran.
         */
        { static HBRUSH bg; if (!bg) bg = CreateSolidBrush(RGB(0x05, 0x09, 0x06));
          FillRect(dc, &rect, bg); }
        if (!g_page_ready) {
            SetTextColor(dc, RGB(0xEE, 0xF5, 0xEF));
            SetBkMode(dc, TRANSPARENT);
            const wchar_t* text = FAILED(g_start_error)
                ? L"Nexus could not load the menu.\nPress F5 to retry. Details in wv2_error.log."
                : L"Loading Nexus...";
            rect.top += ((rect.bottom - rect.top) > 60) ? ((rect.bottom - rect.top) - 60) / 2 : 0;
            DrawTextW(dc, text, -1, &rect, DT_CENTER | DT_WORDBREAK);
        }
        EndPaint(h, &paint);
        return 0;
    }
    }
    return DefWindowProcW(h,m,w,l);
}

/* The browser's render window receives the pointer but does not translate the
 * button, so subclass it and forward the hit test to the page before letting the
 * original procedure run.
 */
static LRESULT CALLBACK view_proc(HWND h, UINT m, WPARAM w, LPARAM l,
                                  UINT_PTR id, DWORD_PTR ref) {
    if (m == WM_LBUTTONDOWN) {
        /* The widget fills the client area, so its client pixels are the host's. */
        forward_hit_client(GET_X_LPARAM(l), GET_Y_LPARAM(l));
    }
    return DefSubclassProc(h, m, w, l);
}

static int g_view_hooked;
static void install_view_subclass(void);

/* Subclass the render widget once it exists. Without this the browser container
 * swallows every button-down and the page only ever sees hover.
 */
/* Descend through the first child until the render widget is reached. The
 * browser builds a fixed chain (container -> widget -> render host), and a
 * depth-limited walk avoids relying on class-name comparison, which differs
 * between WebView2 builds.
 */
static HWND descend_view(HWND h) {
    if (!h) return NULL;
    for (int depth = 0; depth < 4; ++depth) {
        HWND child = GetWindow(h, GW_CHILD);
        if (!child) return NULL;
        wchar_t name[64] = L"";
        GetClassNameW(child, name, 64);
        if (wcsstr(name, L"RenderWidget")) return child;
        h = child;
    }
    return NULL;
}

static void install_view_subclass(void) {
    if (g_view_hooked) return;
    /* The render widget sits below the browser container, not directly under the
     * host window, so a single FindWindowEx misses it.
     */
    HWND view = descend_view(g_hwnd);
    if (!view) {
        /* Fallback: the widget can also live on the browser's own helper windows
         * once detached; scan every window of this process for the class.
         */
        DWORD me = GetCurrentProcessId();
        for (HWND w = GetTopWindow(NULL); w && !view; w = GetWindow(w, GW_HWNDNEXT)) {
            DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
            if (pid != me) continue;
            wchar_t name[64] = L"";
            GetClassNameW(w, name, 64);
            if (wcsstr(name, L"RenderWidget") || wcsstr(name, L"Chrome_Widget")) view = w;
            else if (HWND d = descend_view(w)) view = d;
        }
    }
    if (!view) { static int n; if (n++ < 2) menu_log("view missing", S_OK); return; }
    static int logged;
    if (!view) { if (logged++ < 3) menu_log("view not found", S_OK); return; }
    if (SetWindowSubclass(view, view_proc, 1, 0)) { g_view_hooked = 1; menu_log("view subclassed", S_OK); }
}


static HRESULT install_browser_policy(ICoreWebView2* view, UINT64 generation, HWND owner) {
    auto navigation = Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
        [generation, owner](ICoreWebView2* sender, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            if (!args) return E_POINTER;
            LPWSTR uri = nullptr;
            HRESULT hr = args->get_Uri(&uri);
            std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(uri, &CoTaskMemFree);
            bool allowed = browser_request_current(generation, owner) && sender == g_wv &&
                           SUCCEEDED(hr) && nx_same_document(uri, g_trusted_source);
            if (!allowed) return args->put_Cancel(TRUE);
            return S_OK;
        });
    EventRegistrationToken token{};
    HRESULT hr = view->add_NavigationStarting(navigation.Get(), &token);
    if (FAILED(hr)) return hr;
    auto frame = Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            return args ? args->put_Cancel(TRUE) : E_POINTER;
        });
    hr = view->add_FrameNavigationStarting(frame.Get(), &token);
    if (FAILED(hr)) return hr;
    auto popup = Microsoft::WRL::Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [generation, owner](ICoreWebView2* sender, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
            if (!args) return E_POINTER;
            HRESULT hr = args->put_Handled(TRUE);
            if (FAILED(hr)) return hr;
            LPWSTR uri = nullptr;
            hr = args->get_Uri(&uri);
            std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(uri, &CoTaskMemFree);
            if (browser_request_current(generation, owner) && sender == g_wv &&
                trusted_webview_source() && SUCCEEDED(hr) && nx_external_menu_link(uri)) {
                // Existing product links open outside the native bridge.
                auto result = (INT_PTR)ShellExecuteW(owner, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
                if (result <= 32) menu_log("open external product link", E_FAIL);
            }
            return S_OK;
        });
    hr = view->add_NewWindowRequested(popup.Get(), &token);
    if (FAILED(hr)) return hr;
    Microsoft::WRL::ComPtr<ICoreWebView2Settings> settings;
    hr = view->get_Settings(&settings);
    if (FAILED(hr) || !settings) return FAILED(hr) ? hr : E_FAIL;
    hr = settings->put_AreHostObjectsAllowed(FALSE);
    if (SUCCEEDED(hr)) hr = settings->put_AreDefaultScriptDialogsEnabled(FALSE);
    return hr;
}

static HRESULT controller_ready(HRESULT hr, ICoreWebView2Controller* controller,
                                UINT64 generation, HWND owner) {
    menu_log("browser controller completed", hr);
    if (FAILED(hr) || !controller) {
        menu_failed("create browser controller", hr);
        return S_OK;
    }
    g_ctl = controller;
    g_ctl->AddRef();
    RECT bounds;
    GetClientRect(g_hwnd, &bounds);
    g_ctl->put_Bounds(bounds);
    g_ctl->put_IsVisible(IsWindowVisible(g_hwnd));

    /* The render widget is created asynchronously by the browser process, so it
     * is usually absent at controller-ready time. Retry for a few seconds on the
     * UI thread timer rather than subclassing a handle that does not exist.
     */
    install_view_subclass();
    hr = g_ctl->get_CoreWebView2(&g_wv);
    if (SUCCEEDED(hr) && g_wv) {
        hr = install_browser_policy(g_wv, generation, owner);
        if (FAILED(hr)) {
            g_ctl->put_IsVisible(FALSE);
            menu_failed("install browser security policy", hr);
            return S_OK;
        }
        auto handler = MakeMsgCb([generation, owner](ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) {
            if (!browser_request_current(generation, owner) || sender != g_wv) return S_OK;
            return msg_cb(sender, args, nullptr);
        });
        EventRegistrationToken token{};
        hr = g_wv->add_WebMessageReceived(handler, &token);
        /* A crashed renderer leaves a black window and every click dead. Reload
         * the page instead of waiting for the user to notice.
         */
        {
            auto failed = MakeFailCb([generation, owner](ICoreWebView2* sender,
                                       ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
                if (!browser_request_current(generation, owner) || sender != g_wv) return S_OK;
                COREWEBVIEW2_PROCESS_FAILED_KIND kind = COREWEBVIEW2_PROCESS_FAILED_KIND_UNKNOWN_PROCESS_EXITED;
                if (args) args->get_ProcessFailedKind(&kind);
                if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
                    menu_log("browser process exited - recreating", S_OK);
                    InterlockedExchange(&g_recover, 1);
                    if (g_hwnd) PostMessageW(g_hwnd, WM_APP + 9, 0, 0);
                } else {
                    menu_log("renderer failed - reloading page", S_OK);
                    if (sender) sender->Reload();
                }
                return S_OK;
            });
            EventRegistrationToken tok2{};
            if (FAILED(g_wv->add_ProcessFailed(failed, &tok2))) { /* older runtime */ }
            failed->Release();
        }
        handler->Release();
        if (SUCCEEDED(hr)) hr = navigate_menu(g_wv);
    } else if (SUCCEEDED(hr)) {
        hr = E_FAIL;
    }
    if (FAILED(hr)) {
        g_ctl->put_IsVisible(FALSE);
        menu_failed("open embedded menu", hr);
    }
    return S_OK;
}

static void start_webview(const wchar_t* data_dir, bool allow_retry);

static void browser_start_failed(HRESULT hr, bool allow_retry) {
    wchar_t fallback[MAX_PATH];
    DWORD length = GetTempPathW(_countof(fallback), fallback);
    if (allow_retry && length && length < _countof(fallback) &&
        swprintf_s(fallback + length, _countof(fallback) - length,
                   L"RRToolPortWebView2_%lu", GetCurrentProcessId()) >= 0) {
        menu_log("retry browser with a separate profile", hr);
        start_webview(fallback, false);
        return;
    }
    menu_failed("create browser environment", hr);
}

static void start_webview(const wchar_t* data_dir, bool allow_retry) {
    g_trusted_source.clear();
    const UINT64 generation = ++g_browser_generation;
    const HWND owner = g_hwnd;
    menu_loading("request browser environment");
    if (data_dir && data_dir != g_data_dir) wcsncpy_s(g_data_dir, MAX_PATH, data_dir, _TRUNCATE);
    auto handler = MakeEnvCb([allow_retry, generation, owner](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
        if (!browser_request_current(generation, owner)) return S_OK;
        menu_log("browser environment completed", hr);
        if (FAILED(hr) || !env) {
            browser_start_failed(FAILED(hr) ? hr : E_FAIL, allow_retry);
            return S_OK;
        }
        g_env = env;
        g_env->AddRef();
        auto controller = MakeCtlCb([generation, owner](HRESULT result, ICoreWebView2Controller* value) -> HRESULT {
            if (!browser_request_current(generation, owner)) {
                if (value) value->Close();
                return S_OK;
            }
            return controller_ready(result, value, generation, owner);
        });
        hr = env->CreateCoreWebView2Controller(owner, controller);
        controller->Release();
        if (FAILED(hr) && browser_request_current(generation, owner))
            menu_failed("request browser controller", hr);
        return S_OK;
    });
    /* Pin the device scale factor to 1. Without it the browser renders at the
     * host DPI while the page lays out in CSS pixels; hover then tracks but the
     * hit test misses, so clicks never reach a control.
     */
    Microsoft::WRL::ComPtr<CoreWebView2EnvironmentOptions> options =
        Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    if (options) {
        /* 1.0 scale is mandatory for hit-testing. The loopback debug port is
         * opt-in through <home>\Nexus.ini [ui] webview_debug=1 so QA can drive
         * the real page through CDP; shipping leaves it off. */
        std::wstring args = L"--force-device-scale-factor=1";
        {
            char home[MAX_PATH], ini[MAX_PATH];
            if (rr_home_dir(home, sizeof home)) {
                _snprintf_s(ini, sizeof ini, _TRUNCATE, "%s\\Nexus.ini", home);
                if (GetPrivateProfileIntA("ui", "webview_debug", 0, ini) != 0)
                    args += L" --remote-debugging-port=9333";
            }
        }
        options->put_AdditionalBrowserArguments(args.c_str());
    }
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, data_dir, options.Get(), handler);

    handler->Release();
    if (FAILED(hr) && browser_request_current(generation, owner))
        browser_start_failed(hr, allow_retry);
}

/* Runs on the menu thread. The old controller/webview belong to a dead browser
 * process; release them before creating a new environment so the retry does not
 * reuse a zombie object.
 */
static void recover_browser(void) {
    menu_log("recovering browser", S_OK);
    ++g_browser_generation;
    if (g_ctl) { g_ctl->Close(); g_ctl->Release(); g_ctl = nullptr; }
    if (g_wv) { g_wv->Release(); g_wv = nullptr; }
    if (g_env) { g_env->Release(); g_env = nullptr; }
    g_page_ready = false;
    g_view_hooked = false;
    g_start_error = S_OK;
    start_webview(g_data_dir[0] ? g_data_dir : nullptr, true);
}

/* Menu window thread. */
static DWORD WINAPI menu_thread(LPVOID){
    g_menu_started = GetTickCount();
    menu_loading("menu thread started");
    g_view_hooked = false;
    g_dragging = false;
    InterlockedExchange(&g_recover, 0);
    /* Initialize COM on this thread before creating WebView2. A failed COM
     * initialization can leave the host window visible with no rendered page.
     */
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    /* Initialize message signing on menu startup (Phase 1A) */
    msg_signing_init();
    if (FAILED(com)) { menu_log("initialize COM", com); return 1; }
    WNDCLASSEXW wc={0};
    wc.cbSize=sizeof(wc); wc.style=CS_CLASSDC;
    wc.lpfnWndProc=wnd_proc; wc.hInstance=GetModuleHandleW(NULL);
    wc.lpszClassName=L"NxMenuWnd";
    wc.hCursor=LoadCursorW(NULL,(LPCWSTR)IDC_ARROW);
    /* Product icon: the shell is a normal application, so it needs the same
     * mark in the title bar and the taskbar as the executable.
     */
    wc.hIcon=LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm=wc.hIcon;
    RegisterClassExW(&wc);

    int sw=GetSystemMetrics(SM_CXSCREEN), sh=GetSystemMetrics(SM_CYSCREEN);
    /* Shorter shell: 72 % keeps the fold below the longest panel and stops a
     * 4K-height window from stretching a two-card page. */
    if (g_login_mode) {
        UINT d0 = GetDpiForSystem();
        if (d0 < 96) d0 = 96;
        WIN_W = MulDiv(336, (int)d0, 96);
        WIN_H = MulDiv(452, (int)d0, 96);
    } else {
        /* Portrait: a 196 px rail plus one card column. Square wasted width and
         * still cut the long panels at the fold.
         */
        int h = sh * 72 / 100;
        if (h < 660) h = 660;
        if (h > 840) h = 840;
        int w = h * 5 / 7;
        if (w < 520) w = 520;
        if (w > 640) w = 640;
        WIN_W = w;
        WIN_H = h;
    }
    g_hwnd=CreateWindowExW(
        g_login_mode ? (WS_EX_APPWINDOW) : (WS_EX_TOPMOST|WS_EX_TOOLWINDOW),
        wc.lpszClassName, g_login_mode ? L"The Nexus" : L"NxMenu",
        g_login_mode ? (WS_POPUP | WS_MINIMIZEBOX) : WS_POPUP,
        sw/2-WIN_W/2, (sh - WIN_H) / 2, WIN_W, WIN_H,
        NULL,NULL,wc.hInstance,NULL);
    if (g_hwnd && !g_login_mode) {
        /* Streamproof: hide the overlay from capture APIs (OBS/Game Bar/
         * screenshots). It is a menu setting (default on); NX_STREAMPROOF=0
         * still forces it off for debugging runs. */
        nx_apply_streamproof();
    }
    if (g_hwnd && g_login_mode) {
        /* Scale the CSS box by the screen DPI. Neither GetDpiForSystem nor
         * GetDpiForWindow is dependable before the popup exists, so the screen
         * DC is queried instead.
         */
        HDC sdc = GetDC(NULL);
        int dpi = sdc ? GetDeviceCaps(sdc, LOGPIXELSX) : 96;
        if (sdc) ReleaseDC(NULL, sdc);
        if (dpi < 96) dpi = 96;
        int cw = MulDiv(336, dpi, 96), ch = MulDiv(452, dpi, 96);
        MoveWindow(g_hwnd, sw / 2 - cw / 2, (sh - ch) / 2, cw, ch, TRUE);
        RECT rc; GetClientRect(g_hwnd, &rc);
        if (g_ctl) { g_ctl->put_Bounds(rc); }
        { char ap[MAX_PATH]; GetModuleFileNameA(NULL, ap, MAX_PATH); char* sl = strrchr(ap, '\\');
          rr_log_path("wv2_error.log", ap, MAX_PATH);
          FILE* lf = NULL; if (!fopen_s(&lf, ap, "a") && lf) {
              fprintf(lf, "%lu login card cw=%d ch=%d\n", (unsigned long)GetTickCount(), cw, ch);
              fclose(lf); } }
    }
    if(!g_hwnd) {
        menu_log("create menu window", HRESULT_FROM_WIN32(GetLastError()));
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        CoUninitialize();
        return 1;
    }

    wchar_t data_dir[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", data_dir, _countof(data_dir));
    if (!length || length >= _countof(data_dir))
        length = GetTempPathW(_countof(data_dir), data_dir);
    if (!length || length >= _countof(data_dir) ||
        wcscat_s(data_dir, L"\\RRToolPortWebView2") != 0) {
        menu_failed("resolve browser profile directory", E_FAIL);
    } else {
        start_webview(data_dir, true);
    }

    /* 15 ms is below the shortest human click and cheap enough to run forever.
     * Seed the previous state: a button already held when the menu opens (the
     * loader's "press any key", or a click that opened F1) otherwise fires as a
     * phantom press on the first tick and toggles whatever sits under the
     * cursor.
     */
    if (g_hwnd) {
        g_prev_lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        SetTimer(g_hwnd, 2, 8, NULL);
    }

    BR_Config* b = br_get();
    DWORD last_telem=0;
    open_menu_posts();

    MSG msg; ZeroMemory(&msg,sizeof(msg));
    while(msg.message!=WM_QUIT && !InterlockedCompareExchange(&g_quit, 0, 0)){
        if (g_wv && g_page_ready) drain_menu_posts();
        if(PeekMessageW(&msg,NULL,0,0,PM_REMOVE)){
            TranslateMessage(&msg); DispatchMessageW(&msg); continue;
        }
        /* menu_open is the shared truth. The local flag can drift (a toggle F1
         * handled twice, a message raced), and the menu then stayed hidden while
         * every other subsystem believed it was open.
         */
        /* The login shell has no toggle: it is visible until it closes itself. */
        if (g_login_mode) InterlockedExchange(&g_visible, 1);
        else if (b->menu_open && !InterlockedCompareExchange(&g_visible, 0, 0))
            InterlockedExchange(&g_visible, 1);
        if (!InterlockedCompareExchange(&g_visible, 0, 0)) {
            if (IsWindowVisible(g_hwnd)) {
                if (g_ctl) g_ctl->put_IsVisible(FALSE);
                ShowWindow(g_hwnd, SW_HIDE);
                if (g_prev_fg && IsWindow(g_prev_fg)) SetForegroundWindow(g_prev_fg);
                g_prev_fg = NULL;
            }
            MsgWaitForMultipleObjectsEx(0, NULL, 80, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            continue;
        }
        if (g_login_mode && !IsWindowVisible(g_hwnd)) {
            /* Login must be on screen from the first frame: no toggle exists and
             * the WebView2 controller starts hidden. */
            ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
            SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            if (g_ctl) g_ctl->put_IsVisible(TRUE);
            InvalidateRect(g_hwnd, NULL, TRUE);
        }
        /* The game or a browser can already own the topmost band; take the
         * foreground so the first screen the user sees is this one. */
        /* While signing in the game runs behind the shell: drop it out of the
         * topmost band once, or it keeps covering the sign-in window.
         */
        if (g_login_mode) {
            static int demoted;
            if (!demoted) {
                demoted = 1;
                DWORD pid = 0;
                HWND g = FindWindowA("ApplicationFrameWindow", NULL);
                (void)g;
                if (HWND ov = FindWindowA("NxWnd", NULL)) {
                    (void)pid;
                    SetWindowPos(ov, HWND_NOTOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
            }
        }
        if (g_login_mode && GetForegroundWindow() != g_hwnd) {
            static DWORD last_try;
            DWORD tnow = GetTickCount();
            static DWORD first_try;
            if (!first_try) first_try = tnow;
            if (tnow - last_try > 700 && tnow - first_try < 6000) {
                last_try = tnow;
                /* The game keeps taking activation back; re-assert all three
                 * levels every half second until the user can type.
                 */
                HWND fg = GetForegroundWindow();
                DWORD fpid = 0;
                if (fg) GetWindowThreadProcessId(fg, &fpid);
                DWORD mine = GetWindowThreadProcessId(g_hwnd, NULL);
                if (fpid && fpid != mine) AttachThreadInput(GetCurrentThreadId(), fpid, TRUE);
                /* Normal app z-order: raised once so the shell is visible when it
                 * starts, then left alone so it can be covered like any window.
                 */
                SetWindowPos(g_hwnd, HWND_TOP, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                BringWindowToTop(g_hwnd);
                /* SetForegroundWindow is refused while another app owns the
                 * foreground lock; SwitchToThisWindow bypasses that path.
                 */
                typedef void (WINAPI* PSTW)(HWND, BOOL);
                if (PSTW stw = (PSTW)(void*)GetProcAddress(nx_user32_module(), "SwitchToThisWindow"))
                    stw(g_hwnd, TRUE);
                SetForegroundWindow(g_hwnd);
                SetFocus(g_hwnd);
                if (fpid && fpid != mine) AttachThreadInput(GetCurrentThreadId(), fpid, FALSE);
            }
        }
        if (!IsWindowVisible(g_hwnd)) {
            menu_log(g_login_mode ? "show login" : "show menu", S_OK);
            g_prev_fg = GetForegroundWindow();
            SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
            nx_apply_streamproof();
            /* Hand keyboard focus to the page the moment the menu appears, so
             * arrows and Space work without a click first.
             */
            if (g_ctl && SUCCEEDED(g_start_error)) g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            if (g_ctl && SUCCEEDED(g_start_error)) {
                /* Opaque default surface: a transparent one lets the desktop
                 * show through wherever the page is not painted (rails, gaps
                 * during layout) and looks like a broken window.
                 */
                COREWEBVIEW2_COLOR bgc = { 255, 0x05, 0x09, 0x06 };
                ICoreWebView2Controller2* c2 = nullptr;
                if (SUCCEEDED(g_ctl->QueryInterface(__uuidof(ICoreWebView2Controller2), (void**)&c2)) && c2) {
                    c2->put_DefaultBackgroundColor(bgc);
                    c2->Release();
                }
                g_ctl->put_IsVisible(TRUE);
            }
        }

        DWORD now=GetTickCount();
        { static DWORD try_at; if (!g_view_hooked && now - try_at > 120) { try_at = now; install_view_subclass(); } }
        if (!g_page_ready && SUCCEEDED(g_start_error) && now - g_page_started > 15000) {
            if (g_ctl) g_ctl->put_IsVisible(FALSE);
            menu_failed("wait for embedded menu", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        }
        if(g_wv && now-last_telem>1000){
            last_telem=now;
            {
                /* telem-spy: one sample proves the roster is populated. */
                static int spy;
                if (spy < 3 && b->show_player_list) {
                    ++spy;
                    std::string t = build_telem_json(b);
                    menu_log(("telem " + t.substr(0, 220)).c_str(), S_OK);
                }
            }
            wv_send("telem:"+build_telem_json(b));
            /* The login shell pushes the auth state itself and closes on success;
             * the settings shell gets it with the normal state stream.
             */
            if (g_login_mode) {
                /* auth_msg is server-controlled free text: build with the
                 * escaping helpers (jcat_str) instead of raw %s interpolation,
                 * or one quote in a cloud message breaks the frame and the
                 * login page sticks on "Checking licence…" (I-036/AUD-10).
                 * std::string also removes the fixed 320-byte cap. */
                std::string auth = "state:{";
                jcat_int(auth, "auth_state", (long long)rr_auth_state(), true);
                jcat_int(auth, "auth_live", rr_auth_live() ? 1 : 0);
                jcat_str(auth, "auth_msg", rr_auth_message());
                jcat_str(auth, "auth_hwid", g_hwid_hint);
                auth += "}";
                wv_send(auth.c_str());
                if (rr_auth_live() && !g_login_done) {
                    /* Hand the same window over to the settings page before hiding
                     * it: F1 must show the menu, not the sign-in shell again. The
                     * flag makes this a one-shot, because the login page paints
                     * "starting overlay" from the state push on every tick.
                     */
                    g_login_done = 1;
                    g_login_mode = 0;
                    if (g_wv) navigate_menu(g_wv);
                    Sleep(120);
                    br_set_menu_visible(0);
                }
            }
        }
        /* Wake for input immediately instead of leaving messages queued until
           the fixed sleep ends. The timeout still services telemetry. */
        MsgWaitForMultipleObjectsEx(0, NULL, 15, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }

    ++g_browser_generation;
    g_trusted_source.clear();
    close_menu_posts();
    if (g_mouse_hook) { UnhookWindowsHookEx(g_mouse_hook); g_mouse_hook = NULL; }
    if (g_login_key_hook) { UnhookWindowsHookEx(g_login_key_hook); g_login_key_hook = NULL; }
    if(g_ctl){ g_ctl->Close(); g_ctl->Release(); g_ctl=nullptr; }
    if(g_wv){ g_wv->Release(); g_wv=nullptr; }
    if(g_env){ g_env->Release(); g_env=nullptr; }
    DestroyWindow(g_hwnd);
    g_hwnd = NULL;
    UnregisterClassW(L"NxMenuWnd",GetModuleHandleW(NULL));

    /* Shutdown message signing on menu close (Phase 1A) */
    msg_signing_shutdown();
    CoUninitialize();
    return 0;
}

/* Public menu bridge. */
static BR_Config g_br_inst;
static INIT_ONCE g_br_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK initialize_bridge(PINIT_ONCE, PVOID, PVOID*) {
    ZeroMemory(&g_br_inst,sizeof(g_br_inst));
    g_br_inst.magic=BR_MAGIC; g_br_inst.version=BR_VERSION;
#define BR_DEFAULT(field, initial, minimum, maximum) g_br_inst.field = initial;
    BR_SETTINGS(BR_DEFAULT)
#undef BR_DEFAULT
    g_br_inst.menu_open = 1;
    static const unsigned char pal[BR_COLOR_COUNT][3] = {
        { 96,176,255},{255, 86, 86},{ 86,160,255},{110,255,175},
        {255,213,102},{160,166,175},{255,255,255},{214,226,240},
        {178,192,208},{160,190,255},{190,170,255},{255,209,102},
        {205,214,224},{186,134,255},{197,167,255},
        {110,230,140},{255,196, 84},{255, 96, 96},
        {255, 86, 86},{120,255,140},{220,232,255},
        {  0,230,118},{ 11, 15, 20},
    };
    for(int i=0;i<BR_COLOR_COUNT;i++){
        g_br_inst.color[i].rgb[0]=pal[i][0];
        g_br_inst.color[i].rgb[1]=pal[i][1];
        g_br_inst.color[i].rgb[2]=pal[i][2];
    }
    return TRUE;
}

BR_Config* br_get(void){
    InitOnceExecuteOnce(&g_br_once, initialize_bridge, nullptr, nullptr);
    /* Diagnostics only: NX_QA_VIS=1 turns on every read-only ESP layer so
     * a live probe can verify world/skeleton/health paths without driving the
     * menu. The exit path skips br_config_save() under the same switch. */
    static int forced = -1;
    static int force_applied = 0;
    if (forced < 0) {
        const char* e = getenv("NX_QA_VIS");
        forced = (e && *e && *e != '0') ? 1 : 0;
    }
    /* Apply the probe defaults ONCE. Re-applying every br_get() call made
     * every menu toggle look dead under NX_QA_VIS=1: the render thread
     * overwrote cham_on/show_skeleton/show_box back to 1 before each frame. */
    if (forced && !force_applied) {
        force_applied = 1;
        BR_Config* c = &g_br_inst;
        c->master_player = c->master_loot = c->master_world = 1;
        c->show_box = c->show_skeleton = c->show_name = c->show_health = 1;
        c->show_armor = c->show_weapon = c->cham_on = 1;
        c->show_loot = c->show_loot_nodes = c->show_containers = 1;
        c->show_doors = c->show_dropped_loot = c->show_vehicle_loot = 1;
        c->show_vehicle_markers = 1;
    }
    return &g_br_inst;
}

/* Menu thread lifecycle. */
static SRWLOCK g_menu_lifecycle_lock = SRWLOCK_INIT;

static int start_menu_thread(int login_mode) {
    AcquireSRWLockExclusive(&g_menu_lifecycle_lock);
    if (g_thread) {
        DWORD state = WaitForSingleObject(g_thread, 0);
        if (state != WAIT_OBJECT_0) {
            int result = state == WAIT_TIMEOUT && !InterlockedCompareExchange(&g_quit, 0, 0) ? 0 : 1;
            if (result) menu_log("menu restart refused while thread is stopping",
                                 HRESULT_FROM_WIN32(state == WAIT_FAILED ? GetLastError() : ERROR_BUSY));
            ReleaseSRWLockExclusive(&g_menu_lifecycle_lock);
            return result;
        }
        CloseHandle(g_thread);
        g_thread = NULL;
        g_thread_id = 0;
    }
    g_login_mode = login_mode;
    g_login_done = 0;
    if (login_mode) rr_auth_hwid(g_hwid_hint, sizeof g_hwid_hint);
    InterlockedExchange(&g_quit, 0);
    g_thread = CreateThread(NULL, 8u*1024u*1024u, menu_thread, NULL, 0, &g_thread_id);
    int result = g_thread ? 0 : 1;
    if (result) menu_log("create menu thread", HRESULT_FROM_WIN32(GetLastError()));
    ReleaseSRWLockExclusive(&g_menu_lifecycle_lock);
    return result;
}

int br_start_login(void) { return start_menu_thread(1); }
int br_start_menu(void) { return start_menu_thread(0); }

void br_stop_menu(void){
    AcquireSRWLockExclusive(&g_menu_lifecycle_lock);
    if (g_thread) {
        InterlockedExchange(&g_quit, 1);
        PostThreadMessageW(g_thread_id, WM_NULL, 0, 0);
        DWORD state = WaitForSingleObject(g_thread, 3000);
        if (state == WAIT_OBJECT_0) {
            CloseHandle(g_thread);
            g_thread = NULL;
            g_thread_id = 0;
        } else {
            menu_log("menu thread shutdown pending",
                     HRESULT_FROM_WIN32(state == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError()));
        }
    }
    ReleaseSRWLockExclusive(&g_menu_lifecycle_lock);
}
void br_request_toggle(void){
    /* F1 before the menu thread exists (direct overlay / --no-loader) used to
     * toggle a flag with no host window, so the key looked dead. Start the
     * host on first use. */
    if (!g_hwnd) br_start_menu();
    br_set_menu_visible(!InterlockedCompareExchange(&g_visible, 0, 0));
}

void br_set_menu_visible(int visible) {
    br_get()->menu_open = visible != 0;
    InterlockedExchange(&g_visible, visible != 0);
    if (g_hwnd) PostMessageW(g_hwnd, WM_NULL, 0, 0);
}
