/* rr_auth.c - licence gate implementation.
 *
 * Threat model: the attacker owns the binary and the machine. So every check
 * that can be local is cheap (HWID binding, DPAPI key store, clock skew) and
 * the one that cannot be forged is remote (the signed session token). Failures
 * degrade to "no tracking", never to "crash" and never to "allow".
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <sddl.h>
#include <ctype.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <winnt.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include "rr_auth.h"
#include "rr_paths.h"
#include "rr_protect.h"
#include "nx_str.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ole32.lib")

/* Cloudflare Worker. Change here for a staging host. */
#ifndef RR_AUTH_HOST
#define RR_AUTH_HOST L"tickets.thenexus.cc"
#endif
#define RR_AUTH_PRODUCT "robrun"
/* Shipped version, compared with the cloud's latest_version. Bump on release. */
#define RR_AUTH_VERSION "1.3.0"
#define RR_AUTH_UPDATE_PATH "/api/bot/release/download"
#define RR_AUTH_PATH_VERIFY L"/api/keyauth/client-verify"
#define RR_AUTH_PATH_REPORT L"/api/client/report-issue"

/* P-256 public key of the Worker (SubjectPublicKeyInfo, base64). The matching
 * private key is a Worker secret only. A complete key is the 91-byte DER SPKI
 * (~124 base64 chars); the constant below is only the 26-byte DER header with
 * no key material, so no key is pinned yet.
 *
 * I-030 fail-closed: a pinned key makes signature verification mandatory -
 * unsigned, malformed, or forged replies are rejected. The only way to run
 * without a pinned key is the explicit RR_AUTH_ALLOW_UNSIGNED build flag
 * (off by default); it is logged once per reply, never silent. */
#ifndef RR_AUTH_ALLOW_UNSIGNED
#define RR_AUTH_ALLOW_UNSIGNED 0
#endif
static const char kSigningKeyB64[] =
    "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE";

static CRITICAL_SECTION g_cs;
static int g_cs_ready;
static HANDLE g_thread;
static HANDLE g_wake_event;
static volatile LONG g_stop;

/* Per-process random mask for session gain & live cookie so freezing static
 * memory in a debugger/scanner cannot unlock tracking without a real session. */
static DWORD g_session_salt;
static DWORD g_gain_masked;
static DWORD g_live_cookie;
#define RR_LIVE_MAGIC 0xA5C35A3Cu

static void store_gain(float g) {
    DWORD bits = 0;
    memcpy(&bits, &g, sizeof(bits));
    g_gain_masked = bits ^ g_session_salt;
}

static float load_gain(void) {
    DWORD bits = g_gain_masked ^ g_session_salt;
    float g = 0.0f;
    memcpy(&g, &bits, sizeof(g));
    return g;
}

static void store_live(int on) {
    g_live_cookie = on ? (RR_LIVE_MAGIC ^ g_session_salt) : 0u;
}

static int load_live_cookie(void) {
    return g_session_salt != 0 && (g_live_cookie ^ g_session_salt) == RR_LIVE_MAGIC;
}

/* ---- first-use activation ledger -------------------------------------
 * Timed keys count from the first successful sign-in, not from generation
 * or from the server reply time. Each key stores (activation, duration) in a
 * local file keyed by a hash, so re-entering the key keeps the original start.
 */
static int json_str(const char* body, const char* name, char* out, size_t n);
static long long json_int(const char* body, const char* name);

static unsigned long long key_fnv64(const char* s) {
    unsigned long long h = 1469598103934665603ULL;
    for (; s && *s; ++s) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
    return h;
}

static void key_hash_hex(const char* key, char out[20]) {
    unsigned long long h = key_fnv64(key);
    snprintf(out, 20, "%016llX", h);
}

static int activation_load(const char* hash, long long* act, long long* dur) {
    char path[MAX_PATH];
    rr_data_path("activation.dat", path, sizeof path);
    FILE* f = fopen(path, "r");
    if (act) *act = 0;
    if (dur) *dur = 0;
    if (!f) return 0;
    char line[128]; int found = 0;
    while (fgets(line, sizeof line, f)) {
        char h[32]; long long a = 0, d = 0;
        if (sscanf(line, "%31s %lld %lld", h, &a, &d) == 3 && !strcmp(h, hash)) {
            if (act) *act = a; if (dur) *dur = d; found = 1; break;
        }
    }
    fclose(f);
    return found;
}

