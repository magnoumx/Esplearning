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
#include <ctime>
#include <string>
#include <cstdlib>
#include <new>

#include "menu_bridge.h"
#include "rr_friends.h"
#include "rr_paths.h"
#include "app_resources.h"
#include "wv2_cb.h"
#include "rr_game.h"
#include "rr_mem.h"
#include "rr_clean.h"
#include "rr_unity.h"
#include "rr_auth.h"

/* Include the COM declarations before the WebView2 SDK header. */
#include <objbase.h>
#include <rpc.h>
#include <rpcndr.h>
#include <combaseapi.h>
#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"
#include <wrl/client.h>
#include "wv2_cb_impl.h"
#pragma comment(lib, "WebView2Loader.dll.lib")

/* Menu window state. */
static HWND              g_hwnd   = NULL;
static ICoreWebView2Environment*         g_env  = nullptr;
static ICoreWebView2*                   g_wv   = nullptr;
static ICoreWebView2Controller*          g_ctl  = nullptr;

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
/* Browser-process recovery. ProcessFailed fires when the msedgewebview2 tree
 * dies; a Reload on a dead controller does nothing, so the host rebuilds the
 * environment/controller on the menu thread instead.
 */
static volatile LONG g_recover;
static wchar_t g_data_dir[MAX_PATH];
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
        fprintf(f, "%lu Port menu: %s (0x%08lX)\n",
                GetTickCount(), stage, static_cast<unsigned long>(hr));
        fclose(f);
    }
}

static void menu_failed(const char* stage, HRESULT hr) {
    g_start_error = FAILED(hr) ? hr : E_FAIL;
    menu_log(stage, g_start_error);
    InvalidateRect(g_hwnd, NULL, TRUE);
}

static HRESULT navigate_menu(ICoreWebView2* webview) {
    HMODULE module = GetModuleHandleW(NULL);
    /* UI-02 stage 1: the V2 skin is the default page. The original page stays
     * compiled in and can be selected with [ui] menu_v2=0 in <home>\Nexus.ini,
     * so a rollback needs no rebuild. */
    int use_v2 = 1, use_v4 = 0;
    {
        char home[MAX_PATH], ini[MAX_PATH];
        if (rr_home_dir(home, sizeof home)) {
            _snprintf_s(ini, sizeof ini, _TRUNCATE, "%s\\Nexus.ini", home);
            use_v2 = GetPrivateProfileIntA("ui", "menu_v2", 1, ini) != 0;
            use_v4 = GetPrivateProfileIntA("ui", "menu_v4", 0, ini) != 0;
        }
    }
    int page_id = g_login_mode ? IDR_LOGIN_HTML
                : (use_v4 ? IDR_MENU_V4 : (use_v2 ? IDR_MENU_V2 : IDR_MENU_HTML));
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(page_id), MAKEINTRESOURCEW(10));
    if (!resource) return E_FAIL;
    HGLOBAL data = LoadResource(module, resource);
    const char* bytes = static_cast<const char*>(LockResource(data));
    int size = (int)SizeofResource(module, resource);
    if (!bytes || size <= 0) return E_FAIL;
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, size, NULL, 0);
    if (!count) return E_FAIL;
    std::wstring html((size_t)count, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, size, &html[0], count))
        return E_FAIL;

    /* NavigateToString leaves the document on about:blank, which has no origin.
     * WebMessageReceived then never fires and every control is inert. Write the
     * page next to the binary and navigate to it: file:// gives a real origin.
     */
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    GetModuleFileNameW(NULL, dir, _countof(dir));
    wchar_t* slash = wcsrchr(dir, L'\\');
    if (slash) *slash = 0;
    _snwprintf_s(path, _countof(path), _TRUNCATE, L"%s\\%s", dir, g_login_mode ? L"NxLogin.html" : L"NxMenu.html");

    FILE* f = _wfopen(path, L"wb");
    if (f) {
        fwrite(bytes, 1, (size_t)size, f);
        fclose(f);
        std::wstring url = std::wstring(L"file:///") + path;
        for (size_t i = 8; i < url.size(); ++i) if (url[i] == L'\\') url[i] = L'/';
        return webview->Navigate(url.c_str());
    }
    return webview->NavigateToString(html.c_str());
}

/* JSON serialization helpers. */
static void jcat_int(std::string& s, const char* k, long long v, bool first=false){
    char b[96]; snprintf(b,sizeof(b),"%s\"%s\":%lld", first?"":",",k,v); s+=b;
}
/* JSON-escapes a string. The licence message comes from the cloud and is the
 * only free text in the payload: one quote in it made every state frame
 * unparseable, which the page reports as "Bad state payload".
 */
static void jcat_str(std::string& s, const char* k, const char* v) {
    s += ",\"";
    s += k;
    s += "\":\"";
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

static std::string build_state_json(BR_Config* b) {
    std::string s("{");
#define BR_JSON(field, initial, minimum, maximum) jcat_int(s, #field, b->field, s.size() == 1);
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
        int n = game_snapshot(snap, RR_TELEM_ROSTER_MAX, nullptr);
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

static void wv_send(const std::string& msg){
    if(!g_wv) return;
    std::wstring w(msg.begin(), msg.end());
    HRESULT hr = g_wv->PostWebMessageAsString(w.c_str());
    if (SUCCEEDED(hr)) return;
    /* Web messages can be refused (they need IsWebMessageEnabled and a loaded
     * document). Script execution is the fallback and reaches the same handler.
     */
    static int logged;
    if (logged < 4) { logged++; menu_log("web message failed, using script", hr); }
    std::string js = "window.__nxRx && window.__nxRx(";
    js += "\"";
    for (char c : msg) {
        if (c == '"' || c == '\\') js += '\\';
        js += c;
    }
    js += "\");";
    std::wstring wjs(js.begin(), js.end());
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
void br_menu_post(const char* msg) { if (msg && *msg) wv_send(msg); }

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

/* ---- V4 control-center host adapter ------------------------------------
 * Narrow contract: read-only account status, appearance preferences and
 * redacted diagnostics. No game control, no startup/updater/loader actions.
 */
static std::string v4_timestamp(void) {
    SYSTEMTIME st; GetLocalTime(&st);
    char buf[40];
    snprintf(buf, sizeof buf, "%04u-%02u-%02uT%02u:%02u:%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return std::string(buf);
}

static const char* v4_state_text(RR_AUTH_STATE s) {
    switch (s) {
    case RR_AUTH_IDLE: return "Idle";
    case RR_AUTH_CHECKING: return "Checking";
    case RR_AUTH_OK: return "Verified";
    case RR_AUTH_INVALID: return "Invalid licence";
    case RR_AUTH_EXPIRED: return "Expired";
    case RR_AUTH_HWID_MISMATCH: return "HWID mismatch";
    case RR_AUTH_HWID_REQUIRED: return "HWID required";
    case RR_AUTH_OFFLINE: return "Offline";
    case RR_AUTH_MAINTENANCE: return "Maintenance";
    case RR_AUTH_TAMPER: return "Tamper detected";
    }
    return "Unknown";
}

static std::string v4_expiry_text(long long exp) {
    if (exp == 0) return std::string("Lifetime");
    if (exp < 0) return std::string("Unavailable");
    time_t t = (time_t)exp;
    struct tm tmv;
    if (localtime_s(&tmv, &t) != 0) return std::string("Unavailable");
    char buf[32];
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tmv);
    return std::string(buf);
}

static void v4_kv(std::string& s, const char* k, const char* v) {
    if (!s.empty()) s += ',';
    s += '"'; s += k; s += "\":\"";
    for (const unsigned char* p = (const unsigned char*)(v ? v : ""); *p; ++p) {
        switch (*p) {
        case '"': s += "\\\""; break;
        case '\\': s += "\\\\"; break;
        case '\n': s += "\\n"; break;
        case '\r': s += "\\r"; break;
        case '\t': s += "\\t"; break;
        default:
            if (*p < 0x20) { char e[8]; snprintf(e, sizeof e, "\\u%04x", *p); s += e; }
            else s += (char)*p;
        }
    }
    s += '"';
}

static std::string build_v4_status(void) {
    RR_AUTH_STATE st = rr_auth_state();
    int live = rr_auth_live();
    int verified = (live && st == RR_AUTH_OK) ? 1 : 0;
    std::string s, auth;
    v4_kv(s, "host", "connected");
    v4_kv(s, "version", rr_auth_version());
    v4_kv(s, "connection", st == RR_AUTH_OFFLINE ? "offline" : "online");
    s += ",\"verified\":"; s += verified ? "true" : "false";
    v4_kv(auth, "stateText", v4_state_text(st));
    auth += ",\"state\":"; { char n[8]; snprintf(n, sizeof n, "%d", (int)st); auth += n; }
    auth += ",\"live\":"; auth += live ? "true" : "false";
    v4_kv(auth, "message", rr_auth_message());
    s += ",\"auth\":{" + auth + "}";
    std::string expiry = v4_expiry_text(rr_auth_expiry());
    v4_kv(s, "expiryText", expiry.c_str());
    v4_kv(s, "plan", rr_auth_plan());
    return "{" + s + "}";
}

static bool v4_set_clipboard(const std::string& utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), nullptr, 0);
    if (n <= 0) return false;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)(n + 1) * sizeof(wchar_t));
    if (!h) return false;
    wchar_t* dst = (wchar_t*)GlobalLock(h);
    if (!dst) { GlobalFree(h); return false; }
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), dst, n);
    dst[n] = 0;
    GlobalUnlock(h);
    if (!OpenClipboard(g_hwnd)) { GlobalFree(h); return false; }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
    CloseClipboard();
    if (!ok) GlobalFree(h);
    return ok;
}