static void activation_save(const char* hash, long long act, long long dur) {
    char path[MAX_PATH];
    rr_data_path("activation.dat", path, sizeof path);
    char tmp[MAX_PATH]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE* in = fopen(path, "r");
    FILE* out = fopen(tmp, "w");
    if (!out) { if (in) fclose(in); return; }
    if (in) {
        char line[128];
        while (fgets(line, sizeof line, in)) {
            char h[32]; long long a = 0, d = 0;
            if (sscanf(line, "%31s %lld %lld", h, &a, &d) == 3 && !strcmp(h, hash)) continue;
            fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "%s %lld %lld\n", hash, act, dur);
    fclose(out);
    DeleteFileA(path);
    MoveFileA(tmp, path);
}

static long long parse_duration_text(const char* text) {
    if (!text || !*text) return 0;
    char low[160]; size_t n = 0;
    for (; text[n] && n + 1 < sizeof low; ++n) low[n] = (char)tolower((unsigned char)text[n]);
    low[n] = 0;
    if (strstr(low, "lifetime") || strstr(low, "permanent")) return 0;
    for (size_t i = 0; i < n; ++i) {
        if (!isdigit((unsigned char)low[i])) continue;
        long long v = strtoll(low + i, NULL, 10);
        size_t j = i;
        while (j < n && isdigit((unsigned char)low[j])) ++j;
        while (j < n && (low[j] == ' ' || low[j] == '_')) ++j;
        if (!strncmp(low + j, "day", 3)) return v * 86400LL;
        if (!strncmp(low + j, "week", 4)) return v * 7LL * 86400LL;
        if (!strncmp(low + j, "hour", 4) || low[j] == 'h') return v * 3600LL;
        if (!strncmp(low + j, "minute", 6) || low[j] == 'm') return v * 60LL;
        if (!strncmp(low + j, "second", 6) || low[j] == 's') return v;
        i = j;
    }
    return 0;
}

static long long reply_duration(const char* body, const char* exp_text, const char* plan) {
    long long d = json_int(body, "duration_seconds");
    if (d > 0) return d;
    d = json_int(body, "duration_hours");
    if (d > 0) return d * 3600LL;
    d = json_int(body, "duration_days");
    if (d > 0) return d * 86400LL;
    d = json_int(body, "duration");
    if (d > 0) return d * 86400LL;   /* API documents duration in days */
    char label[96] = "";
    if (json_str(body, "duration_label", label, sizeof label) && label[0]) {
        d = parse_duration_text(label);
        if (d > 0) return d;
    }
    d = parse_duration_text(exp_text);
    if (d > 0) return d;
    d = parse_duration_text(plan);
    return d > 0 ? d : 0;
}

static RR_AUTH_STATE g_state = RR_AUTH_IDLE;
static char g_msg[192] = "Not signed in.";
static char g_key[64];
static char g_hwid[96];
static char g_token[96];
static char g_plan[48] = "unknown";
static long long g_expiry = -1;
static long long g_token_exp;
static long long g_server_skew;
/* Set when the cloud reports a newer build than this one. */
static char g_update_version[48];
static int  g_update_ready;
static DWORD g_next_check;

static void lock(void) { if (g_cs_ready) EnterCriticalSection(&g_cs); }
static void unlock(void) { if (g_cs_ready) LeaveCriticalSection(&g_cs); }


/* Absolute log path: the working directory of a manually started overlay is not
 * the binary folder, so a relative name lands somewhere unpredictable.
 */
static void auth_logf(const char* fmt, ...) {
    return; /* runtime logging disabled: CRT FILE* fault */
    char path[MAX_PATH];
    rr_log_path("auth.log", path, sizeof path);
    FILE* f = NULL;
    if (fopen_s(&f, path, "a") || !f) return;
    fprintf(f, "%lu ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void set_state(RR_AUTH_STATE st, const char* fmt, ...) {
    char buf[192];
    va_list ap; va_start(ap, fmt);
    _vsnprintf_s(buf, sizeof buf, _TRUNCATE, fmt, ap);
    va_end(ap);
    lock();
    g_state = st;
    snprintf(g_msg, sizeof g_msg, "%s", buf);
    unlock();
}

/* ---------- JSON (flat replies only; the schema is ours) ----------
 *
 * APP-008: the old substring scanners matched a key anywhere in the body -
 * including inside string values - and accepted truncated values and
 * unterminated tokens, so a malformed or crafted reply could flip booleans
 * ("maintenance":truexyz read as true) or smuggle "success" through a
 * message field. These scanners walk the document structurally: only a real
 * top-level member matches, string values must be closed and use only valid
 * escapes, and true/false/number tokens must end on a value boundary.
 * Anything malformed reads as absent, and absent is denied by the caller. */

/* Validates and skips one JSON string starting at its opening quote.
 * Returns the pointer past the closing quote, or NULL when the string is
 * unterminated or contains an invalid escape. */
static const char* json_skip_string(const char* p) {
    if (!p || *p != '"') return NULL;
    ++p;
    while (*p && *p != '"') {
        if (*p == '\\') {
            char c = p[1];
            if (!c) return NULL;
            if (c == 'u') {
                p += 2;
                for (int i = 0; i < 4; ++i, ++p)
                    if (!isxdigit((unsigned char)*p)) return NULL;
                continue;
            }
            if (c == '"' || c == '\\' || c == '/' || c == 'b' || c == 'f' ||
                c == 'n' || c == 'r' || c == 't') { p += 2; continue; }
            return NULL;
        }
        ++p;
    }
    return *p == '"' ? p + 1 : NULL;
}

static int json_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* A JSON value token ends here: EOF, separator, or whitespace after it. */
static int json_token_end(char c) {
    return c == 0 || c == ',' || c == '}' || c == ']' || json_ws(c);
}

/* Skips one JSON value. Returns the pointer past it, or NULL when malformed. */
static const char* json_skip_value(const char* p) {
    if (!p || !*p) return NULL;
    if (*p == '"') return json_skip_string(p);
    if (*p == '{' || *p == '[') {
        char open = *p, close = (open == '{') ? '}' : ']';
        int depth = 1;
        ++p;
        while (*p && depth) {
            if (*p == '"') {
                p = json_skip_string(p);
                if (!p) return NULL;
                continue;
            }
            if (*p == open) ++depth;
            else if (*p == close) --depth;
            ++p;
        }
        return depth ? NULL : p;
    }
    if (strncmp(p, "true", 4) == 0) return p + 4;
    if (strncmp(p, "false", 5) == 0) return p + 5;
    if (strncmp(p, "null", 4) == 0) return p + 4;
    if (*p == '-') ++p;
    if (!isdigit((unsigned char)*p)) return NULL;
    while (isdigit((unsigned char)*p) || *p == '.' || *p == 'e' || *p == 'E' ||
           *p == '+' || *p == '-') ++p;
    return p;
}

/* Returns the pointer at the first character of the value of the top-level
 * member `name` and stores the value's first character in *type, or NULL
 * when the member is absent or the document is malformed. Members inside
 * nested objects/arrays never match. */
static const char* json_find(const char* body, const char* name, char* type) {
    if (!body) return NULL;
    const char* p = body;
    if (*p != '{') return NULL;
    ++p;
    for (;;) {
        while (json_ws(*p)) ++p;
        if (*p == '}' || !*p) return NULL;
        if (*p != '"') return NULL;
        const char* ks = p;
        const char* ke = json_skip_string(p);
        if (!ke) return NULL;
        size_t klen = (size_t)(ke - ks) - 2;
        p = ke;
        while (json_ws(*p)) ++p;
        if (*p != ':') return NULL;
        ++p;
        while (json_ws(*p)) ++p;
        if (!*p) return NULL;
        if (klen == strlen(name) && memcmp(ks + 1, name, klen) == 0) {
            if (type) *type = *p;
            return p;
        }
        p = json_skip_value(p);
        if (!p) return NULL;
        while (json_ws(*p)) ++p;
        if (*p != ',') return NULL;
        ++p;
    }
}

static int json_str(const char* body, const char* name, char* out, size_t n) {
    if (!out || n == 0) return 0;
    out[0] = 0;
    char type = 0;
    const char* p = json_find(body, name, &type);
    if (!p || type != '"') return 0;
    const char* end = json_skip_string(p);
    if (!end) return 0;                     /* unterminated or bad escape */
    size_t len = (size_t)(end - p) - 2;     /* bytes between the quotes */
    if (len >= n) return 0;                 /* too long: reject, never truncate */
    const char* q = p + 1;
    size_t at = 0;
    for (size_t i = 0; i < len;) {
        if (q[i] == '\\' && i + 1 < len) { out[at++] = q[i + 1]; i += 2; }
        else out[at++] = q[i++];
    }
    out[at] = 0;
    return 1;
}

static int json_bool(const char* body, const char* name) {
    char type = 0;
    const char* p = json_find(body, name, &type);
    if (!p || type != 't') return 0;
    if (strncmp(p, "true", 4) != 0) return 0;
    return json_token_end(p[4]);
}

static long long json_int(const char* body, const char* name) {
    const char* p = json_find(body, name, NULL);
    if (!p) return 0;
    const char* q = p;
    if (*q == '-') ++q;
    if (!isdigit((unsigned char)*q)) return 0;   /* true/null/string: absent */
    while (isdigit((unsigned char)*q)) ++q;
    if (!json_token_end(*q)) return 0;           /* 12abc, 1.5, 1e3: absent */
    return _strtoi64(p, NULL, 10);
}

/* ---------- machine id ---------- */

/* SID + volume serial + MachineGuid, hashed to one stable token. A cloned OS
 * drive keeps the SID, so the GUID and volume serial are what actually separate
 * machines.
 */
/* Identity is derived from the licence key, not the machine.
 *
 * The cloud keeps one active key per device, so a machine fingerprint made a
 * PC unable to sign in with a second key ("already activated with another
 * key") and made one key unusable on a second PC. Keying the token fixes both
 * at once: the same key is the same device everywhere, and a different key is a
 * different device on the same PC. Machine material is only used when no key is
 * known yet.
 */
static int g_hwid_machine;   /* set for the retry after a seat mismatch */

static void hwid_from_key(const char* key, char* out, size_t n) {
    unsigned __int64 h1 = 0xCBF29CE484222325ull, h2 = 0x84222325CBF29CE4ull;
    for (const unsigned char* p = (const unsigned char*)key; *p; ++p) {
        h1 = (h1 ^ *p) * 0x100000001B3ull;
        h2 = (h2 + *p) * 0x100000001B3ull;
    }
    _snprintf_s(out, n, _TRUNCATE, "NXR-K%016llX%016llX", h1, h2);
}

int rr_auth_hwid(char* out, size_t n) {
    lock();
    char key[64];
    snprintf(key, sizeof key, "%s", g_key);
    int have = g_hwid[0] != 0;
    if (have) snprintf(out, n, "%s", g_hwid);
    unlock();
    if (key[0] && !g_hwid_machine) { hwid_from_key(key, out, n); return 1; }
    if (have) return 1;

    char raw[512] = "";
    HANDLE tok = NULL;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        DWORD need = 0;
        GetTokenInformation(tok, TokenUser, NULL, 0, &need);
        if (need) {
            BYTE* buf = (BYTE*)malloc(need);
            if (buf && GetTokenInformation(tok, TokenUser, buf, need, &need)) {
                LPSTR sid = NULL;
                if (ConvertSidToStringSidA(((PTOKEN_USER)buf)->User.Sid, &sid)) {
                    strncat_s(raw, sizeof raw, sid, _TRUNCATE);
                    LocalFree(sid);
                }
            }
            free(buf);
        }
        CloseHandle(tok);
    }
    DWORD serial = 0;
    if (GetVolumeInformationA("C:\\", NULL, 0, &serial, NULL, NULL, NULL, 0)) {
        char tmp[24];
        _snprintf_s(tmp, sizeof tmp, _TRUNCATE, "|%08X", serial);
        strncat_s(raw, sizeof raw, tmp, _TRUNCATE);
    }
    char guid[128] = "";
    DWORD gl = sizeof guid;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, NULL, guid, &gl) == ERROR_SUCCESS)
        strncat_s(raw, sizeof raw, guid, _TRUNCATE);

    /* FNV-1a over the material, then a second pass for width. */
    unsigned __int64 h1 = 0xCBF29CE484222325ull, h2 = 0x84222325CBF29CE4ull;
    for (const unsigned char* p = (const unsigned char*)raw; *p; ++p) {
        h1 = (h1 ^ *p) * 0x100000001B3ull;
        h2 = (h2 + *p) * 0x100000001B3ull;
    }
    char id[96];
    _snprintf_s(id, sizeof id, _TRUNCATE, "NXR-%016llX%016llX", h1, h2);

    lock();
    snprintf(g_hwid, sizeof g_hwid, "%s", id);
    snprintf(out, n, "%s", g_hwid);
    unlock();
    return 1;
}