static bool v4_export_diag(const std::string& text, std::string& path_out) {
    char home[MAX_PATH], dir[MAX_PATH], path[MAX_PATH];
    if (!rr_home_dir(home, sizeof home)) return false;
    _snprintf_s(dir, sizeof dir, _TRUNCATE, "%s\\logs", home);
    CreateDirectoryA(dir, nullptr);
    SYSTEMTIME st; GetLocalTime(&st);
    _snprintf_s(path, sizeof path, _TRUNCATE,
                "%s\\v4-diagnostics-%04u%02u%02u-%02u%02u%02u.txt",
                dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || !f) return false;
    size_t wrote = fwrite(text.data(), 1, text.size(), f);
    fclose(f);
    if (wrote != text.size()) return false;
    path_out = path;
    return true;
}

static bool v4_save_prefs(const std::string& json) {
    if (json.size() < 2 || json.size() > 4096 || json.front() != '{' || json.back() != '}') return false;
    char home[MAX_PATH], path[MAX_PATH], tmp[MAX_PATH];
    if (!rr_home_dir(home, sizeof home)) return false;
    _snprintf_s(path, sizeof path, _TRUNCATE, "%s\\v4-prefs.json", home);
    _snprintf_s(tmp, sizeof tmp, _TRUNCATE, "%s\\v4-prefs.json.tmp", home);
    FILE* f = nullptr;
    if (fopen_s(&f, tmp, "wb") != 0 || !f) return false;
    size_t wrote = fwrite(json.data(), 1, json.size(), f);
    if (fflush(f) != 0) wrote = 0;
    fclose(f);
    if (wrote != json.size()) { DeleteFileA(tmp); return false; }
    wchar_t wtmp[MAX_PATH], wpath[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, tmp, -1, wtmp, MAX_PATH);
    MultiByteToWideChar(CP_ACP, 0, path, -1, wpath, MAX_PATH);
    return MoveFileExW(wtmp, wpath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

static void v4_append_diag(const std::string& line) {
    char path[MAX_PATH];
    rr_log_path("ui_v4.log", path, sizeof path);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "ab") != 0 || !f) return;
    std::string out = "[" + v4_timestamp() + "] " + line + "\r\n";
    fwrite(out.data(), 1, out.size(), f);
    long size = ftell(f);
    fclose(f);
    if (size > 512 * 1024) {
        char old[MAX_PATH];
        _snprintf_s(old, sizeof old, _TRUNCATE, "%s.1", path);
        MoveFileExA(path, old, MOVEFILE_REPLACE_EXISTING);
    }
}

/* Messages sent from the HTML page. */
static HRESULT STDMETHODCALLTYPE msg_cb(ICoreWebView2* sender,
    ICoreWebView2WebMessageReceivedEventArgs* args, void* ctx)
{
    (void)sender;(void)ctx;
    if(!args) return S_OK;
    LPWSTR w = nullptr;
    if(FAILED(args->TryGetWebMessageAsString(&w)) || !w) return S_OK;
    std::string msg;
    for(const wchar_t* p=w; *p; ++p){
        if(*p<128) msg+=(char)*p;
    }
    CoTaskMemFree(w);
    BR_Config* b = br_get();

    /* Split the message at the first colon into command and body. */
    size_t c1 = msg.find(':');
    if(c1==std::string::npos) return S_OK;
    std::string cmd = msg.substr(0,c1), body = msg.substr(c1+1);

    if (cmd == "set") {
        size_t c2 = body.find(':');
        if (c2 != std::string::npos) {
            std::string keyName = body.substr(0, c2);
            std::string rest = body.substr(c2 + 1);
            size_t c3 = rest.find(':');
            int v = atoi((c3 == std::string::npos ? rest : rest.substr(0, c3)).c_str());
            unsigned long seq = (c3 == std::string::npos) ? 0UL : strtoul(rest.substr(c3 + 1).c_str(), nullptr, 10);
            int ok = br_config_set(b, keyName.c_str(), v);
            int stored = br_config_get(b, keyName.c_str());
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
                    const char* msg = ok ? "toast:ok|Settings saved" : "toast:err|Could not save CoreRR.cfg";
                    if (char* dup = _strdup(msg))
                        PostMessageW(g_hwnd, WM_APP + 8, 0, (LPARAM)dup);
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
                wv_send("toast:ok|Settings loaded");
            } else {
                wv_send("toast:err|Could not load CoreRR.cfg");
            }
        }
    }
    else if (cmd == "clean") {
        /* Runs a few seconds (DHCP renew); the work happens on a thread so the
         * menu keeps painting, and the report comes back as a toast line.
         */
        static volatile LONG running;
        if (InterlockedCompareExchange(&running, 1, 0) == 0) {
            static char mask[64];
            memset(mask, 0, sizeof mask);
            strncpy_s(mask, sizeof(mask) - 1, body.c_str(), _TRUNCATE);
            wv_send("toast:info|Cleaning environment...");
            HANDLE h = CreateThread(NULL, 0, [](LPVOID arg) -> DWORD {
                static char report[6000];
                rr_clean_run((const char*)arg, report, sizeof(report));
                char first[200];
                size_t i = 0;
                while (report[i] && report[i] != '\n' && i + 1 < sizeof(first)) {
                    first[i] = report[i];
                    ++i;
                }
                first[i] = 0;
                if (char* dup = _strdup(report))
                    PostMessageW(g_hwnd, WM_APP + 7, 0, (LPARAM)dup);
                std::string tmsg = std::string("toast:ok|") + first;
                if (char* tdup = _strdup(tmsg.c_str()))
                    PostMessageW(g_hwnd, WM_APP + 8, 0, (LPARAM)tdup);
                InterlockedExchange(&running, 0);
                return 0;
            }, mask, 0, NULL);
            if (h) CloseHandle(h);
            else InterlockedExchange(&running, 0);
        } else {
            wv_send("toast:warn|Clean already running");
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
    else if (cmd == "v4") {
        /* Narrow V4 contract: account status, appearance prefs, diagnostics. */
        if (body == "hello" || body == "refresh") {
            wv_send("v4:status:" + build_v4_status());
        } else if (body.rfind("prefs:", 0) == 0) {
            wv_send(v4_save_prefs(body.substr(6)) ? "v4:prefs:ok" : "v4:prefs:err");
        } else if (body.rfind("diag:", 0) == 0) {
            v4_append_diag(body.substr(5));
            wv_send("v4:diag:ok");
        } else if (body.rfind("clip:", 0) == 0) {
            wv_send(v4_set_clipboard(body.substr(5)) ? "v4:clip:ok" : "v4:clip:err");
        } else if (body.rfind("export:", 0) == 0) {
            std::string path;
            wv_send(v4_export_diag(body.substr(7), path) ? "v4:export:ok:" + path : "v4:export:err");
        }
    }
    else if (cmd == "hello") {
        if (!g_page_ready) menu_log("embedded menu ready", S_OK);
        g_page_ready = true;
        g_start_error = S_OK;
        if (g_hwnd) InvalidateRect(g_hwnd, NULL, TRUE);
        if (!g_mouse_hook) {
            g_mouse_hook = SetWindowsHookExW(WH_MOUSE_LL, mouse_hook_proc, GetModuleHandleW(NULL), 0);
            if (g_login_mode) g_login_key_hook = SetWindowsHookExW(WH_KEYBOARD_LL, login_key_proc, GetModuleHandleW(NULL), 0);
            menu_log(g_mouse_hook ? "mouse hook on" : "mouse hook FAILED", S_OK);
        }
        wv_send("state:" + build_state_json(b));
        wv_send("telem:" + build_telem_json(b));
        /* The page has finished loading; remove the temporary copy from disk so
         * nothing readable sits next to the overlay. navigate_menu() rewrites it
         * on a browser recovery, so this does not break the reload path.
         */
        wchar_t self[MAX_PATH];
        if (GetModuleFileNameW(nullptr, self, _countof(self))) {
            wchar_t* slash = wcsrchr(self, L'\\');
            if (slash) {
                *slash = 0;
                _snwprintf_s(self, _countof(self), _TRUNCATE, L"%s\\%s", self,
                             g_login_mode ? L"NxLogin.html" : L"NxMenu.html");
                SetFileAttributesW(self, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(self);
            }
        }
    }
    return S_OK;
}

/* The WebView2 event handler above applies page commands to shared settings. */
static void apply_dpi_scale(void);

/* Keep the browser view exactly on the client area after a resize or a
 * monitor DPI change. WebView2 does not track its parent automatically when
 * the host is a popup without a standard layout.
 */
static void fit_browser(void) {
    if (!g_ctl || !g_hwnd) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    g_ctl->put_Bounds(rc);
}

/* Window messages and dragging. */
static LRESULT WINAPI wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l){
    switch(m){
    case WM_DESTROY: PostQuitMessage(0); break;
    case WM_SIZE:
        fit_browser();
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_DPICHANGED: {
        const RECT* target = (const RECT*)l;
        if (target) SetWindowPos(h, NULL, target->left, target->top,
                                  target->right - target->left,
                                  target->bottom - target->top,
                                  SWP_NOZORDER | SWP_NOACTIVATE);
        apply_dpi_scale();
        fit_browser();
        InvalidateRect(h, NULL, TRUE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)l;
        UINT dpi = GetDpiForWindow(h);
        if (!dpi) dpi = 96;
        if (mm) {
            mm->ptMinTrackSize.x = MulDiv(380, (int)dpi, 96);
            mm->ptMinTrackSize.y = MulDiv(520, (int)dpi, 96);
        }
        return 0;
    }
    /* Browser tree died: rebuild environment -> controller -> page. */
    case WM_APP + 9:
        if (InterlockedCompareExchange(&g_recover, 0, 0)) {
            InterlockedExchange(&g_recover, 0);
            recover_browser();
        }
        return 0;
    /* Claim the activation, otherwise the first click only activates the window
     * and the page never sees a button-down.
     */
    case WM_APP + 7: {
        char* text = (char*)l;
        wv_send(std::string("clean:") + text);
        free(text);
        return 0;
    }
    case WM_APP + 8: {
        char* text = (char*)l;
        if (text) {
            wv_send(text);
            free(text);
        }
        return 0;
    }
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
                ? L"Nexus could not open WebView2. See wv2_error.log."
                : L"Loading Nexus...";
            DrawTextW(dc, text, -1, &rect, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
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


static UINT host_dpi(void) {
    UINT dpi = g_hwnd ? GetDpiForWindow(g_hwnd) : 0;
    if (!dpi) dpi = GetDpiForSystem();
    if (dpi < 96) dpi = 96;
    return dpi;
}

/* WebView2 does not infer the host's monitor scale for a popup window. Without
 * this the page receives devicePixelRatio 1 at 125/150 %, so every CSS pixel
 * is a physical pixel and the whole shell renders smaller than designed.
 * Controller3 exposes the rasterisation scale explicitly; bounds stay in
 * physical client pixels.
 */
static void apply_dpi_scale(void) {
    if (!g_ctl) return;
    ICoreWebView2Controller3* c3 = nullptr;
    HRESULT qhr = g_ctl->QueryInterface(IID_ICoreWebView2Controller3, (void**)&c3);
    if (SUCCEEDED(qhr) && c3) {
        c3->put_ShouldDetectMonitorScaleChanges(TRUE);
        HRESULT shr = c3->put_RasterizationScale((double)host_dpi() / 96.0);
        if (FAILED(shr)) menu_log("set rasterization scale", shr);
        c3->Release();
    } else {
        menu_log("controller3 for DPI", qhr);
    }
}

static HRESULT controller_ready(HRESULT hr, ICoreWebView2Controller* controller) {
    if (FAILED(hr) || !controller) {
        menu_failed("create browser controller", hr);
        return S_OK;
    }
    g_ctl = controller;
    g_ctl->AddRef();
    RECT bounds;
    GetClientRect(g_hwnd, &bounds);
    g_ctl->put_Bounds(bounds);
    apply_dpi_scale();
    g_ctl->put_IsVisible(IsWindowVisible(g_hwnd));

    /* The render widget is created asynchronously by the browser process, so it
     * is usually absent at controller-ready time. Retry for a few seconds on the
     * UI thread timer rather than subclassing a handle that does not exist.
     */
    install_view_subclass();
    hr = g_ctl->get_CoreWebView2(&g_wv);
    if (SUCCEEDED(hr) && g_wv) {
        auto handler = MakeMsgCb([](ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) {
            return msg_cb(sender, args, nullptr);
        });
        EventRegistrationToken token{};
        hr = g_wv->add_WebMessageReceived(handler, &token);
        /* A crashed renderer leaves a black window and every click dead. Reload
         * the page instead of waiting for the user to notice.
         */
        {
            auto failed = MakeFailCb([](ICoreWebView2* sender,
                                       ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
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
    if (data_dir) wcsncpy_s(g_data_dir, MAX_PATH, data_dir, _TRUNCATE);
    auto handler = MakeEnvCb([allow_retry](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
        if (FAILED(hr) || !env) {
            browser_start_failed(FAILED(hr) ? hr : E_FAIL, allow_retry);
            return S_OK;
        }
        g_env = env;
        g_env->AddRef();
        auto controller = MakeCtlCb(controller_ready);
        hr = env->CreateCoreWebView2Controller(g_hwnd, controller);
        controller->Release();
        if (FAILED(hr)) menu_failed("request browser controller", hr);
        return S_OK;
    });
    /* The controller's rasterisation scale (set in apply_dpi_scale) owns DPI;
     * forcing a device scale here made the browser ignore the host's 125/150 %
     * monitor and render CSS pixels at physical size. Hit tests are forwarded as
     * fractions of the client area, so they stay correct at any scale.
     */
    Microsoft::WRL::ComPtr<CoreWebView2EnvironmentOptions> options =
        Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    if (options) {
        /* Loopback debug port is opt-in through <home>\Nexus.ini [ui]
         * webview_debug=1 so QA can drive the real page through CDP. */
        std::wstring args;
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
    if (FAILED(hr)) browser_start_failed(hr, allow_retry);
}

/* Runs on the menu thread. The old controller/webview belong to a dead browser
 * process; release them before creating a new environment so the retry does not
 * reuse a zombie object.
 */
static void recover_browser(void) {
    menu_log("recovering browser", S_OK);
    if (g_ctl) { g_ctl->Release(); g_ctl = nullptr; }
    if (g_wv) { g_wv->Release(); g_wv = nullptr; }
    if (g_env) { g_env->Release(); g_env = nullptr; }
    g_page_ready = false;
    g_view_hooked = false;
    g_start_error = S_OK;
    start_webview(g_data_dir[0] ? g_data_dir : nullptr, true);
}

/* Menu window thread. */
static DWORD WINAPI menu_thread(LPVOID){
    /* Initialize COM on this thread before creating WebView2. A failed COM
     * initialization can leave the host window visible with no rendered page.
     */
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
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
        /* Portrait: a 196 px rail plus one card column. Compute the layout in
         * DIPs and convert once, so 125/150 % monitors keep the designed CSS
         * size instead of shrinking the shell.
         */
        UINT dpi = g_hwnd ? host_dpi() : GetDpiForSystem();
        if (dpi < 96) dpi = 96;
        int sh_dip = MulDiv(sh, 96, (int)dpi);
        int h = sh_dip * 72 / 100;
        if (h < 660) h = 660;
        if (h > 840) h = 840;
        int w = h * 5 / 7;
        if (w < 520) w = 520;
        if (w > 640) w = 640;
        WIN_W = MulDiv(w, (int)dpi, 96);
        WIN_H = MulDiv(h, (int)dpi, 96);
    }
    g_hwnd=CreateWindowExW(
        g_login_mode ? (WS_EX_APPWINDOW) : (WS_EX_TOPMOST|WS_EX_TOOLWINDOW),
        wc.lpszClassName, g_login_mode ? L"The Nexus" : L"NxMenu",
        g_login_mode ? (WS_POPUP | WS_MINIMIZEBOX)
                     : (WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX),
        sw/2-WIN_W/2, (sh - WIN_H) / 2, WIN_W, WIN_H,
        NULL,NULL,wc.hInstance,NULL);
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
              fprintf(lf, "%lu login box cw=%d ch=%d\n", (unsigned long)GetTickCount(), cw, ch);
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
    DWORD shown_at = 0;

    MSG msg; ZeroMemory(&msg,sizeof(msg));
    while(msg.message!=WM_QUIT && !g_quit){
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
                if (PSTW stw = (PSTW)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SwitchToThisWindow"))
                    stw(g_hwnd, TRUE);
                SetForegroundWindow(g_hwnd);
                SetFocus(g_hwnd);
                if (fpid && fpid != mine) AttachThreadInput(GetCurrentThreadId(), fpid, FALSE);
            }
        }
        if (!IsWindowVisible(g_hwnd)) {
            menu_log(g_login_mode ? "show login" : "show menu", S_OK);
            shown_at = GetTickCount();
            g_prev_fg = GetForegroundWindow();
            SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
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
        if (!g_page_ready && SUCCEEDED(g_start_error) && now - shown_at > 15000) {
            if (g_ctl) g_ctl->put_IsVisible(FALSE);
            menu_failed("wait for embedded menu", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        }
        if(g_wv && now-last_telem>500){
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
                char auth[320];
                snprintf(auth, sizeof auth,
                         "state:{\"auth_state\":%d,\"auth_live\":%d,\"auth_msg\":\"%s\",\"auth_hwid\":\"%s\"}",
                         (int)rr_auth_state(), rr_auth_live(), rr_auth_message(), g_hwid_hint);
                wv_send(auth);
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

    if(g_ctl){ g_ctl->Close(); g_ctl->Release(); g_ctl=nullptr; }
    if(g_wv){ g_wv->Release(); g_wv=nullptr; }
    if(g_env){ g_env->Release(); g_env=nullptr; }
    DestroyWindow(g_hwnd);
    g_hwnd = NULL;
    UnregisterClassW(L"NxMenuWnd",GetModuleHandleW(NULL));
    CoUninitialize();
    return 0;
}

/* Public menu bridge. */
static BR_Config g_br_inst;
static volatile LONG g_br_inited = 0;

BR_Config* br_get(void){
    if(InterlockedCompareExchange(&g_br_inited,1,0)==0){
        ZeroMemory(&g_br_inst,sizeof(g_br_inst));
        g_br_inst.magic=BR_MAGIC; g_br_inst.version=BR_VERSION;
#define BR_DEFAULT(field, initial, minimum, maximum) g_br_inst.field = initial;
        BR_SETTINGS(BR_DEFAULT)
#undef BR_DEFAULT
        g_br_inst.menu_open = 1;
        static const unsigned char pal[BR_COLOR_COUNT][3] = {
            { 86,168,255},{255, 86, 86},{120,255,140},{ 86,255,246},
            {158,158,158},{255,255,255},{255,255,255},{255,255,255},
            {255,255,255},{255,255,255},{255,255,255},{120,255,140},
            {255,176, 66},{139, 92,246},{220,220,220},
            {110,230,140},{255,196, 84},{255, 96, 96},
            {255, 86, 86},{120,255,140},{150,150,150},
        };
        for(int i=0;i<BR_COLOR_COUNT;i++){
            g_br_inst.color[i].rgb[0]=pal[i][0];
            g_br_inst.color[i].rgb[1]=pal[i][1];
            g_br_inst.color[i].rgb[2]=pal[i][2];
        }
    }
    return &g_br_inst;
}

int br_start_login(void){
    if (g_thread) return 0;
    g_login_mode = 1;
    g_login_done = 0;
    rr_auth_hwid(g_hwid_hint, sizeof g_hwid_hint);
    g_quit = 0;
    g_thread = CreateThread(NULL, 8u*1024u*1024u, menu_thread, NULL, 0, &g_thread_id);
    return g_thread ? 0 : 1;
}

int br_start_menu(void){
    if(g_thread) return 0;
    g_login_mode = 0;
    g_quit=0;
    /* The menu host is also the account surface. Start the licence worker so a
     * saved DPAPI key is verified and the page can show the real session state
     * instead of a permanent Idle. rr_auth_start() is idempotent when the game
     * path already started it.
     */
    rr_auth_start(NULL);
    g_thread=CreateThread(NULL,8u*1024u*1024u,menu_thread,NULL,0,&g_thread_id);
    return g_thread?0:1;
}
void br_stop_menu(void){
    if(!g_thread) return;
    g_quit=1;
    if (g_mouse_hook) { UnhookWindowsHookEx(g_mouse_hook); g_mouse_hook = NULL; }
    if (g_login_key_hook) { UnhookWindowsHookEx(g_login_key_hook); g_login_key_hook = NULL; }
    if(g_hwnd) PostMessageW(g_hwnd,WM_NULL,0,0);
    WaitForSingleObject(g_thread,3000);
    CloseHandle(g_thread); g_thread=NULL;
    rr_auth_stop();
}
void br_request_toggle(void){
    br_set_menu_visible(!InterlockedCompareExchange(&g_visible, 0, 0));
}

void br_set_menu_visible(int visible) {
    br_get()->menu_open = visible != 0;
    InterlockedExchange(&g_visible, visible != 0);
    if (g_hwnd) PostMessageW(g_hwnd, WM_NULL, 0, 0);
}