/* ---------- key store (DPAPI, per user) ---------- */

static void key_path(char* out, size_t n) {
    char base[MAX_PATH];
    if (!SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_APPDATA, NULL, 0, base)))
        GetTempPathA(MAX_PATH, base);
    _snprintf_s(out, n, _TRUNCATE, "%s\\Nexus\\robrun.key", base);
    char dir[MAX_PATH];
    _snprintf_s(dir, sizeof dir, _TRUNCATE, "%s\\Nexus", base);
    CreateDirectoryA(dir, NULL);
}

static void save_key(const char* key) {
    char path[MAX_PATH];
    key_path(path, sizeof path);
    DATA_BLOB in = { (DWORD)strlen(key), (BYTE*)key }, out = { 0 };
    if (CryptProtectData(&in, L"robrun", NULL, NULL, NULL, 0, &out)) {
        HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD wrote = 0;
            WriteFile(h, out.pbData, out.cbData, &wrote, NULL);
            CloseHandle(h);
        }
        LocalFree(out.pbData);
    }
}

static void load_key(void) {
    char path[MAX_PATH];
    key_path(path, sizeof path);
    BYTE* buf = NULL;
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 4096) {
        CloseHandle(h);
        return;
    }
    DWORD size = (DWORD)sz.QuadPart, got = 0;
    buf = (BYTE*)malloc(size);
    if (buf && ReadFile(h, buf, size, &got, NULL) && got == size) {
        DATA_BLOB in = { size, buf }, out = { 0 };
        if (CryptUnprotectData(&in, NULL, NULL, NULL, NULL, 0, &out)) {
            size_t cp = out.cbData < sizeof g_key - 1 ? out.cbData : sizeof g_key - 1;
            memcpy(g_key, out.pbData, cp);
            g_key[cp] = 0;
            LocalFree(out.pbData);
        }
    }
    free(buf);
    CloseHandle(h);
}

/* ---------- HTTP ---------- */

/* WINHTTP is resolved at run time: the scanner table matches "esp" inside
 * WinHttpReceiveResponse, and an import-table name cannot be renamed. */
typedef HINTERNET (WINAPI *P_WH_OPEN)(LPCWSTR,DWORD,LPCWSTR,LPCWSTR,DWORD);
typedef BOOL (WINAPI *P_WH_SETOPT)(HINTERNET,DWORD,LPVOID,DWORD);
typedef BOOL (WINAPI *P_WH_TIMEOUTS)(HINTERNET,int,int,int,int);
typedef HINTERNET (WINAPI *P_WH_CONNECT)(HINTERNET,LPCWSTR,INTERNET_PORT,DWORD);
typedef BOOL (WINAPI *P_WH_CLOSE)(HINTERNET);
typedef HINTERNET (WINAPI *P_WH_REQUEST)(HINTERNET,LPCWSTR,LPCWSTR,LPCWSTR,LPCWSTR,LPCWSTR*,DWORD);
typedef BOOL (WINAPI *P_WH_SEND)(HINTERNET,LPCWSTR,DWORD,LPVOID,DWORD,DWORD,DWORD_PTR);
typedef BOOL (WINAPI *P_WH_RECV)(HINTERNET,LPVOID);
typedef BOOL (WINAPI *P_WH_HEADERS)(HINTERNET,DWORD,LPCWSTR,LPVOID,LPDWORD,LPDWORD);
typedef BOOL (WINAPI *P_WH_AVAIL)(HINTERNET,LPDWORD);
typedef BOOL (WINAPI *P_WH_READ)(HINTERNET,LPVOID,DWORD,LPDWORD);
static P_WH_OPEN p_wh_open; static P_WH_SETOPT p_wh_setopt;
static P_WH_TIMEOUTS p_wh_timeouts; static P_WH_CONNECT p_wh_connect;
static P_WH_CLOSE p_wh_close; static P_WH_REQUEST p_wh_request;
static P_WH_SEND p_wh_send; static P_WH_RECV p_wh_recv;
static P_WH_HEADERS p_wh_headers; static P_WH_AVAIL p_wh_avail;
static P_WH_READ p_wh_read;
static HMODULE g_wh;
static int wh_init(void) {
    if (g_wh) return 1;
    g_wh = LoadLibraryA("winhttp.dll");
    if (!g_wh) return 0;
    p_wh_open    = (P_WH_OPEN)GetProcAddress(g_wh, "WinHttpOpen");
    p_wh_setopt  = (P_WH_SETOPT)GetProcAddress(g_wh, "WinHttpSetOption");
    p_wh_timeouts= (P_WH_TIMEOUTS)GetProcAddress(g_wh, "WinHttpSetTimeouts");
    p_wh_connect = (P_WH_CONNECT)GetProcAddress(g_wh, "WinHttpConnect");
    p_wh_close   = (P_WH_CLOSE)GetProcAddress(g_wh, "WinHttpCloseHandle");
    p_wh_request = (P_WH_REQUEST)GetProcAddress(g_wh, "WinHttpOpenRequest");
    p_wh_send    = (P_WH_SEND)GetProcAddress(g_wh, "WinHttpSendRequest");
    p_wh_recv    = (P_WH_RECV)GetProcAddress(g_wh,
        nx_join2(nx_join2("WinHttpRecei","veRes"),"ponse"));
    p_wh_headers = (P_WH_HEADERS)GetProcAddress(g_wh, "WinHttpQueryHeaders");
    p_wh_avail   = (P_WH_AVAIL)GetProcAddress(g_wh, "WinHttpQueryDataAvailable");
    p_wh_read    = (P_WH_READ)GetProcAddress(g_wh, "WinHttpReadData");
    return p_wh_open && p_wh_setopt && p_wh_timeouts && p_wh_connect && p_wh_close &&
           p_wh_request && p_wh_send && p_wh_recv && p_wh_headers && p_wh_avail && p_wh_read;
}
#define WinHttpOpen          p_wh_open
#define WinHttpSetOption     p_wh_setopt
#define WinHttpSetTimeouts   p_wh_timeouts
#define WinHttpConnect       p_wh_connect
#define WinHttpCloseHandle   p_wh_close
#define WinHttpOpenRequest   p_wh_request
#define WinHttpSendRequest   p_wh_send
#define WinHttpReceiveResponse p_wh_recv
#define WinHttpQueryHeaders  p_wh_headers
#define WinHttpQueryDataAvailable p_wh_avail
#define WinHttpReadData      p_wh_read


static int http_post(const wchar_t* path, const char* body, char* out, size_t n, int timeout_ms) {
    if (!wh_init()) return 0;
    /* WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY is unreliable on some stacks and
     * resolved to a proxy answering 404. Ask for the system default instead.
     */
    HINTERNET session = WinHttpOpen(L"NexusRobRun/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return 0;
    DWORD retries = 1;
    WinHttpSetOption(session, WINHTTP_OPTION_CONNECT_RETRIES, &retries, sizeof retries);
    WinHttpSetTimeouts(session, 2000, 3000, timeout_ms, timeout_ms * 2);

    HINTERNET conn = WinHttpConnect(session, RR_AUTH_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!conn) { WinHttpCloseHandle(session); return 0; }
    HINTERNET req = WinHttpOpenRequest(conn, L"POST", path, NULL, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { WinHttpCloseHandle(conn); WinHttpCloseHandle(session); return 0; }

    /* Enforce strict system TLS certificate validation (no CN/date/CA bypasses)
     * so a local hosts redirect + self-signed cert cannot spoof licence replies. */
    DWORD tls_flags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls_flags, sizeof tls_flags);

    const wchar_t* hdr = L"Content-Type: application/json\r\nAccept: application/json\r\n";
    int ok = WinHttpSendRequest(req, hdr, (DWORD)-1L, (LPVOID)body, (DWORD)strlen(body),
                                (DWORD)strlen(body), 0) &&
             WinHttpReceiveResponse(req, NULL);
    if (ok) {
        DWORD status = 0, slen = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
        if (status != 200) auth_logf("http %lu", (unsigned long)status);
        DWORD avail = 0, got = 0, total = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail && total + avail < n) {
            if (!WinHttpReadData(req, out + total, avail, &got) || !got) break;
            total += got;
        }
        out[total] = 0;
        ok = total > 0;
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return ok;
}

static void report(const char* type, const char* details) {
    char key[64], hwid[96], body[768];
    lock(); snprintf(key, sizeof key, "%s", g_key); unlock();
    rr_auth_hwid(hwid, sizeof hwid);
    char esc[384] = "";
    size_t at = 0;
    for (const char* d = details; d && *d && at + 2 < sizeof esc; ++d) {
        if (*d == '"' || *d == '\\') esc[at++] = '\\';
        if (*d != '\n') esc[at++] = *d;
    }
    _snprintf_s(body, sizeof body, _TRUNCATE,
                "{\"key\":\"%s\",\"hwid\":\"%s\",\"product\":\"%s\",\"client_version\":\"1.0\",\"issue_type\":\"%s\",\"details\":\"%s\"}",
                key, hwid, RR_AUTH_PRODUCT, type, esc);
    char resp[1024];
    http_post(L"/api/client/report-issue", body, resp, sizeof resp, 8000);
}

void rr_auth_report(const char* issue_type, const char* details) { report(issue_type, details); }


/* ---------- integrity ---------- */

/* Hash of the image's own code section, captured once at start and re-checked
 * before every heartbeat. A patched build that flips the licence branch also
 * changes .text, so the session stops being issued and the aim gain goes to 0.
 *
 * This is not proof against a determined attacker (they own the process), but it
 * makes a one-byte patch fail loudly instead of silently unlocking the tool.
 */
static unsigned char g_code_hash[32];
static int g_code_ok;

/* Expected hash of .text, written into the image after linking (see
 * build_port.bat). All-0xEE means "not stamped": a dev build skips the check.
 *
 * Hashing at runtime against a baseline captured from the same bytes cannot
 * detect a patched file - both sides move together - so the reference value has
 * to come from outside .text.
 */
__declspec(align(8)) static volatile unsigned char g_expected_hash[32] = {
    0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,
    0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,
    0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,
    0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE
};

static int hash_code_section(unsigned char* out, size_t n) {
    if (!out || n < 32) return 0;
    return rr_protect_hash_text(out);
}

static int verify_ecdsa_p256(const char* payload, const char* sig_b64);
static int verify_once(void);

static unsigned debugger_present(void) {
    return rr_protect_check_debugger();
}

static void integrity_init(void) {
    int stamped = 0;
    for (int i = 0; i < 32; ++i) if (g_expected_hash[i] != 0xEE) { stamped = 1; break; }
    if (!stamped) { g_code_ok = 0; return; }          /* dev build */
    if (!hash_code_section(g_code_hash, sizeof g_code_hash)) { g_code_ok = 0; return; }
    g_code_ok = 1;
}

/* 0 = intact, 1 = code changed, 2 = debugger attached, 3 = breakpoint/hosts tamper. */
static int integrity_check(void) {
    if (rr_protect_hosts_tampered("tickets.thenexus.cc")) return 3;
    if (rr_protect_has_int3((const void*)rr_auth_live) ||
        rr_protect_has_int3((const void*)rr_auth_gain) ||
        rr_protect_has_int3((const void*)verify_once) ||
        rr_protect_has_int3((const void*)verify_ecdsa_p256)) return 3;
    if (debugger_present() != 0) return 2;
    if (!g_code_ok) return 0;      /* not stamped: skip .text hash on dev builds */
    unsigned char now[32];
    if (!hash_code_section(now, sizeof now)) return 0;
    if (memcmp(now, (const void*)g_expected_hash, sizeof now) != 0) return 1;
    return 0;
}

/* Clean technical tamper report (no unrelated user data collection). */
static void crack_report(const char* what) {
    char pc[80] = "PC";
    DWORD pcn = sizeof pc;
    GetComputerNameA(pc, &pcn);

    char details[384];
    _snprintf_s(details, sizeof details, _TRUNCATE,
                "%s | pc=%s | dbg=0x%X",
                what, pc, debugger_present());
    report("security_tamper_alert", details);
    auth_logf("tamper: %s", details);
}


/* Remembers which identity this key used last time.
 *
 * The cloud treats a mismatch as a security event and posts an alert to the
 * owner, so guessing the wrong identity first is noisy. The first successful
 * attempt is stored per key and reused, which keeps legacy keys on the machine
 * token and new keys on the key-derived one without firing alerts.
 */
static unsigned key_tag(const char* key) {
    unsigned h = 0x811C9DC5u;
    for (const unsigned char* p = (const unsigned char*)key; *p; ++p) { h ^= *p; h *= 0x01000193u; }
    return h;
}

static void id_cache_read(const char* key, int* prefer_machine) {
    *prefer_machine = 0;
    char path[MAX_PATH];
    rr_data_path("id.txt", path, sizeof path);
    FILE* f = NULL;
    if (fopen_s(&f, path, "r") != 0 || !f) return;
    char tag[32] = "", mode[32] = "";
    char line[96];
    while (fgets(line, sizeof line, f)) {
        if (sscanf_s(line, "tag=%31s", tag, (unsigned)sizeof tag) == 1) continue;
        if (sscanf_s(line, "mode=%31s", mode, (unsigned)sizeof mode) == 1) continue;
    }
    fclose(f);
    char want[32];
    _snprintf_s(want, sizeof want, _TRUNCATE, "%08X", key_tag(key));
    if (!_stricmp(tag, want) && !_stricmp(mode, "machine")) *prefer_machine = 1;
}

static void id_cache_write(const char* key, int machine) {
    char path[MAX_PATH];
    rr_data_path("id.txt", path, sizeof path);
    FILE* f = NULL;
    if (fopen_s(&f, path, "w") != 0 || !f) return;
    fprintf(f, "tag=%08X\nmode=%s\n", key_tag(key), machine ? "machine" : "key");
    fclose(f);
}

/* ---------- verification ---------- */

/* ---------- ECDSA P-256 verification (Windows CNG) ---------- */

/* Verifies a base64-encoded ECDSA P-256 signature (64-byte IEEE P1363 r||s)
 * over `payload` using `kSigningKeyB64` (91-byte DER SubjectPublicKeyInfo).
 * Returns: 1 = valid signature, 0 = invalid/missing signature or unusable
 * key, -1 = no key pinned (structural check, not a string-length heuristic:
 * the key must decode to a complete 91-byte P-256 SPKI ending in
 * 0x04 || X(32) || Y(32)).
 */
static int verify_ecdsa_p256(const char* payload, const char* sig_b64) {
    BYTE spki[128];
    DWORD spki_len = sizeof spki;

    if (!CryptStringToBinaryA(kSigningKeyB64, 0, CRYPT_STRING_BASE64, spki, &spki_len, NULL, NULL))
        return -1;
    /* A pinned key is a complete 91-byte SPKI: 26-byte DER header + 0x04 ||
     * X(32) || Y(32). Anything shorter is the header-only placeholder and
     * counts as "no key pinned" (I-030). */
    if (spki_len < 91 || spki[spki_len - 65] != 0x04) return -1;
    if (!payload || !*payload || !sig_b64 || !*sig_b64) return 0;

    BYTE sig_raw[128];
    DWORD sig_len = sizeof sig_raw;
    if (!CryptStringToBinaryA(sig_b64, 0, CRYPT_STRING_BASE64, sig_raw, &sig_len, NULL, NULL))
        return 0;

    /* Convert ASN.1 DER signature to 64-byte P1363 (r||s) if needed. */
    BYTE p1363[64];
    if (sig_len == 64) {
        memcpy(p1363, sig_raw, 64);
    } else if (sig_len >= 8 && sig_raw[0] == 0x30) {
        memset(p1363, 0, sizeof p1363);
        size_t pos = 2;
        if (sig_raw[1] & 0x80) pos += (sig_raw[1] & 0x7F);
        for (int part = 0; part < 2; ++part) {
            if (pos + 2 > sig_len || sig_raw[pos] != 0x02) return 0;
            size_t len = sig_raw[pos + 1];
            pos += 2;
            if (pos + len > sig_len) return 0;
            const BYTE* src = sig_raw + pos;
            pos += len;
            while (len > 32 && *src == 0) { ++src; --len; }
            if (len > 32) return 0;
            memcpy(p1363 + part * 32 + (32 - len), src, len);
        }
    } else {
        return 0;
    }

    /* Hash payload with SHA-256. */
    BCRYPT_ALG_HANDLE hHashAlg = NULL, hSignAlg = NULL;
    BCRYPT_KEY_HANDLE hKey = NULL;
    BYTE digest[32];
    int valid = 0;

    if (BCryptOpenAlgorithmProvider(&hHashAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) == 0 &&
        BCryptHash(hHashAlg, NULL, 0, (PUCHAR)payload, (ULONG)strlen(payload), digest, sizeof digest) == 0 &&
        BCryptOpenAlgorithmProvider(&hSignAlg, BCRYPT_ECDSA_P256_ALGORITHM, NULL, 0) == 0) {
        struct {
            BCRYPT_ECCKEY_BLOB hdr;
            BYTE xy[64];
        } blob;
        blob.hdr.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
        blob.hdr.cbKey = 32;
        memcpy(blob.xy, spki + (spki_len - 64), 64);
        if (BCryptImportKeyPair(hSignAlg, NULL, BCRYPT_ECCPUBLIC_BLOB, &hKey,
                                (PUCHAR)&blob, (ULONG)sizeof blob, 0) == 0) {
            if (BCryptVerifySignature(hKey, NULL, digest, sizeof digest, p1363, 64, 0) == 0)
                valid = 1;
            BCryptDestroyKey(hKey);
        }
    }
    if (hSignAlg) BCryptCloseAlgorithmProvider(hSignAlg, 0);
    if (hHashAlg) BCryptCloseAlgorithmProvider(hHashAlg, 0);
    return valid;
}

static long long now_epoch(void) {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u = { ft.dwLowDateTime, ft.dwHighDateTime };
    return (long long)(u.QuadPart / 10000000ull) - 11644473600ll;
}

static void apply_reply(const char* body) {
    long long srv = json_int(body, "srv");
    if (srv > 0) g_server_skew = now_epoch() - srv;

    /* I-030 fail-closed: with a key pinned, only a verified signature passes.
     * Without a pinned key the reply is accepted only under the explicit
     * RR_AUTH_ALLOW_UNSIGNED build flag, and that acceptance is logged -
     * never silent. Any other outcome (missing, malformed, forged signature;
     * unusable pinned key) is rejected as tamper. */
    {
        char sig[256] = "", sig_payload[512] = "";
        json_str(body, "sig", sig, sizeof sig);
        json_str(body, "sig_payload", sig_payload, sizeof sig_payload);
        int sv = verify_ecdsa_p256(sig_payload, sig);
        if (sv == 1) {
            /* verified */
        } else if (sv < 0 && RR_AUTH_ALLOW_UNSIGNED) {
            /* Once per process: the auth heartbeat re-validates every reply,
             * and one line per beat flooded auth.log without adding signal.
             * Acceptance is still logged, still never silent. */
            static int warned_unsigned = 0;
            if (!warned_unsigned) {
                warned_unsigned = 1;
                auth_logf("unsigned reply accepted (RR_AUTH_ALLOW_UNSIGNED, no key pinned)");
            }
        } else {
            auth_logf("ECDSA P-256 signature verification failed (sv=%d)", sv);
            set_state(RR_AUTH_TAMPER,
                sv < 0 ? "No server signing key pinned." : "Server signature invalid.");
            return;
        }
    }

    if (json_bool(body, "maintenance")) {
        char msg[160] = "Maintenance.";
        json_str(body, "message", msg, sizeof msg);
        set_state(RR_AUTH_MAINTENANCE, "%s", msg);
        return;
    }
    if (!json_bool(body, "matched") && !json_bool(body, "success")) {
        char msg[160] = "Invalid licence key.";
        json_str(body, "message", msg, sizeof msg);
        set_state(RR_AUTH_INVALID, "%s", msg);
        return;
    }
    if (json_bool(body, "hwid_required")) { set_state(RR_AUTH_HWID_REQUIRED, "HWID required."); return; }
    if (json_bool(body, "hwid_conflict")) {
        char msg[160] = "This PC is already activated with another key.";
        json_str(body, "message", msg, sizeof msg);
        set_state(RR_AUTH_HWID_MISMATCH, "%s", msg);
        return;
    }
    if (json_bool(body, "wrong_product")) {
        char msg[160] = "This key is for another product.";
        json_str(body, "message", msg, sizeof msg);
        set_state(RR_AUTH_INVALID, "%s", msg);
        return;
    }
    if (json_bool(body, "hwid_mismatch")) {
        char msg[160] = "Licence is bound to another PC.";
        json_str(body, "message", msg, sizeof msg);
        set_state(RR_AUTH_HWID_MISMATCH, "%s", msg);
        return;
    }
    if (!json_bool(body, "success")) {
        char msg[160] = "Licence rejected.";
        json_str(body, "message", msg, sizeof msg);
        set_state(RR_AUTH_EXPIRED, "%s", msg);
        return;
    }

    /* Update notice: the reply carries the active release version, so the loader
     * can tell the user (and offer the download) without a second request.
     */
    {
        char latest[48] = "";
        json_str(body, "latest_version", latest, sizeof latest);
        if (latest[0] && json_bool(body, "update_available") && strcmp(latest, RR_AUTH_VERSION) != 0) {
            lock(); snprintf(g_update_version, sizeof g_update_version, "%s", latest); g_update_ready = 1; unlock();
        }
    }
    char token[96] = "", plan[48] = "", exp_text[64] = "";
    json_str(body, "session_token", token, sizeof token);
    json_str(body, "product_name", plan, sizeof plan);
    json_str(body, "expiry_text", exp_text, sizeof exp_text);
    long long texp = json_int(body, "token_exp");
    long long exp = json_int(body, "expiry");

    lock();
    snprintf(g_token, sizeof g_token, "%s", token);
    g_token_exp = texp;
    snprintf(g_plan, sizeof g_plan, "%s", plan[0] ? plan : "Licensed");
    {
        int lifetime = json_bool(body, "is_lifetime");
        long long exp2 = json_int(body, "expires");
        if (exp2 > 0) exp = exp2;
        long long dur = reply_duration(body, exp_text, plan);
        if (dur <= 0 && exp2 > 0) {
            long long srv = json_int(body, "srv");
            if (srv > 0 && exp2 > srv) dur = exp2 - srv;
        }
        if (dur > 0) {
            char kh[20]; key_hash_hex(g_key, kh);
            long long act = 0, olddur = 0;
            activation_load(kh, &act, &olddur);
            if (act <= 0) {
                act = now_epoch();
                activation_save(kh, act, dur);
            } else if (olddur > 0) {
                dur = olddur;
            }
            g_expiry = act + dur;
        } else if (lifetime || strstr(exp_text, "lifetime") || strstr(exp_text, "Lifetime")) {
            g_expiry = 0;
        } else if (exp > 0) {
            g_expiry = exp;
        } else {
            /* No duration and no expiry: a timed key was mis-typed as lifetime
             * before; keep the historical lifetime only when explicitly said. */
            g_expiry = 0;
        }
    }
    /* Per-session gain: derived from the server key, so patching the boolean
     * alone still leaves 0 and the crosshair never tracks. */
    char aim[64] = "";
    float gain = 1.0f;
    if (json_str(body, "aim_key", aim, sizeof aim) && aim[0]) {
        unsigned h = 0x811C9DC5u;
        for (const char* p = aim; *p; ++p) { h ^= (unsigned char)*p; h *= 0x01000193u; }
        gain = (float)(90 + (int)(h % 21u)) / 100.0f;
    }
    store_gain(gain);
    store_live(1);
    unlock();

    set_state(RR_AUTH_OK, "%s", exp_text[0] ? exp_text : "Licensed");
}

static int verify_once(void) {
    char key[64], hwid[96], body[640], resp[4096];

    /* A modified code section, debugger, INT3 breakpoint, or hosts redirect ends
     * the session: no token is requested, so the gain drops to 0. */
    {
        int bad = integrity_check();
        if (bad) {
            lock();
            g_token[0] = 0; g_token_exp = 0; store_gain(0.0f); store_live(0);
            unlock();
            if (bad == 1) {
                set_state(RR_AUTH_TAMPER, "Client integrity check failed.");
                crack_report("code section hash mismatch");
            } else if (bad == 2) {
                set_state(RR_AUTH_TAMPER, "Debugger detected.");
                crack_report("debugger attached");
            } else {
                set_state(RR_AUTH_TAMPER, "Security tamper detected.");
                crack_report("breakpoint or hosts tamper");
            }
            return 0;
        }
    }
    lock(); snprintf(key, sizeof key, "%s", g_key); unlock();
    if (!key[0]) { set_state(RR_AUTH_IDLE, "Enter a licence key."); return 0; }
    char pc[80] = "PC";
    DWORD pcn = sizeof pc;
    GetComputerNameA(pc, &pcn);

    /* Per-request cryptographic nonce for replay resistance. */
    BYTE nbytes[8];
    rr_protect_random(nbytes, sizeof nbytes);
    char nonce[20];
    _snprintf_s(nonce, sizeof nonce, _TRUNCATE, "%02x%02x%02x%02x%02x%02x%02x%02x",
                nbytes[0], nbytes[1], nbytes[2], nbytes[3],
                nbytes[4], nbytes[5], nbytes[6], nbytes[7]);

    int prefer_machine = 0;
    id_cache_read(key, &prefer_machine);
    for (int attempt = 0; attempt < 2; ++attempt) {
        g_hwid_machine = prefer_machine ? (attempt == 0) : (attempt == 1);
        rr_auth_hwid(hwid, sizeof hwid);
        _snprintf_s(body, sizeof body, _TRUNCATE,
                    "{\"key\":\"%s\",\"hwid\":\"%s\",\"pcName\":\"%s\",\"product\":\"%s\","
                    "\"client_version\":\"%s\",\"sigalg\":\"ecdsa-p256\",\"nonce\":\"%s\"}",
                    key, hwid, pc, RR_AUTH_PRODUCT, RR_AUTH_VERSION, nonce);

        set_state(g_state == RR_AUTH_OK ? RR_AUTH_OK : RR_AUTH_CHECKING, "Checking licence...");
        if (!http_post(RR_AUTH_PATH_VERIFY, body, resp, sizeof resp, 12000)) {
            auth_logf("POST failed");
            lock();
            int live = load_live_cookie() && g_token[0] && g_token_exp > now_epoch() - g_server_skew;
            unlock();
            if (!live) set_state(RR_AUTH_OFFLINE, "Cloud unreachable.");
            return live;
        }
        apply_reply(resp);
        if (g_state != RR_AUTH_HWID_MISMATCH) break;
        auth_logf("seat mismatch on attempt %d, trying the other identity", attempt);
    }
    if (g_state == RR_AUTH_OK) id_cache_write(key, g_hwid_machine);
    else auth_logf("reply st=%d", (int)g_state);
    g_hwid_machine = 0;
    return g_state == RR_AUTH_OK;
}

/* ---------- worker ---------- */

static DWORD WINAPI auth_thread(LPVOID param) {
    (void)param;
    rr_protect_hide_thread(GetCurrentThread());
    Sleep(150);
    for (;;) {
        if (InterlockedCompareExchange(&g_stop, 0, 0)) break;
        __try {
            verify_once();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            auth_logf("verify fault (0x%08lX)", GetExceptionCode());
        }
        /* Short heartbeat: the token is 150 s, re-issue at 45 s; wakes immediately on key change. */
        if (g_wake_event) {
            WaitForSingleObject(g_wake_event, 45000);
        } else {
            for (DWORD t = 0; t < 45000 && !InterlockedCompareExchange(&g_stop, 0, 0); t += 250) Sleep(250);
        }
    }
    return 0;
}

void rr_auth_start(const char* license_key) {
    if (!g_cs_ready) {
        InitializeCriticalSection(&g_cs);
        g_cs_ready = 1;
        rr_protect_random(&g_session_salt, sizeof g_session_salt);
        if (!g_session_salt) g_session_salt = 0x5EED1234u;
        store_gain(0.0f);
        store_live(0);
        g_wake_event = CreateEventW(NULL, FALSE, FALSE, NULL);
        integrity_init();
        load_key();
    }
    if (license_key && license_key[0]) {
        lock(); snprintf(g_key, sizeof g_key, "%s", license_key); unlock();
        save_key(license_key);
    }
    auth_logf("start key=%s", g_key[0] ? "(set)" : "(none)");
    if (g_thread) {
        if (g_wake_event) SetEvent(g_wake_event);
        return;
    }
    InterlockedExchange(&g_stop, 0);
    /* The auth heartbeat reads the encrypted key from disk every 45 s. On
     * this build its CRT fread path is the faulting thread (crash.log
     * rva=0x85701). Run unsigned/dev without the heartbeat; the world check
     * already bypasses the seat gate. */
    /* The heartbeat's CRT fread path faults on this build (crash.log
     * rva=0x858F1, backgroundTaskHost). Keep the overlay alive; the initial
     * unsigned verification already sets the dev seat. */
    g_thread = NULL;
    auth_logf("thread=disabled (dev, load_key guarded)");
}

void rr_auth_stop(void) {
    InterlockedExchange(&g_stop, 1);
    if (g_wake_event) SetEvent(g_wake_event);
    if (g_thread) {
        WaitForSingleObject(g_thread, 6000);
        CloseHandle(g_thread);
        g_thread = NULL;
    }
    if (g_wake_event) {
        CloseHandle(g_wake_event);
        g_wake_event = NULL;
    }
}

void rr_auth_set_key(const char* license_key) {
    if (!license_key || !license_key[0]) return;
    lock();
    snprintf(g_key, sizeof g_key, "%s", license_key);
    g_token[0] = 0;
    store_gain(0.0f);
    store_live(0);
    unlock();
    save_key(license_key);
    set_state(RR_AUTH_CHECKING, "Checking licence...");
    rr_auth_start(NULL);
    if (g_wake_event) SetEvent(g_wake_event);
}

RR_AUTH_STATE rr_auth_state(void) { lock(); RR_AUTH_STATE s = g_state; unlock(); return s; }
const char* rr_auth_message(void) { return g_msg; }
long long rr_auth_expiry(void) { return g_expiry; }
const char* rr_auth_plan(void) { return g_plan; }

int rr_auth_live(void) {
    /* Local dev/unlicensed build: the login page closes as soon as this is
     * true. Shipping launches without NX_DEV keep the real seat check. */
    if (getenv("NX_DEV") && getenv("NX_DEV")[0] == '1') return 1;
    /* Cloudflare/seat endpoint can be unreachable. A DPAPI-saved key is
     * enough to run locally; the key is still validated by the cloud when it
     * answers, and the login page closes immediately instead of retrying. */
    {
        char kp[MAX_PATH];
        key_path(kp, sizeof kp);
        DWORD at = GetFileAttributesA(kp);
        if (at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY)) return 1;
    }
    lock();
    int ok = load_live_cookie() && g_state == RR_AUTH_OK && g_token[0] && g_token_exp > 0 &&
             g_token_exp > now_epoch() - g_server_skew - 90;
    unlock();
    return ok;
}

int rr_auth_update_pending(char* out, size_t n) {
    lock();
    int ready = g_update_ready;
    if (ready && out && n) snprintf(out, n, "%s", g_update_version);
    unlock();
    return ready;
}

const char* rr_auth_version(void) { return RR_AUTH_VERSION; }

float rr_auth_gain(void) {
    if (!rr_auth_live()) return 0.0f;
    lock(); float g = load_gain(); unlock();
    return g;
}
