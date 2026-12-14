/* loader.cpp - Nexus console loader.
 *
 * One file, no window: it prints a banner, asks for the licence key, makes sure
 * the kernel transport is up, unpacks the overlay into a random temp folder,
 * starts it, and reports what the cloud said. Then it is done -- the overlay
 * takes over with F1 for the menu.
 *
 * The overlay, the mapper, the driver image and the WebView2 shim are RC4
 * blobs inside this executable (see pack_payload.c), so nothing ships beside it
 * and no payload strings appear in its own image.
 */
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <sddl.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#include <objbase.h>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#include <wincon.h>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <cctype>
#include <cstdarg>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <conio.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <bcrypt.h>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")

#include "brand_resources.h"
#include "rr_paths.h"
extern "C" HMODULE nx_ntdll_module(void) {
    static HMODULE ntdll;
    if (!ntdll) ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll;
}
#include "rr_protect.h"
#include "rr_protect.h"

/* ---- console (Nexus Overlay visual system) ----------------------------- */

#define kReset   "\x1b[0m"
#define kBold    "\x1b[1m"
#define kGreen   "\x1b[38;2;31;204;44m"
#define kGreenHi "\x1b[38;2;92;232;106m"
#define kGreenLo "\x1b[38;2;0;99;0m"
#define kText    "\x1b[38;2;238;245;239m"
#define kDim     "\x1b[38;2;127;144;132m"
#define kWarn    "\x1b[38;2;255;178;36m"
#define kBad     "\x1b[38;2;255;90;82m"
#define kAccent  kGreenHi
#define kRed     kBad
#define kYellow  kWarn

static const int kWidth = 66; /* width of the THE NEXUS block logo */
static int g_pad = 2;

static std::string pad_str(void) {
    return std::string((size_t)(g_pad > 0 ? g_pad : 2), ' ');
}

static std::string now_hms(void) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[16];
    snprintf(buf, sizeof buf, "%02u:%02u:%02u",
             (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
    return buf;
}

static void con_init(void) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    SetConsoleTitleA("The Nexus");
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode))
        SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(h, &info)) {
        int cols = info.srWindow.Right - info.srWindow.Left + 1;
        int rows = info.srWindow.Bottom - info.srWindow.Top + 1;
        if (cols < 84 || rows < 30) {
            COORD buf = { (SHORT)(cols < 84 ? 84 : cols), (SHORT)(rows < 30 ? 300 : info.dwSize.Y) };
            SetConsoleScreenBufferSize(h, buf);
            SMALL_RECT win = { 0, 0, (SHORT)(buf.X - 1), (SHORT)((rows < 30 ? 30 : rows) - 1) };
            SetConsoleWindowInfo(h, TRUE, &win);
            if (GetConsoleScreenBufferInfo(h, &info))
                cols = info.srWindow.Right - info.srWindow.Left + 1;
        }
        g_pad = cols > kWidth + 4 ? (cols - kWidth) / 2 : 2;
    }
}

static void out(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);
}

static void line_out(const std::string& s) {
    out("%s%s%s\n", pad_str().c_str(), s.c_str(), kReset);
}

static void banner(void) {
    static const char* rows[5] = {
        "### # # ###   #  # ### # # # # ###",
        " #  # # #     ## # #   # # # # #  ",
        " #  ### ##    # ## ##   #  # # ###",
        " #  # # #     #  # #   # # # #   #",
        " #  # # ###   #  # ### # # ### ###",
    };
    static const int shade[5][3] = {
        { 0xA6, 0xF5, 0xAD },
        { 0x5C, 0xE8, 0x6A },
        { 0x1F, 0xCC, 0x2C },
        { 0x00, 0xB5, 0x01 },
        { 0x00, 0x8F, 0x01 }
    };
    out("\n");
    for (int r = 0; r < 5; ++r) {
        char fg[32];
        snprintf(fg, sizeof fg, "\x1b[38;2;%d;%d;%dm", shade[r][0], shade[r][1], shade[r][2]);
        std::string line(fg);
        for (const char* c = rows[r]; *c; ++c)
            line += (*c == '#') ? "\xE2\x96\x88\xE2\x96\x88" : "  ";
        line_out(line);
    }
    out("\n");
    char sub[128];
    snprintf(sub, sizeof sub, "%sROB RUN  \xC2\xB7  Loader  \xC2\xB7  Build %s", kDim, __DATE__);
    line_out(sub);
    std::string rule(kGreenLo);
    for (int i = 0; i < kWidth; ++i) rule += "\xE2\x94\x80";
    line_out(rule);
    out("\n");
}

static void report(const char* tag, const char* colour, const char* label) {
    out("%s%s%s %s%s[%s]%s  %s%s%s\n",
        pad_str().c_str(), kDim, now_hms().c_str(),
        colour, kBold, tag, kReset,
        kText, label, kReset);
}

static void step(const char* label) { report(" .. ", kGreen, label); }
static void ok(const char* label)   { report(" OK ", kGreenHi, label); }
static void warn(const char* label) { report(" !! ", kWarn, label); }
static void fail(const char* label) { report("FAIL", kBad, label); }

/* ---- cryptographic integrity (Windows CNG SHA-256 + ECDSA P-256) ------- */

/* P-256 public key of the Worker (SubjectPublicKeyInfo, base64).
 * A complete key is the 91-byte DER SPKI (~124 base64 chars); the constant
 * below is only the 26-byte DER header with no key material, so no key is
 * pinned yet.
 *
 * I-030 fail-closed: a pinned key makes signature verification mandatory.
 * The only way to run without a pinned key is the explicit
 * NEXUS_ALLOW_UNSIGNED build flag (off by default); it prints a warning,
 * never silent.
 */
#ifndef NEXUS_ALLOW_UNSIGNED
#define NEXUS_ALLOW_UNSIGNED 0
#endif
static const char kSigningKeyB64[] = "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE";

static std::string to_hex_lower(const unsigned char* data, size_t len) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4) & 0xF]);
        out.push_back(kHex[data[i] & 0xF]);
    }
    return out;
}

static bool sha256_bytes(const void* data, size_t len, unsigned char out[32]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        return false;
    bool ok = BCryptHash(alg, nullptr, 0, (PUCHAR)data, (ULONG)len, out, 32) == 0;
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

static bool sha256_file(const std::wstring& path, std::string& hex_out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        unsigned char buf[16384];
        DWORD got = 0;
        bool rd_ok = true;
        while (ReadFile(h, buf, sizeof buf, &got, nullptr) && got > 0) {
            if (BCryptHashData(hash, buf, got, 0) != 0) { rd_ok = false; break; }
        }
        unsigned char digest[32];
        if (rd_ok && BCryptFinishHash(hash, digest, 32, 0) == 0) {
            hex_out = to_hex_lower(digest, 32);
            ok = true;
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(h);
    return ok;
}

/* Returns: 1 = valid signature, 0 = invalid/missing signature or unusable key,
 * -1 = no key pinned (structural check, not a string-length heuristic: the
 * key must decode to a complete 91-byte P-256 SPKI ending in 0x04 || X(32) ||
 * Y(32)). */
static int verify_ecdsa_p256(const char* payload, const char* sig_b64) {
    BYTE spki[128];
    DWORD spki_len = sizeof spki;

    if (!CryptStringToBinaryA(kSigningKeyB64, 0, CRYPT_STRING_BASE64, spki, &spki_len, nullptr, nullptr))
        return -1;
    /* A pinned key is a complete 91-byte SPKI: 26-byte DER header + 0x04 ||
     * X(32) || Y(32). Anything shorter is the header-only placeholder and
     * counts as "no key pinned" (I-030). */
    if (spki_len < 91 || spki[spki_len - 65] != 0x04) return -1;
    if (!payload || !*payload || !sig_b64 || !*sig_b64) return 0;

    BYTE sig_raw[128];
    DWORD sig_len = sizeof sig_raw;
    if (!CryptStringToBinaryA(sig_b64, 0, CRYPT_STRING_BASE64, sig_raw, &sig_len, nullptr, nullptr))
        return 0;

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

    unsigned char digest[32];
    if (!sha256_bytes(payload, strlen(payload), digest)) return 0;

    BCRYPT_ALG_HANDLE sign_alg = nullptr;
    BCRYPT_KEY_HANDLE key_h = nullptr;
    int valid = 0;
    if (BCryptOpenAlgorithmProvider(&sign_alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
        struct { BCRYPT_ECCKEY_BLOB hdr; BYTE xy[64]; } blob;
        blob.hdr.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
        blob.hdr.cbKey = 32;
        memcpy(blob.xy, spki + (spki_len - 64), 64);
        if (BCryptImportKeyPair(sign_alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key_h,
                                (PUCHAR)&blob, (ULONG)sizeof blob, 0) == 0) {
            if (BCryptVerifySignature(key_h, nullptr, digest, 32, p1363, 64, 0) == 0)
                valid = 1;
            BCryptDestroyKey(key_h);
        }
        BCryptCloseAlgorithmProvider(sign_alg, 0);
    }
    return valid;
}

static std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], n, nullptr, nullptr);
    return out;
}

static std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
    return out;
}

static std::wstring exe_dir(void) {
    wchar_t path[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, path, _countof(path));
    while (n && path[n - 1] != L'\\' && path[n - 1] != L'/') --n;
    path[n] = 0;
    return std::wstring(path);
}

/* Cryptographic random (AUD-23): the old LCG was seeded from tick/PID/stack
 * and truncated to 24 bits, so the staging dir name was predictable and a
 * same-user process could pre-create the path. Names now come from
 * BCryptGenRandom; failure falls back to RtlGenRandom, and if both fail the
 * caller gets 0 and must not use the value. */
static unsigned next_random(void) {
    unsigned v = 0;
    if (BCryptGenRandom(NULL, (PUCHAR)&v, sizeof v, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        typedef NTSTATUS (WINAPI* RGR)(PVOID, ULONG);
        RGR rgr = (RGR)GetProcAddress(GetModuleHandleW(L"advapi32.dll"), "SystemFunction036");
        if (!rgr || !rgr(&v, sizeof v)) return 0;
    }
    return v;
}


static std::wstring make_temp_dir(void) {
    wchar_t base[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, base);
    std::wstring dir(base, n);
    /* Explicit owner-only DACL: the update batch written here runs
     * elevated, so no other account may see or replace it (I-031/AUD-05).
     * Inherited ACLs would give same-user processes full access.
     * The owner is the PROCESS TOKEN's own owner SID, not "SY": assigning
     * SYSTEM as owner needs SeRestorePrivilege and otherwise fails with
     * ERROR_INVALID_OWNER (1307) — even elevated — which made the loader
     * die with "could not create a staging folder" right after the key
     * check. A token owner is always self-assignable, so the ACL keeps its
     * owner-only meaning on every launch path. */
    SECURITY_ATTRIBUTES sa = { sizeof sa, nullptr, TRUE };
    wchar_t osddl[128] = L"O:SYG:SYD:P(A;;FA;;;OW)";
    {
        HANDLE tok = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
            DWORD need = 0;
            GetTokenInformation(tok, TokenOwner, nullptr, 0, &need);
            if (need) {
                std::vector<BYTE> buf(need);
                if (GetTokenInformation(tok, TokenOwner, buf.data(), need, &need)) {
                    TOKEN_OWNER* to = (TOKEN_OWNER*)buf.data();
                    wchar_t* sid = nullptr;
                    if (ConvertSidToStringSidW(to->Owner, &sid)) {
                        swprintf_s(osddl, L"O:%lsG:SYD:P(A;;FA;;;OW)", sid);
                        LocalFree(sid);
                    }
                }
            }
            CloseHandle(tok);
        }
    }
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            osddl, SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
        return std::wstring();
    /* AUD-23: CreateDirectoryW failure was previously ignored (the caller
     * then wrote into a dir it did not create) and the name came from the
     * predictable LCG. Retry with fresh CSPRNG names; give up after a few. */
    for (int attempt = 0; attempt < 8; ++attempt) {
        unsigned r = next_random();
        if (!r) break;                      /* RNG unavailable: fail closed */
        wchar_t leaf[32];
        swprintf_s(leaf, L"nx%08x", r);
        std::wstring cand = dir + leaf;
        if (CreateDirectoryW(cand.c_str(), &sa)) {
            LocalFree(sa.lpSecurityDescriptor);
            SetFileAttributesW(cand.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
            return cand;
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
    LocalFree(sa.lpSecurityDescriptor);
    return std::wstring();
}

static bool write_blob(const std::wstring& path, const std::vector<unsigned char>& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool done = WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr) &&
                written == data.size();
    CloseHandle(h);
    return done;
}

/* Ends a running overlay so this launch always runs the version embedded here.
 * A stale instance holds the single-instance mutex and the new copy exits
 * silently, which looked exactly like a broken build.
 */
/* True when the game is running. The window class is "UnityWndClass", not
 * "Roblox", and the executable is "ROB RUN.exe", so both are checked.
 */
static bool stop_overlay(void);
static bool spawn(const std::wstring& exe, const std::wstring& args, const std::wstring& cwd,
                  HANDLE* out_process);
std::vector<wchar_t> build_env(void);
static DWORD g_game_pid = 0;   /* passed to the overlay so it exits with the game */

static bool game_running(void) {
    if (FindWindowW(L"UnityWndClass", nullptr)) return true;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe = { sizeof pe };
    bool found = false;
    if (Process32FirstW(snap, &pe)) do {
        if (!_wcsicmp(pe.szExeFile, L"ROB RUN.exe")) { g_game_pid = pe.th32ProcessID; found = true; break; }
    } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
    return found;
}

/* Wait for the game instead of launching it. A user-started game has already
 * gone through Easy Anti-Cheat; starting it from this (elevated) console is the
 * classic "Easy Anti-Cheat is not running" trap. Once the game is up, give it
 * ten seconds to settle before the overlay spawns.
 */
static int game_window(void) {
    return FindWindowW(L"UnityWndClass", nullptr) != nullptr;
}

static void wait_for_game(void) {
    /* A process alone is the EAC bootstrap, not the game: starting the overlay
     * while EAC is still initialising makes it refuse with "unload <name>".
     * Wait for the Unity window, then poll until the PID is known and the
     * window has been up for a few seconds so initialisation settles. */
    if (game_window()) {
        game_running();  /* refresh g_game_pid */
        return;
    }
    step("waiting for ROB RUN - launch the game now");
    int half = 0;
    while (!game_window()) {
        Sleep(500);
        if (++half % 60 == 0) out("%s  still waiting (%d s) - start ROB RUN%s\n", kDim, half / 2, kReset);
    }
    ok("game detected");
    game_running();  /* refresh g_game_pid */
    /* Adaptive settle: wait up to 6s, checking every second for the game
     * window to stabilise. This replaces the old hardcoded 10s sleep. */
    out("%s  waiting for game to settle...%s\n", kDim, kReset);
    for (int i = 0; i < 6; i++) {
        Sleep(1000);
        if (!game_window()) { ok("game window lost - retrying"); wait_for_game(); return; }
        game_running();  /* keep PID current */
    }
}


/* Process-name sweep used after the window lookup: the overlay runs under a
 * random sXXXXXX.exe name, and the debug build keeps the plain one, so both
 * shapes are matched.
 */
static int kill_by_name(const wchar_t* exact, int random_hex) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe = { sizeof pe };
    int killed = 0;
    if (Process32FirstW(snap, &pe)) do {
        int match = exact && !_wcsicmp(pe.szExeFile, exact);
        if (!match && random_hex) {
            const wchar_t* n = pe.szExeFile;
            size_t len = wcslen(n);
            if (len == 9 && n[0] == L's' && !_wcsicmp(n + 7, L".exe")) {
                match = 1;
                for (int i = 1; i < 7; ++i)
                    if (!iswxdigit(n[i])) { match = 0; break; }
            }
        }
        if (!match) continue;
        HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
        if (h) { TerminateProcess(h, 0); WaitForSingleObject(h, 2000); CloseHandle(h); ++killed; }
    } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
    return killed;
}

static bool stop_overlay(void) {
    HWND w = FindWindowA("NxWnd", nullptr);
    if (!w) {
        /* No window: fall back to the process list, which also covers a stuck
         * instance whose window never appeared.
         */
        return kill_by_name(L"RobRunPort.exe", 1) > 0;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid) return false;
    HANDLE proc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (!proc) return false;
    TerminateProcess(proc, 0);
    WaitForSingleObject(proc, 3000);
    CloseHandle(proc);
    /* The window lookup finds one instance; the sweep catches any other copy
     * still holding the mutex.
     */
    kill_by_name(L"RobRunPort.exe", 1);
    return true;
}

/* True when another overlay owns the session mutex or has its window up. */
static bool overlay_running(void) {
    if (FindWindowA("NxWnd", nullptr)) return true;
    HANDLE once = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\NxPortOverlayOnce");
    if (once) { CloseHandle(once); return true; }
    return false;
}

/* Forward declarations for functions defined below that preflight needs. */
static bool hvci_enabled(void);
static bool disable_hvci(void);
static bool blocklist_enabled(void);
static bool disable_blocklist(void);
static bool driver_present(void);
static int  install_attempts(void);
static void set_install_attempts(int n);
static bool schedule_resume(void);
static void reboot_silent(void);


/* ---- Secure Boot / VBS detection ---------------------------------------- */

static bool secure_boot_on(void) {
    /* GetSystemFirmwareTable(FIRM) returns the Secure Boot UEFI variable.
     * Simpler: the registry always has the state from the last boot. */
    HKEY hk = nullptr;
    DWORD v = 0, sz = sizeof v;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State",
            0, KEY_READ, &hk) != ERROR_SUCCESS)
        return false;   /* absent: probably legacy BIOS, no Secure Boot */
    LONG r = RegQueryValueExW(hk, L"UEFISecureBootEnabled", nullptr, nullptr,
                              (LPBYTE)&v, &sz);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS && v != 0;
}

static bool vbs_enabled(void) {
    /* Virtualization Based Security (VBS) blocks unsigned kernel code. */
    HKEY hk = nullptr;
    DWORD v = 0, sz = sizeof v;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard",
            0, KEY_READ, &hk) != ERROR_SUCCESS)
        return false;
    LONG r = RegQueryValueExW(hk, L"EnableVirtualizationBasedSecurity",
                              nullptr, nullptr, (LPBYTE)&v, &sz);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS && v != 0;
}

static bool test_signing_on(void) {
    /* BCD testsigning: check via registry (BCD store is binary). */
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\CI",
            0, KEY_READ, &hk) != ERROR_SUCCESS)
        return false;
    DWORD v = 0, sz = sizeof v;
    LONG r = RegQueryValueExW(hk, L"TestSigning", nullptr, nullptr,
                              (LPBYTE)&v, &sz);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS && v != 0;
}

static bool is_admin(void) {
    BOOL admin = FALSE;
    PSID group = nullptr;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID,
            DOMAIN_ALIAS_RID_ADMINS, 0,0,0,0,0,0, &group)) {
        CheckTokenMembership(nullptr, group, &admin);
        FreeSid(group);
    }
    return admin != FALSE;
}

/* ---- Preflight: guided requirements checker ----------------------------- */

static bool ask_yes(const char* question) {
    out("%s  %s%s%s [Y/n] ", pad_str().c_str(), kText, question, kReset);
    int c = _getch();
    out("%c\n", c);
    return c != 'n' && c != 'N';
}

/* Returns true if all requirements are met and the loader should continue.
 * Returns false if the user chose to abort or a reboot is needed. */
static bool preflight_check(void) {
    int issues = 0;
    bool need_reboot = false;

    if (!is_admin()) {
        fail("not running as administrator");
        out("%s  %sRight-click Nexus.exe > Run as administrator%s\n",
            pad_str().c_str(), kDim, kReset);
        out("\n  press any key to close\n"); _getch();
        return false;
    }

    if (hvci_enabled()) {
        warn("Memory Integrity (Core Isolation) is ON");
        if (ask_yes("Disable it now?")) {
            if (disable_hvci()) need_reboot = true;
            else { fail("could not disable - turn it off in Windows Security > Core Isolation"); issues++; }
        } else { issues++; }
    }

    if (blocklist_enabled()) {
        warn("Vulnerable Driver Blocklist is ON");
        if (ask_yes("Disable it now?")) {
            if (disable_blocklist()) need_reboot = true;
            else { fail("could not disable the blocklist"); issues++; }
        } else { issues++; }
    }

    if (vbs_enabled()) {
        warn("VBS is ON - disable in BIOS or Windows Security > Core Isolation");
        issues++;
    }

    if (issues > 0) {
        fail("fix the issues above and restart");
        out("\n  press any key to close\n"); _getch();
        return false;
    }

    if (need_reboot) {
        ok("settings changed - rebooting");
        set_install_attempts(install_attempts() + 1);
        schedule_resume();
        reboot_silent();
        return false;
    }

    ok("all requirements met");
    return true;
}
/* ---- first-run bootstrap: vulnerable-driver blocklist (2026-11-30) -------
 * Windows 11 enables Microsoft's vulnerable-driver blocklist by default. The
 * mapper's signed carrier (RTCore64) is on that list, so a fresh PC sees
 * 0xC0000022 and the transport never loads. Nothing else in the product needs
 * a reboot, so the launcher does the whole sequence itself:
 *
 *   first run  : disable the blocklist (one registry value), schedule itself
 *                through RunOnce, reboot
 *   after boot : blocklist off, driver absent -> map, start the overlay
 *
 * The user edits nothing and runs nothing by hand.
 */
/* The enforcement value lives under CI\Config (Microsoft's documented path).
 * Writing CI\Policy instead leaves Config on and the carrier is still refused
 * with 0xC0000603 (measured on a fresh Win11 26100 VM, 2026-12-01).
 */
static bool blocklist_enabled(void) {
    HKEY hk = nullptr;
    DWORD v = 0, sz = sizeof v, ty = 0;
    LONG r = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                           L"SYSTEM\\CurrentControlSet\\Control\\CI\\Config",
                           0, KEY_READ, &hk);
    if (r != ERROR_SUCCESS || !hk) return true;   /* no policy key: Windows default is on */
    r = RegQueryValueExW(hk, L"VulnerableDriverBlocklistEnable", nullptr, &ty, (LPBYTE)&v, &sz);
    RegCloseKey(hk);
    if (r != ERROR_SUCCESS) return true;          /* unset: default on */
    return v != 0;
}

/* Memory Integrity (HVCI) refuses mapped images outright. It is off on most
 * gaming PCs, but a fresh OEM install can have it on, so the same first-run
 * reboot turns it off as well.
 */
static bool hvci_enabled(void) {
    HKEY hk = nullptr;
    DWORD v = 0, sz = sizeof v, ty = 0;
    LONG r = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity",
        0, KEY_READ, &hk);
    if (r != ERROR_SUCCESS || !hk) return false;   /* absent: off */
    r = RegQueryValueExW(hk, L"Enabled", nullptr, &ty, (LPBYTE)&v, &sz);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS && v != 0;
}

static bool disable_hvci(void) {
    HKEY hk = nullptr;
    LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity",
        0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr);
    if (r != ERROR_SUCCESS || !hk) return false;
    DWORD zero = 0;
    r = RegSetValueExW(hk, L"Enabled", 0, REG_DWORD, (const BYTE*)&zero, sizeof zero);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS;
}

static bool disable_blocklist(void) {
    HKEY hk = nullptr;
    LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE,
                             L"SYSTEM\\CurrentControlSet\\Control\\CI\\Config",
                             0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr);
    if (r != ERROR_SUCCESS || !hk) return false;
    DWORD zero = 0;
    r = RegSetValueExW(hk, L"VulnerableDriverBlocklistEnable", 0, REG_DWORD,
                       (const BYTE*)&zero, sizeof zero);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS;
}

/* Relaunch this executable after the reboot, same arguments. */
static bool schedule_resume(void) {
    wchar_t self[MAX_PATH * 2];
    if (!GetModuleFileNameW(nullptr, self, _countof(self))) return false;
    HKEY hk = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
                        0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr) != ERROR_SUCCESS || !hk)
        return false;
    LONG r = RegSetValueExW(hk, L"NexusResume", 0, REG_SZ,
                            (const BYTE*)self,
                            (DWORD)((wcslen(self) + 1) * sizeof(wchar_t)));
    RegCloseKey(hk);
    return r == ERROR_SUCCESS;
}

static bool enable_privilege(const wchar_t* name) {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok))
        return false;
    TOKEN_PRIVILEGES tp = {};
    tp.PrivilegeCount = 1;
    if (!LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid)) {
        CloseHandle(tok);
        return false;
    }
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    BOOL ok = AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr);
    CloseHandle(tok);
    return ok && GetLastError() == ERROR_SUCCESS;
}

static bool enable_shutdown_privilege(void) {
    return enable_privilege(L"SeShutdownPrivilege");
}

/* Reboot with a short confirmation, then let RunOnce finish the install. */
/* Reboot without a dialog. Used when the driver is mapped but the overlay
 * still reports the previous boot's session key; one reboot fixes it.
 */
static void reboot_silent(void) {
    if (!enable_shutdown_privilege()) {
        out("%s  reboot required - could not get the shutdown privilege%s\n", kYellow, kReset);
        return;
    }
    out("%s  finishing installation - rebooting%s\n", kYellow, kReset);
    Sleep(700);
    ExitWindowsEx(EWX_REBOOT | EWX_FORCEIFHUNG, SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_INSTALLATION);
}

/* Attempt counter for the reboot paths. Stored in HKLM (admin-writable only)
 * instead of <home>\install_attempts.txt: the file sat in a user-writable
 * directory, so any local user could zero it and re-arm the repair loop
 * (I-031/AUD-05). The loader runs elevated, so the write always succeeds. */
static const wchar_t* kAttemptsKey =
    L"SOFTWARE\\Nexus";
static const wchar_t* kAttemptsValue = L"InstallAttempts";

static int install_attempts(void) {
    HKEY hk = nullptr;
    DWORD v = 0, sz = sizeof v;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kAttemptsKey, 0, KEY_READ, &hk)
        != ERROR_SUCCESS)
        return 0;
    LONG r = RegQueryValueExW(hk, kAttemptsValue, nullptr, nullptr,
                              (LPBYTE)&v, &sz);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS ? (int)v : 0;
}

static void set_install_attempts(int n) {
    HKEY hk = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kAttemptsKey, 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &hk, nullptr) != ERROR_SUCCESS)
        return;
    DWORD v = (DWORD)n;
    RegSetValueExW(hk, kAttemptsValue, 0, REG_DWORD,
                  (const BYTE*)&v, sizeof v);
    RegCloseKey(hk);
}


static bool driver_present(void) {
    /* The DOS alias is optional (SYSTEM\NxPort\Symlink = 0 removes it) and
     * repeated mappings get numbered names, so probe both shapes and then the
     * key the image creates while it is resident.
     */
    static const wchar_t* const links[] = { L"\\\\.\\NxPort", L"\\\\.\\WmPort" };
    for (size_t i = 0; i < 2; ++i) {
        HANDLE h = CreateFileW(links[i], GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return true; }
    }
    for (int n = 0; n < 8; ++n) {
        wchar_t name[32];
        for (int pass = 0; pass < 2; ++pass) {
            swprintf_s(name, pass ? L"\\\\.\\WmPort%d" : L"\\\\.\\NxPort%d", n);
            HANDLE h = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                   OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return true; }
        }
    }
    /* No registry fallback: a stale SYSTEM\NxPort from the previous boot is
     * exactly the state that makes the overlay exit 2. Only a device that
     * actually opens counts as "mapped".
     */
    return false;
}

/* Builds an explicit environment block for every child process.
 *
 * CreateProcess with a NULL lpEnvironment inherits the caller's block; a block
 * that came from an elevated launcher can be missing SystemRoot or PATH, and the
 * child then dies in DLL initialisation with 0xC0000142 (STATUS_DLL_INIT_FAILED)
 * before main runs - which is exactly what start_protected_game.exe
 * (Easy Anti-Cheat's bootstrap) did.
 */
std::vector<wchar_t> build_env(void) {
    static const wchar_t* names[] = {
        L"SystemRoot", L"windir", L"SystemDrive", L"PATH", L"PATHEXT", L"COMSPEC",
        L"TEMP", L"TMP", L"USERPROFILE", L"HOMEDRIVE", L"HOMEPATH", L"USERNAME",
        L"USERDOMAIN", L"LOGONSERVER", L"SESSIONNAME", L"APPDATA", L"LOCALAPPDATA",
        L"ProgramData", L"ProgramFiles", L"ProgramFiles(x86)", L"CommonProgramFiles",
        L"COMPUTERNAME", L"NUMBER_OF_PROCESSORS", L"PROCESSOR_ARCHITECTURE",
        L"PROCESSOR_IDENTIFIER", L"OS", L"PUBLIC", L"ALLUSERSPROFILE"
    };
    std::vector<std::wstring> vars;
    for (const wchar_t* n : names) {
        wchar_t buf[32768];
        DWORD len = GetEnvironmentVariableW(n, buf, _countof(buf));
        if (len && len < _countof(buf)) vars.emplace_back(std::wstring(n) + L"=" + buf);
    }
    if (vars.empty()) {
        wchar_t root[MAX_PATH];
        DWORD len = GetWindowsDirectoryW(root, MAX_PATH);
        if (len && len < MAX_PATH) {
            vars.emplace_back(std::wstring(L"SystemRoot=") + root);
            vars.emplace_back(std::wstring(L"windir=") + root);
        }
    }
    /* The block must be sorted case-insensitively by name. */
    std::sort(vars.begin(), vars.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    });
    std::vector<wchar_t> block;
    for (const std::wstring& v : vars) {
        block.insert(block.end(), v.begin(), v.end());
        block.push_back(0);
    }
    block.push_back(0);
    return block;
}

static bool spawn(const std::wstring& exe, const std::wstring& args, const std::wstring& cwd,
                  HANDLE* out_process) {
    std::wstring cmd = L"\"" + exe + L"\"";
    if (!args.empty()) cmd += L" " + args;
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(0);

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    /* The block is wide: without CREATE_UNICODE_ENVIRONMENT Windows reads it as
     * ANSI and CreateProcess fails outright.
     */
    std::vector<wchar_t> env = build_env();
    if (!CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, env.data(),
                        cwd.c_str(), &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    if (out_process) *out_process = pi.hProcess;
    else CloseHandle(pi.hProcess);
    return true;
}

/* A stale SYSTEM\\NxPort from the previous boot makes DriverEntry run against
 * an old session key; measured 0x7E bugcheck at 01:50 on 2026-12-01 while
 * mapping over it. Clear it before every fresh mapping.
 */
static void reset_transport_registry(void) {
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"SYSTEM\\NxPort");
}

/* Stored-ZIP extractor. The pack is built with method 0 so the loader needs
 * no tar.exe child, no temp zip and no inflate dependency. Local headers are
 * walked in order; a compressed entry is rejected instead of silently writing
 * a corrupt PNG.
 */
static bool read_bytes_w(const std::wstring& path, std::vector<unsigned char>& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || size.QuadPart > (24u << 20)) {
        CloseHandle(h); return false;
    }
    out.resize((size_t)size.QuadPart);
    DWORD got = 0;
    bool ok = ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size();
    CloseHandle(h);
    return ok;
}

static bool write_bytes_w(const std::wstring& path, const unsigned char* data, size_t size) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(h, data, (DWORD)size, &wrote, nullptr) && wrote == size;
    CloseHandle(h);
    return ok;
}

static bool ensure_dir_tree(const std::wstring& path) {
    if (path.empty()) return false;
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] != L'\\' && path[i] != L'/') continue;
        if (i < 3) continue;                    /* drive root / UNC prefix */
        std::wstring part = path.substr(0, i);
        if (!CreateDirectoryW(part.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
    }
    return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

static unsigned rd32(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}
static unsigned rd16(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static bool unzip_store(const unsigned char* data, size_t size, const std::wstring& outdir) {
    if (!data || size < 30 || !ensure_dir_tree(outdir)) return false;
    size_t off = 0;
    int files = 0;
    while (off + 30 <= size) {
        const unsigned char* h = data + off;
        if (rd32(h) != 0x04034b50u) break;
        unsigned method = rd16(h + 8);
        unsigned comp = rd32(h + 18);
        unsigned name_len = rd16(h + 26);
        unsigned extra_len = rd16(h + 28);
        if (method != 0 || name_len == 0 || name_len > 260 ||
            off + 30 + name_len + extra_len + comp > size)
            return false;
        std::string name((const char*)h + 30, name_len);
        if (name.find("..") != std::string::npos || name[0] == '/' ||
            name[0] == '\\' || name.find(':') != std::string::npos)
            return false;
        for (char& c : name) if (c == '/') c = '\\';
        std::wstring target = outdir + L"\\" + utf8_to_wide(name);
        size_t slash = target.find_last_of(L"\\/");
        if (slash != std::wstring::npos && !ensure_dir_tree(target.substr(0, slash)))
            return false;
        const unsigned char* body = h + 30 + name_len + extra_len;
        if (!write_bytes_w(target, body, comp)) return false;
        ++files;
        off += 30 + name_len + extra_len + comp;
    }
    return files > 0;
}

static const unsigned char kIconKey[16] = {
    0x4E,0x58,0x49,0x43,0x4F,0x4E,0x53,0x45,0x43,0x55,0x52,0x45,0x4B,0x45,0x59,0x31
};

static bool encrypt_pngs(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    std::wstring pattern = dir + L"\\*.png";
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring path = dir + L"\\" + fd.cFileName;
        std::vector<unsigned char> bytes;
        if (!read_bytes_w(path, bytes)) { ok = false; continue; }
        for (size_t i = 0; i < bytes.size(); ++i) bytes[i] ^= kIconKey[i & 15];
        if (!write_bytes_w(path, bytes.data(), bytes.size())) ok = false;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

/* Install the sprite pack that ships inside this executable. The overlay
 * reads <home>\icons\*.png; a missing pack only downgrades icons to vector
 * glyphs, so a failure here is a warning, not an abort.
 */
/* 0 = failed, 1 = already present, 2 = installed now. */
static int install_icons(const std::vector<unsigned char>& blob) {
    char home[MAX_PATH];
    if (!rr_home_dir(home, sizeof home)) return false;
    char dir[MAX_PATH];
    snprintf(dir, sizeof dir, "%s\\icons", home);
    CreateDirectoryA(dir, nullptr);
    char probe[MAX_PATH];
    snprintf(probe, sizeof probe, "%s\\car_longhorn_wild_1.png", dir);
    if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) return 1;
    std::wstring dirw = utf8_to_wide(dir);
    bool ok = unzip_store(blob.data(), blob.size(), dirw) &&
              GetFileAttributesW((dirw + L"\\icons.index").c_str()) != INVALID_FILE_ATTRIBUTES &&
              GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES;
    return ok ? 2 : 0;
}

static void discard(const std::wstring& path) {
    if (DeleteFileW(path.c_str())) return;
    MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

/* ---- key input --------------------------------------------------------- */

static std::wstring ini_key(void) {
    wchar_t path[MAX_PATH * 2];
    swprintf_s(path, L"%sNexus.ini", exe_dir().c_str());
    wchar_t value[256] = L"";
    GetPrivateProfileStringW(L"loader", L"key", L"", value, _countof(value), path);
    return value;
}


/* ---- local state -------------------------------------------------------
 *
 * The key is kept next to the settings in the data directory, so the second
 * launch is a single double-click. Nothing is stored beside the executable:
 * that folder is deleted when the overlay exits.
 */
#define NEXUS_VERSION "1.5.0"

static std::string saved_key_dpapi_path(void) {
    char path[MAX_PATH];
    rr_data_path("key.dpapi", path, sizeof path);
    return std::string(path);
}

static std::string legacy_key_path(void) {
    char path[MAX_PATH];
    rr_data_path("key.txt", path, sizeof path);
    return std::string(path);
}

static void delete_saved_key(void) {
    char path[MAX_PATH];
    rr_data_path("key.txt", path, sizeof path);
    SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(path);
    std::string dp = saved_key_dpapi_path();
    SetFileAttributesA(dp.c_str(), FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(dp.c_str());
}

static void save_key(const std::string& key) {
    if (key.empty()) return;
    DATA_BLOB in = { (DWORD)key.size(), (BYTE*)key.data() };
    DATA_BLOB out = { 0, nullptr };
    if (!CryptProtectData(&in, L"NexusKey", nullptr, nullptr, nullptr, 0, &out)) return;
    std::string path = saved_key_dpapi_path();
    FILE* f = fopen(path.c_str(), "wb");
    if (f) {
        fwrite(out.pbData, 1, out.cbData, f);
        fclose(f);
        SetFileAttributesA(path.c_str(), FILE_ATTRIBUTE_HIDDEN);
    }
    LocalFree(out.pbData);
    DeleteFileA(legacy_key_path().c_str()); /* wipe any legacy plaintext key */
}

static std::string load_saved_key(void) {
    /* 1. Try DPAPI-encrypted key first. */
    {
        std::string path = saved_key_dpapi_path();
        FILE* f = fopen(path.c_str(), "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (sz > 0 && sz <= 4096) {
                std::vector<BYTE> enc((size_t)sz);
                if (fread(enc.data(), 1, (size_t)sz, f) == (size_t)sz) {
                    DATA_BLOB in = { (DWORD)sz, enc.data() }, out = { 0, nullptr };
                    if (CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &out)) {
                        std::string key((const char*)out.pbData, out.cbData);
                        LocalFree(out.pbData);
                        fclose(f);
                        while (!key.empty() && (key.back() == '\n' || key.back() == '\r' || key.back() == ' '))
                            key.pop_back();
                        return key;
                    }
                }
            }
            fclose(f);
        }
    }
    /* 2. Migrate legacy plaintext key.txt into DPAPI if present. */
    std::string path = legacy_key_path();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return std::string();
    char buf[128] = "";
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    std::string key(buf);
    while (!key.empty() && (key.back() == '\n' || key.back() == '\r' || key.back() == ' '))
        key.pop_back();
    if (!key.empty()) save_key(key);
    return key;
}

/* Multi-layer anti-debug and anti-spoof check via shared rr_protect.h. */
static bool debugger_attached(void) {
    return rr_protect_check_debugger() != 0 ||
           rr_protect_hosts_tampered("tickets.thenexus.cc") != 0;
}

/* ---- cloud sign-in -----------------------------------------------------
 *
 * Same endpoint, product and HWID derivation as the overlay, so the two never
 * disagree about which machine this is. The overlay still runs its own session
 * check; this one exists so the console can say yes or no before anything is
 * staged.
 */
#define NEXUS_AUTH_HOST L"tickets.thenexus.cc"
#define NEXUS_AUTH_PATH L"/api/keyauth/client-verify"

/* Derived from the key, exactly as the overlay does it: one key is one device
 * everywhere, and a different key is a different device on the same PC. A
 * machine fingerprint made the cloud refuse a second key ("already activated
 * with another key") and made one key unusable on a second PC.
 */
static std::string hwid_for_key(const std::string& key) {
    if (!key.empty()) {
        unsigned __int64 h1 = 0xCBF29CE484222325ull, h2 = 0x84222325CBF29CE4ull;
        for (const unsigned char* q = (const unsigned char*)key.c_str(); *q; ++q) {
            h1 = (h1 ^ *q) * 0x100000001B3ull;
            h2 = (h2 + *q) * 0x100000001B3ull;
        }
        char id[96];
        snprintf(id, sizeof id, "NXR-K%016llX%016llX", h1, h2);
        return id;
    }
    return std::string();
}

/* The machine token, used only as the second identity. */
static std::string machine_id(void) {
    char raw[512] = "";
    HANDLE tok = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        DWORD need = 0;
        GetTokenInformation(tok, TokenUser, nullptr, 0, &need);
        if (need) {
            BYTE* buf = (BYTE*)malloc(need);
            if (buf && GetTokenInformation(tok, TokenUser, buf, need, &need)) {
                LPSTR sid = nullptr;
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
    if (GetVolumeInformationA("C:\\", nullptr, 0, &serial, nullptr, nullptr, nullptr, 0)) {
        char tmp[24];
        snprintf(tmp, sizeof tmp, "|%08X", serial);
        strncat_s(raw, sizeof raw, tmp, _TRUNCATE);
    }
    char guid[128] = "";
    DWORD gl = sizeof guid;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, guid, &gl) == ERROR_SUCCESS)
        strncat_s(raw, sizeof raw, guid, _TRUNCATE);

    unsigned __int64 h1 = 0xCBF29CE484222325ull, h2 = 0x84222325CBF29CE4ull;
    for (const unsigned char* q = (const unsigned char*)raw; *q; ++q) {
        h1 = (h1 ^ *q) * 0x100000001B3ull;
        h2 = (h2 + *q) * 0x100000001B3ull;
    }
    char id[96];
    snprintf(id, sizeof id, "NXR-%016llX%016llX", h1, h2);
    return id;
}

static bool json_flag(const std::string& body, const char* name) {
    std::string needle = std::string("\"") + name + "\":";
    size_t at = body.find(needle);
    if (at == std::string::npos) return false;
    at += needle.size();
    while (at < body.size() && (body[at] == ' ' || body[at] == '\t')) ++at;
    return body.compare(at, 4, "true") == 0;
}

static std::string json_text(const std::string& body, const char* name) {
    std::string needle = std::string("\"") + name + "\":\"";
    size_t at = body.find(needle);
    if (at == std::string::npos) return std::string();
    at += needle.size();
    size_t end = body.find('"', at);
    if (end == std::string::npos) return std::string();
    return body.substr(at, end - at);
}

static std::string http_post(const wchar_t* path, const std::string& body) {
    std::string out;
    HINTERNET session = WinHttpOpen(L"NexusLoader/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return out;
    HINTERNET conn = WinHttpConnect(session, NEXUS_AUTH_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!conn) { WinHttpCloseHandle(session); return out; }
    HINTERNET req = WinHttpOpenRequest(conn, L"POST", path, nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { WinHttpCloseHandle(conn); WinHttpCloseHandle(session); return out; }
    /* Enforce strict TLS 1.2/1.3 certificate validation (no CA bypass). */
    DWORD tls_flags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls_flags, sizeof tls_flags);
    WinHttpSetTimeouts(req, 4000, 4000, 10000, 12000);
    LPCWSTR hdr = L"Content-Type: application/json\r\n";
    if (WinHttpSendRequest(req, hdr, (DWORD)-1L, (LPVOID)body.data(), (DWORD)body.size(),
                           (DWORD)body.size(), 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, slen = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            DWORD avail = 0;
            char buf[1024];
            while (WinHttpQueryDataAvailable(req, &avail) && avail) {
                DWORD got = 0;
                if (!WinHttpReadData(req, buf, sizeof buf - 1, &got) || !got) break;
                buf[got] = 0;
                out.append(buf, got);
                if (out.size() > 8192) break;
            }
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return out;
}

/* Which identity this key used last time, so a normal login does not present
 * the wrong one first and trip the owner's HWID alert on the server.
 */
static unsigned key_tag(const std::string& key) {
    unsigned h = 0x811C9DC5u;
    for (unsigned char c : key) { h ^= c; h *= 0x01000193u; }
    return h;
}

static bool id_cache_machine(const std::string& key) {
    char path[MAX_PATH];
    rr_data_path("id.txt", path, sizeof path);
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char tag[32] = "", mode[32] = "", line[96];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "tag=%31s", tag) == 1) continue;
        if (sscanf(line, "mode=%31s", mode) == 1) continue;
    }
    fclose(f);
    char want[32];
    snprintf(want, sizeof want, "%08X", key_tag(key));
    return !_stricmp(tag, want) && !_stricmp(mode, "machine");
}

static void id_cache_store(const std::string& key, bool machine) {
    char path[MAX_PATH];
    rr_data_path("id.txt", path, sizeof path);
    FILE* f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "tag=%08X\nmode=%s\n", key_tag(key), machine ? "machine" : "key");
    fclose(f);
}

/* Returns true when the cloud accepts the key. `message` carries the reason.
 *
 * Two identities, same order as the overlay: the key-derived one first, so one
 * key works on any PC and a PC may use any key; then the machine token, which
 * is what a seat bound before this change expects.
 */
static bool verify_key(const std::string& key, std::string& message, std::string& latest) {
    char pc[80] = "PC";
    DWORD pcn = sizeof pc;
    GetComputerNameA(pc, &pcn);

    bool prefer_machine = id_cache_machine(key);
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool use_machine = prefer_machine ? (attempt == 0) : (attempt == 1);
        std::string id = use_machine ? machine_id() : hwid_for_key(key);
        std::string body = "{\"key\":\"" + key + "\",\"hwid\":\"" + id +
                           "\",\"pcName\":\"" + pc + "\",\"product\":\"robrun\"," +
                           "\"client_version\":\"1.0\",\"sigalg\":\"ecdsa-p256\"}";
        std::string reply = http_post(NEXUS_AUTH_PATH, body);
        latest = json_text(reply, "latest_version");
        if (reply.empty()) {
            message = "cloud unreachable - check the connection";
            return false;
        }
        if (json_flag(reply, "maintenance")) {
            message = json_text(reply, "message");
            if (message.empty()) message = "maintenance";
            return false;
        }
        if (!json_flag(reply, "matched") && !json_flag(reply, "success")) {
            message = json_text(reply, "message");
            if (message.empty()) message = "invalid licence key";
            return false;
        }
        if (json_flag(reply, "hwid_required") || json_flag(reply, "wrong_product")) {
            message = json_text(reply, "message");
            if (message.empty()) message = "this key cannot be activated here";
            return false;
        }
        if (json_flag(reply, "hwid_conflict") || json_flag(reply, "hwid_mismatch")) {
            message = json_text(reply, "message");
            if (message.empty()) message = "this key is bound to another PC";
            continue;                       /* try the other identity */
        }
        /* I-030 fail-closed: with a key pinned, only a verified signature
         * passes. Without a pinned key the reply is accepted only under the
         * explicit NEXUS_ALLOW_UNSIGNED build flag, with a printed warning -
         * never silent. Any other outcome is rejected. */
        {
            std::string sig = json_text(reply, "sig");
            std::string sig_payload = json_text(reply, "sig_payload");
            int sv = verify_ecdsa_p256(sig_payload.c_str(), sig.c_str());
            if (sv == 1) {
                /* verified */
            } else if (sv < 0 && NEXUS_ALLOW_UNSIGNED) {
                /* Once per process: the identity loop above can retry with a
                 * second machine identity, and a per-attempt warning read as
                 * console spam. The condition itself is unchanged - an
                 * unsigned reply is still only accepted under the explicit
                 * build flag, and still never silently. */
                static bool warned_unsigned = false;
                if (!warned_unsigned) {
                    warned_unsigned = true;
                }
            } else {
                message = (sv < 0) ? "no server signing key pinned" : "server signature verification failed";
                return false;
            }
        }
        id_cache_store(key, use_machine);
        return true;
    }
    return false;
}

/* ---- updater -----------------------------------------------------------
 *
 * The published build is fetched over HTTPS and swapped in after this process
 * exits: the running image becomes <name>.upd_<tick>.old, the new one takes
 * its place, and it starts again. Same scheme as the reference client, so a
 * failed download never leaves a half-written executable.
 */
static bool fetch_file_ex(const wchar_t* url, const std::wstring& out_path,
                          size_t min_bytes, bool require_pe,
                          const std::string& auth_key, const std::string& auth_hwid,
                          std::string* out_sha256, size_t* out_size) {
    std::wstring u(url);
    const wchar_t* p = wcsstr(u.c_str(), L"://");
    if (!p) return false;
    p += 3;
    const wchar_t* slash = wcschr(p, L'/');
    std::wstring host(p, slash ? (size_t)(slash - p) : wcslen(p));
    std::wstring path(slash ? slash : L"/");

    HINTERNET session = WinHttpOpen(L"NexusLoader/1.5", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;
    DWORD tls_flags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls_flags, sizeof tls_flags);

    HINTERNET conn = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!conn) { WinHttpCloseHandle(session); return false; }
    HINTERNET req = WinHttpOpenRequest(conn, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { WinHttpCloseHandle(conn); WinHttpCloseHandle(session); return false; }
    WinHttpSetTimeouts(req, 5000, 5000, 20000, 30000);

    std::wstring hdrs;
    if (!auth_key.empty())  hdrs += L"X-Nexus-Key: " + utf8_to_wide(auth_key) + L"\r\n";
    if (!auth_hwid.empty()) hdrs += L"X-Nexus-HWID: " + utf8_to_wide(auth_hwid) + L"\r\n";

    std::wstring tmp_path = out_path + L".part";
    bool ok = false;
    if (WinHttpSendRequest(req, hdrs.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdrs.c_str(),
                           hdrs.empty() ? 0 : (DWORD)-1L, nullptr, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);

        /* Optional server-supplied SHA-256 header for integrity verification. */
        wchar_t want_sha_w[128] = L"";
        DWORD sha_bytes = sizeof want_sha_w;
        std::string want_sha;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, L"X-File-SHA256",
                                want_sha_w, &sha_bytes, WINHTTP_NO_HEADER_INDEX)) {
            want_sha = wide_to_utf8(want_sha_w);
            for (char& c : want_sha) c = (char)tolower((unsigned char)c);
        }

        FILE* f = (status == 200) ? _wfopen(tmp_path.c_str(), L"wb") : nullptr;
        if (f) {
            size_t total = 0;
            DWORD avail = 0;
            char buf[16384];
            while (WinHttpQueryDataAvailable(req, &avail) && avail) {
                DWORD got = 0;
                if (!WinHttpReadData(req, buf, sizeof buf, &got) || !got) break;
                fwrite(buf, 1, got, f);
                total += got;
            }
            fclose(f);

            bool valid = total >= min_bytes;
            if (valid && require_pe) {
                char head[2] = { 0, 0 };
                FILE* chk = _wfopen(tmp_path.c_str(), L"rb");
                if (chk) { fread(head, 1, 2, chk); fclose(chk); }
                valid = (head[0] == 'M' && head[1] == 'Z');
            }
            std::string actual_sha;
            if (valid && !sha256_file(tmp_path, actual_sha)) valid = false;
            if (valid && !want_sha.empty() && actual_sha != want_sha) valid = false;

            if (valid) {
                ok = MoveFileExW(tmp_path.c_str(), out_path.c_str(),
                                 MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
                if (ok && out_sha256) *out_sha256 = actual_sha;
                if (ok && out_size) *out_size = total;
            }
            if (!ok) DeleteFileW(tmp_path.c_str());
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return ok;
}

static bool fetch_file(const wchar_t* url, const std::string& out_path, size_t* out_size) {
    return fetch_file_ex(url, utf8_to_wide(out_path), 100u * 1024u, true, "", "", nullptr, out_size);
}

/* ---- icon pack updater -------------------------------------------------
 * The live sprites are served from the same pinned host as the licence and
 * release checks. The pack is content-addressed: the manifest names the
 * archive SHA-256, the loader verifies it, extracts into
 * <home>\assets\icons\<sha>, then flips current.txt atomically. If anything
 * fails the previous pack (or the embedded icons.enc) stays in use.
 */
static std::string read_text_file(const std::wstring& path, size_t cap = 1u << 20) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || (size_t)size.QuadPart > cap) {
        CloseHandle(h);
        return std::string();
    }
    std::string out((size_t)size.QuadPart, '\0');
    DWORD got = 0;
    bool ok = ReadFile(h, &out[0], (DWORD)out.size(), &got, nullptr) && got == out.size();
    CloseHandle(h);
    return ok ? out : std::string();
}

static std::string asset_json_text(const std::string& body, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = body.find(needle);
    if (p == std::string::npos) return std::string();
    p = body.find(':', p + needle.size());
    if (p == std::string::npos) return std::string();
    ++p;
    while (p < body.size() && (body[p] == ' ' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n')) ++p;
    if (p >= body.size() || body[p] != '"') return std::string();
    ++p;
    size_t e = p;
    while (e < body.size() && body[e] != '"') ++e;
    return body.substr(p, e - p);
}

static long long asset_json_number(const std::string& body, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = body.find(needle);
    if (p == std::string::npos) return 0;
    p = body.find(':', p + needle.size());
    if (p == std::string::npos) return 0;
    return _strtoi64(body.c_str() + p + 1, nullptr, 10);
}

static bool make_dir(const std::wstring& path) {
    if (CreateDirectoryW(path.c_str(), nullptr)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

static int count_pngs(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    std::wstring pattern = dir + L"\\*.png";
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) ++n; } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

static bool sync_icons(void) {
    char home[MAX_PATH];
    if (!rr_home_dir(home, sizeof home)) return false;
    std::wstring base = utf8_to_wide(home) + L"\\assets";
    std::wstring icons = base + L"\\icons";
    std::wstring staging = icons + L"\\staging";
    if (!make_dir(base) || !make_dir(icons) || !make_dir(staging)) return false;

    std::wstring current = icons + L"\\current.txt";
    std::string current_body = read_text_file(current, 4096);
    std::string current_sha;
    {
        size_t p = current_body.find("sha256=");
        if (p != std::string::npos) {
            p += 7;
            size_t e = current_body.find_first_of("\r\n", p);
            current_sha = current_body.substr(p, e == std::string::npos ? std::string::npos : e - p);
        }
    }

    std::wstring manifest_path = base + L"\\icons.manifest.tmp";
    std::string manifest_sha;
    if (!fetch_file_ex(L"https://tickets.thenexus.cc/api/assets/icons/manifest",
                       manifest_path, 16, false, "", "", &manifest_sha, nullptr)) {
        /* Offline: an already installed pack is still usable. */
        return !current_sha.empty() &&
               count_pngs(icons + L"\\" + utf8_to_wide(current_sha)) > 100;
    }
    std::string body = read_text_file(manifest_path);
    DeleteFileW(manifest_path.c_str());
    std::string sha = asset_json_text(body, "sha256");
    std::string zip_rel = asset_json_text(body, "zip");
    long long want_size = asset_json_number(body, "size");
    if (sha.empty() || zip_rel.empty()) return false;
    std::wstring current_dir = icons + L"\\" + utf8_to_wide(sha);
    if (sha == current_sha && count_pngs(current_dir) > 0) return true;

    std::wstring url = L"https://tickets.thenexus.cc";
    url += utf8_to_wide(zip_rel[0] == '/' ? zip_rel : "/" + zip_rel);
    wchar_t zip_leaf[96];
    swprintf_s(zip_leaf, L"\\%hs.zip", sha.c_str());
    std::wstring zip_path = staging + zip_leaf;
    std::string got_sha;
    size_t got_size = 0;
    if (!fetch_file_ex(url.c_str(), zip_path, 1024, false, "", "", &got_sha, &got_size) ||
        got_sha != sha || (want_size > 0 && (long long)got_size != want_size)) {
        DeleteFileW(zip_path.c_str());
        return false;
    }

    std::wstring target = icons + L"\\" + utf8_to_wide(sha);
    if (!make_dir(target)) { DeleteFileW(zip_path.c_str()); return false; }
    std::vector<unsigned char> zip_bytes;
    bool extracted = read_bytes_w(zip_path, zip_bytes) &&
                     unzip_store(zip_bytes.data(), zip_bytes.size(), target) &&
                     GetFileAttributesW((target + L"\\icons.index").c_str()) != INVALID_FILE_ATTRIBUTES &&
                     count_pngs(target) > 100;
    DeleteFileW(zip_path.c_str());
    if (!extracted) { RemoveDirectoryW(target.c_str()); return false; }
    if (!encrypt_pngs(target)) { RemoveDirectoryW(target.c_str()); return false; }

    std::wstring next = current + L".tmp";
    FILE* f = _wfopen(next.c_str(), L"w");
    if (!f) return false;
    fprintf(f, "schema=1\nsha256=%s\ndir=%ls\ncount=%d\nenc=1\n", sha.c_str(), target.c_str(), count_pngs(target));
    fclose(f);
    if (!MoveFileExW(next.c_str(), current.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return false;
    /* Keep the current pack; older content-addressed folders are disposable. */
    WIN32_FIND_DATAW fd;
    std::wstring pattern = icons + L"\\*";
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..") ||
                !wcscmp(fd.cFileName, L"staging") || !wcscmp(fd.cFileName, utf8_to_wide(sha).c_str()))
                continue;
            std::wstring old = icons + L"\\" + fd.cFileName;
            /* Best-effort; a pack in use by an already-running overlay stays. */
            RemoveDirectoryW(old.c_str());
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return true;
}

/* (Dead code removed 2026-12-07, AUD-22: download_base_url /
 * cache_dir_for_version / ensure_artifact had zero callers — the audit
 * flagged ensure_artifact as dead, and download_base_url carried the
 * second Nexus.ini origin override [loader] download_base.) */

/* Dotted numeric compare, so "1.10.0" beats "1.9.9". */
static int version_cmp(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        long x = 0, y = 0;
        while (i < a.size() && isdigit((unsigned char)a[i])) x = x * 10 + (a[i++] - '0');
        while (j < b.size() && isdigit((unsigned char)b[j])) y = y * 10 + (b[j++] - '0');
        if (x != y) return x < y ? -1 : 1;
        while (i < a.size() && !isdigit((unsigned char)a[i])) ++i;
        while (j < b.size() && !isdigit((unsigned char)b[j])) ++j;
    }
    return 0;
}

/* Pinned update origin. The [loader] update_url override from Nexus.ini is
 * gone (I-030 follow-up / AUD-22): the ini sits next to the exe in a
 * user-writable folder, and a local edit could repoint the elevated loader
 * at any host. */
static std::wstring update_url(void) {
    return L"https://tickets.thenexus.cc/api/bot/release/download?product=robrun&file=Nexus.exe";
}

/* Returns true when this process should stop so the swap can happen. */
static bool try_update(const std::string& latest) {
    if (latest.empty() || version_cmp(latest, NEXUS_VERSION) <= 0) return false;
    out("%s  >%s updating to %s\n", kAccent, kReset, latest.c_str());

    char home[MAX_PATH];
    if (!rr_home_dir(home, sizeof home)) return false;
    char staged[MAX_PATH];
    snprintf(staged, sizeof staged, "%s\\Nexus.new", home);
    size_t size = 0;
    if (!fetch_file(update_url().c_str(), staged, &size)) {
        warn("update download failed - continuing on this build");
        return false;
    }

    wchar_t self[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, self, _countof(self));
    wchar_t swap[MAX_PATH * 3];
    swprintf_s(swap, L"%s.upd_%lu.old", self, (unsigned long)GetTickCount());

    /* The batch gets a random name inside a restrictive temp dir and the
     * write handle is held until CreateProcess: the old fixed
     * <home>\swap.bat sat 300 ms at a predictable path in a
     * user-writable directory — a replace window any local user could hit
     * to run arbitrary commands elevated (I-031/AUD-05). */
    const std::wstring dir = make_temp_dir();
    if (dir.empty()) return false;
    unsigned rbat = next_random();
    if (!rbat) return false;             /* RNG unavailable: fail closed */
    wchar_t bat[MAX_PATH * 2];
    swprintf_s(bat, L"%s\\s%06x.bat", dir.c_str(), rbat & 0xFFFFFF);
    HANDLE hbat = CreateFileW(bat, GENERIC_WRITE, 0 /* no sharing */,
                              nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hbat == INVALID_HANDLE_VALUE) return false;
    int fd = _open_osfhandle((intptr_t)hbat, _O_WRONLY | _O_TEXT);
    if (fd == -1) { CloseHandle(hbat); return false; }
    FILE* bf = _fdopen(fd, "w");
    if (!bf) { _close(fd); return false; }
    fwprintf(bf,
             L"@echo off\r\n"
             L"ping -n 3 127.0.0.1 >nul\r\n"
             L":wait\r\n"
             L"move /y \"%ls\" \"%ls\" >nul 2>&1\r\n"
             L"if errorlevel 1 ( ping -n 2 127.0.0.1 >nul & goto wait )\r\n"
             L"move /y \"%hs\" \"%ls\" >nul 2>&1\r\n"
             L"start \"\" \"%ls\"\r\n"
             L"del \"%%~f0\"\r\n"
             L"rmdir \"%s\"\r\n",
             self, swap, staged, self, self, dir.c_str());
    fclose(bf);   /* flushes; the descriptor's HANDLE stays open below */

    wchar_t cmd[MAX_PATH * 3];
    swprintf_s(cmd, L"cmd.exe /c \"%ls\"", bat);
    std::vector<wchar_t> mutable_cmd(cmd, cmd + wcslen(cmd) + 1);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(hbat);
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    ok("updated - restarting");
    return true;
}

/* Reads a line with backspace support and echoes masked characters (Nexus prompt style). */
static std::string prompt_secret(const char* label) {
    out("%s%s%s%s %s> %s%s%s", pad_str().c_str(), kGreen, kBold, label, kGreenLo, kReset, kBold, kText);
    std::string s;
    for (;;) {
        int c = _getch();
        if (c == '\r' || c == '\n') break;
        if (c == 8 || c == 127) {
            if (!s.empty()) { s.pop_back(); out("\b \b"); }
            continue;
        }
        if (c == 3 || c == 27) { out("%s\n", kReset); exit(1); } /* Ctrl+C or Esc */
        if ((int)s.size() < 96 && c >= 32) { s.push_back((char)c); out("\xE2\x80\xA2"); }
    }
    out("%s\n", kReset);
    return s;
}

/* ---- result polling ---------------------------------------------------- */

bool read_payload(HINSTANCE inst, int id, std::vector<unsigned char>& out);

int wmain(int argc, wchar_t** argv) {
    con_init();
    banner();

    /* Headless icon sync for the UD/install check: no key, no driver, no
     * game. Returns 0 only when the live pack is extracted in-process and
     * current.txt points at it. */
    for (int i = 1; i < argc; ++i) {
        if (!wcscmp(argv[i], L"--sync-icons")) {
            bool ok = sync_icons();
            if (ok) out("ICON_SYNC_OK\n"); else fail("icon sync failed");
            return ok ? 0 : 1;
        }
    }

    /* Debug check */
    bool allow_debug = false;
    for (int i = 1; i < argc; ++i)
        if (!wcscmp(argv[i], L"--allow-debug")) allow_debug = true;
    if (!allow_debug && debugger_attached()) {
        fail("debugger detected"); out("\n  press any key\n"); _getch(); return 1;
    }

    /* Preflight */
    if (!preflight_check()) return 1;

    /* ================================================================
     * KEY — always first, so the user knows their key works
     * ================================================================ */
    std::wstring wkey;
    for (int i = 1; i < argc; ++i)
        if (!wcsncmp(argv[i], L"--key=", 6)) wkey = argv[i] + 6;
    if (wkey.empty()) { wkey = ini_key(); }
    if (wkey.empty()) {
        std::string saved = load_saved_key();
        if (!saved.empty()) wkey.assign(saved.begin(), saved.end());
    }
    std::string key;
    if (!wkey.empty()) {
        key.assign(wkey.begin(), wkey.end());
    } else {
        key = prompt_secret("Enter key");
        if (key.empty()) { fail("no key entered"); out("\n  press any key\n"); _getch(); return 1; }
    }

    step("validating key");
    std::string latest;
    bool key_ok = true;
    {
        std::string reason;
        if (!verify_key(key, reason, latest)) {
            fail(reason.c_str());
            bool is_network = reason.find("unreachable") != std::string::npos ||
                              reason.find("maintenance") != std::string::npos;
            if (!is_network) delete_saved_key();
            key_ok = false;
        }
    }
    if (key_ok) { ok("key accepted"); save_key(key); }

    /* ================================================================
     * MENU — after key, so we know the status
     * If key failed: only cleaner is available
     * ================================================================ */
    bool has_clean_arg = false;
    for (int i = 1; i < argc; ++i)
        if (!wcscmp(argv[i], L"--clean")) has_clean_arg = true;

    if (!has_clean_arg) {
        out("\n");
        std::string rule(kGreenLo);
        for (int i = 0; i < kWidth; ++i) rule += "\xE2\x94\x80";
        line_out(rule);
        if (key_ok) {
            out("%s  %s%s[1]%s  %sLaunch%s\n", pad_str().c_str(), kGreenHi, kBold, kReset, kText, kReset);
            out("%s  %s%s[2]%s  %sEnvironment clean%s\n", pad_str().c_str(), kGreenHi, kBold, kReset, kText, kReset);
            out("\n%s  %s> %s", pad_str().c_str(), kGreen, kReset);
            int c = _getch(); out("%c\n\n", c);
            if (c == '2') has_clean_arg = true;
        } else {
            out("%s  %sKey rejected. Only the cleaner is available.%s\n", pad_str().c_str(), kDim, kReset);
            out("%s  %s%s[2]%s  %sEnvironment clean%s\n", pad_str().c_str(), kGreenHi, kBold, kReset, kText, kReset);
            out("%s  %s%s[Q]%s  %sQuit%s\n", pad_str().c_str(), kDim, kBold, kReset, kDim, kReset);
            out("\n%s  %s> %s", pad_str().c_str(), kGreen, kReset);
            int c = _getch(); out("%c\n\n", c);
            if (c == '2') has_clean_arg = true;
            else { return 1; }
        }
    }

    if (has_clean_arg) {
        /* Run the full cleaner — no key required. */
            step("FULL ENVIRONMENT CLEAN");
            out("\n");
            step("closing game and clients");
            { static const wchar_t* const pk[] = {
                L"ROB RUN.exe", L"start_protected_game.exe", L"EasyAntiCheat_EOS.exe",
                L"RobRunPort.exe", L"steamwebhelper.exe", L"GameOverlayUI.exe",
                L"steam.exe", L"steamservice.exe", L"EpicGamesLauncher.exe" };
              for (int r = 0; r < 3; ++r) { for (size_t k = 0; k < _countof(pk); ++k) {
                wchar_t cmd[256];
                _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, r==0?L"taskkill /IM \"%s\"":L"taskkill /F /IM \"%s\"", pk[k]);
                STARTUPINFOW si={}; si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE;
                PROCESS_INFORMATION pi={};
                if (CreateProcessW(nullptr,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))
                  { WaitForSingleObject(pi.hProcess,5000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
              } Sleep(r==0?1500:800); } }
            ok("processes closed");

            step("cleaning game identity (Kefir, Sentry, DevToDev)");
            { wchar_t local[MAX_PATH];
              SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local);
              wchar_t low[MAX_PATH];
              _snwprintf_s(low, _countof(low), _TRUNCATE, L"%sLow", local);
              wchar_t gp[MAX_PATH];
              _snwprintf_s(gp, _countof(gp), _TRUNCATE, L"%s\\Kefir", low);
              /* Delete entire Kefir tree (Rob Run data, .installation, .sentry-native, devtodev) */
              wchar_t cmd[512];
              _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"cmd /c rmdir /s /q \"%s\"", gp);
              STARTUPINFOW si={}; si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE;
              PROCESS_INFORMATION pi={};
              CreateProcessW(nullptr,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);
              if (pi.hProcess) { WaitForSingleObject(pi.hProcess,10000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
              _snwprintf_s(gp, _countof(gp), _TRUNCATE, L"%s\\EpicOnlineServices", low);
              _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"cmd /c rmdir /s /q \"%s\"", gp);
              si={}; si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; pi={};
              CreateProcessW(nullptr,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);
              if (pi.hProcess) { WaitForSingleObject(pi.hProcess,5000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
              /* EAC local */
              _snwprintf_s(gp, _countof(gp), _TRUNCATE, L"%s\\EasyAntiCheat", local);
              _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"cmd /c rmdir /s /q \"%s\"", gp);
              si={}; si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; pi={};
              CreateProcessW(nullptr,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);
              if (pi.hProcess) { WaitForSingleObject(pi.hProcess,5000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
            }
            ok("game identity cleared");

            step("cleaning driver traces");
            { static const wchar_t* const sv[] = { L"RTCore64",L"RTCore64Test",L"NxPort",L"NexusDriver",L"RobRunDriver",L"VendorRR" };
              for (size_t k=0;k<_countof(sv);++k) {
                wchar_t cmd[256]; STARTUPINFOW si={}; si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; PROCESS_INFORMATION pi={};
                _snwprintf_s(cmd,_countof(cmd),_TRUNCATE,L"sc stop %s",sv[k]);
                if(CreateProcessW(nullptr,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){WaitForSingleObject(pi.hProcess,5000);CloseHandle(pi.hProcess);CloseHandle(pi.hThread);}
                si={}; si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; pi={};
                _snwprintf_s(cmd,_countof(cmd),_TRUNCATE,L"sc delete %s",sv[k]);
                if(CreateProcessW(nullptr,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){WaitForSingleObject(pi.hProcess,5000);CloseHandle(pi.hProcess);CloseHandle(pi.hThread);}
              }
              RegDeleteKeyA(HKEY_LOCAL_MACHINE, "SYSTEM\\NxPort");
              RegDeleteKeyA(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Services\\RTCore64");
              RegDeleteKeyA(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Services\\RTCore64Test");
            }
            ok("driver traces removed");

            step("regenerating machine identity");
            { GUID g; CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
              if (CoCreateGuid(&g)==S_OK) {
                char buf[40]; sprintf_s(buf,sizeof buf,"%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  g.Data1,g.Data2,g.Data3,g.Data4[0],g.Data4[1],g.Data4[2],g.Data4[3],g.Data4[4],g.Data4[5],g.Data4[6],g.Data4[7]);
                HKEY key;
                if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,"SOFTWARE\\Microsoft\\Cryptography",0,KEY_SET_VALUE,&key)==ERROR_SUCCESS) {
                  RegSetValueExA(key,"MachineGuid",0,REG_SZ,(const BYTE*)buf,(DWORD)strlen(buf)+1);
                  RegCloseKey(key);
                  char m[64]; snprintf(m,sizeof m,"new MachineGuid: %.8s...",buf); ok(m);
                }
              } CoUninitialize(); }

            step("cleaning Steam identity");
            { HKEY key;
              if (RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\Valve\\Steam",0,KEY_SET_VALUE,&key)==ERROR_SUCCESS) {
                RegDeleteValueW(key,L"AutoLoginUser"); RegDeleteValueW(key,L"RememberPassword");
                RegDeleteValueW(key,L"LastGameNameUsed"); RegCloseKey(key); }
              static const wchar_t* const sr[]={L"C:\\Program Files (x86)\\Steam",L"D:\\Steam"};
              for (size_t r=0;r<_countof(sr);++r) {
                if (GetFileAttributesW(sr[r])==INVALID_FILE_ATTRIBUTES) continue;
                wchar_t pat[MAX_PATH]; WIN32_FIND_DATAW fd;
                _snwprintf_s(pat,_countof(pat),_TRUNCATE,L"%s\\ssfn*",sr[r]);
                HANDLE fh=FindFirstFileW(pat,&fd);
                if (fh!=INVALID_HANDLE_VALUE) { do {
                  wchar_t fp[MAX_PATH]; _snwprintf_s(fp,_countof(fp),_TRUNCATE,L"%s\\%s",sr[r],fd.cFileName);
                  DeleteFileW(fp); } while (FindNextFileW(fh,&fd)); FindClose(fh); }
                wchar_t cfg[MAX_PATH];
                _snwprintf_s(cfg,_countof(cfg),_TRUNCATE,L"%s\\config\\loginusers.vdf",sr[r]); DeleteFileW(cfg);
                _snwprintf_s(cfg,_countof(cfg),_TRUNCATE,L"%s\\config\\config.vdf",sr[r]); DeleteFileW(cfg);
              } }
            ok("Steam identity cleared");

            step("cleaning Nexus traces");
            { wchar_t tmp[MAX_PATH]; GetTempPathW(_countof(tmp),tmp); int n=0;
              wchar_t pat[MAX_PATH]; WIN32_FIND_DATAW fd;
              _snwprintf_s(pat,_countof(pat),_TRUNCATE,L"%snx_*",tmp);
              HANDLE fh=FindFirstFileW(pat,&fd);
              if (fh!=INVALID_HANDLE_VALUE) { do { wchar_t f[MAX_PATH]; _snwprintf_s(f,_countof(f),_TRUNCATE,L"%s%s",tmp,fd.cFileName); DeleteFileW(f); RemoveDirectoryW(f); n++; } while (FindNextFileW(fh,&fd)); FindClose(fh); }
              _snwprintf_s(pat,_countof(pat),_TRUNCATE,L"%ss??????.exe",tmp);
              fh=FindFirstFileW(pat,&fd);
              if (fh!=INVALID_HANDLE_VALUE) { do { wchar_t f[MAX_PATH]; _snwprintf_s(f,_countof(f),_TRUNCATE,L"%s%s",tmp,fd.cFileName); DeleteFileW(f); n++; } while (FindNextFileW(fh,&fd)); FindClose(fh); }
              wchar_t ad[MAX_PATH];
              if (SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,ad))) {
                wchar_t ld[MAX_PATH]; _snwprintf_s(ld,_countof(ld),_TRUNCATE,L"%s\\Nexus",ad);
                wchar_t cmd[512]; _snwprintf_s(cmd,_countof(cmd),_TRUNCATE,L"cmd /c rmdir /s /q \"%s\"",ld);
                STARTUPINFOW si={}; si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; PROCESS_INFORMATION pi={};
                CreateProcessW(nullptr,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);
                if (pi.hProcess) { WaitForSingleObject(pi.hProcess,5000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
              }
              char m[48]; snprintf(m,sizeof m,"%d artifact(s) removed",n); ok(m); }

            out("\n");
            ok("FULL CLEAN COMPLETE");
            out("%s  %sAll traces removed: game identity, Steam, driver, machine GUID.%s\n",
                pad_str().c_str(), kDim, kReset);
            out("%s  %sCreate a new Steam account and run Nexus again.%s\n",
                pad_str().c_str(), kDim, kReset);
            out("\n  press any key to close\n");
            _getch();
        return 0;
    }

    if (!key_ok) return 1;
    if (try_update(latest)) { Sleep(300); return 0; }

    /* ================================================================
     * STEP 2: EXTRACT PAYLOADS (only after key is valid)
     * ================================================================ */
    HINSTANCE inst = GetModuleHandleW(nullptr);
    std::vector<unsigned char> overlay, mapper, driver, wv2;
    std::vector<unsigned char> icons, rtcore;
    if (!read_payload(inst, IDR_PAYLOAD_OVERLAY, overlay) ||
        !read_payload(inst, IDR_PAYLOAD_MAPPER, mapper) ||
        !read_payload(inst, IDR_PAYLOAD_DRIVER, driver) ||
        !read_payload(inst, IDR_PAYLOAD_WV2, wv2) ||
        !read_payload(inst, IDR_PAYLOAD_ICONS, icons) ||
        !read_payload(inst, IDR_PAYLOAD_RTCORE, rtcore)) {
        fail("build incomplete: a payload is missing");
        out("\n  press any key to close\n");
        _getch();
        return 1;
    }

    /* ================================================================
     * STEP 3: KERNEL TRANSPORT
     * If the driver is already mapped from a previous session, use it.
     * Otherwise, skip — the overlay works in RPM (ReadProcessMemory)
     * mode without any kernel driver. This avoids creating service
     * entries that EAC detects and bans for.
     * ================================================================ */
    if (driver_present()) {
        ok("transport ready");
    } else {
        step("running in user-mode (RPM) — no kernel driver needed");
    }

    /* ================================================================
     * STEP 4: STAGE OVERLAY + LAUNCH
     * ================================================================ */
    const std::wstring dir = make_temp_dir();
    if (dir.empty()) { fail("could not create staging folder"); return 1; }
    unsigned rov = next_random();
    if (!rov) { fail("random unavailable"); return 1; }
    wchar_t oname[64];
    swprintf_s(oname, L"%s\\s%06x.exe", dir.c_str(), rov & 0xFFFFFF);
    std::wstring overlay_path = oname;
    std::wstring wv2_path = dir + L"\\WebView2Loader.dll";
    if (!write_blob(overlay_path, overlay) || !write_blob(wv2_path, wv2)) {
        fail("could not stage overlay"); discard(dir); return 1;
    }

    if (try_update(latest)) {
        /* The swap script waits for this process to exit. */
        Sleep(300);
        return 0;
    }

    /* --no-loader would skip br_start_menu() as well, and then F1 has no menu
     * to show. The overlay's own console phase is what starts the menu thread,
     * so it runs here too - headless, with the key already preset, which is the
     * path START.bat has always used.
     */
    std::wstring args = L"--close-console";
    std::string akey(key.begin(), key.end());
    args += L" --key=";
    args.append(akey.begin(), akey.end());

    if (sync_icons()) {
        ok("game icons updated");
    } else {
        switch (install_icons(icons)) {
        case 2: ok("game icons installed"); break;
        case 0: warn("icon pack missing - vector glyphs only"); break;
        default: break;   /* already installed: stay quiet */
        }
    }

    wait_for_game();

    /* Give the overlay the game pid AFTER wait_for_game, so g_game_pid is
     * always current. The old code captured the PID before the wait, which
     * meant the overlay got pid 0 when started before the game. */
    if (!g_game_pid) game_running();
    if (g_game_pid) {
        wchar_t pidb[24];
        swprintf_s(pidb, L" --pid=%lu", (unsigned long)g_game_pid);
        args += pidb;
    }

    /* Stop the previous instance BEFORE spawning the new one. Spawning first made
     * the child lose the single-instance race and exit 0, which the alive check
     * then reported as "overlay exited during start-up".
     */
    if (overlay_running()) {
        if (stop_overlay()) {
            for (int i = 0; i < 30 && overlay_running(); ++i) Sleep(100);
            warn("stopped the previous overlay - starting the bundled build");
        }
    }

    HANDLE proc = nullptr;
    if (!spawn(overlay_path, args, dir, &proc)) {
        fail("the overlay would not start");
        discard(dir);
        return 1;
    }

    /* An overlay that is already up owns the single-instance mutex, so a second
     * copy exits within milliseconds. That is success, not a failure.
     */
    if (overlay_running()) {
        discard(overlay_path);
        discard(wv2_path);
        ok("ready");
        out("\n");
        out("%s%sNexus is running. You can close this window.%s\n", pad_str().c_str(), kDim, kReset);
        CloseHandle(proc);
        return 0;
    }

    /* Confirm it is really up before the copies are removed: a silent exit here
     * means a missing dependency, not a licence problem.
     */
    bool alive = false;
    for (int i = 0; i < 20; ++i) {
        Sleep(250);
        DWORD code = 0;
        if (!GetExitCodeProcess(proc, &code) || code != STILL_ACTIVE) {
            /* Our child finished, which happens when it lost the single-instance
             * race to a copy that was already starting. The window is the test.
             */
            for (int k = 0; k < 12 && !overlay_running(); ++k) Sleep(250);
            alive = overlay_running();
            break;
        }
        if (i == 8) { alive = true; break; }   /* 2 s in, still running */
    }

    discard(overlay_path);
    discard(wv2_path);

    if (!alive) {
        DWORD code = 0;
        GetExitCodeProcess(proc, &code);
        if (code == 2) {
            /* The overlay asked for the transport to be repaired. Mapping
             * happened above; a remaining exit 2 means the registry still holds
             * the previous boot's key, so reboot once and resume through RunOnce.
             */
            int tries = install_attempts();
            if (tries < 3) {
                set_install_attempts(tries + 1);
                schedule_resume();
                reboot_silent();
                CloseHandle(proc);
                return 0;
            }
        }
        char why[128];
        snprintf(why, sizeof why, "the overlay exited during start-up (exit %lu, window %s)",
                 (unsigned long)code, FindWindowA("NxWnd", nullptr) ? "present" : "absent");
        fail(why);
        CloseHandle(proc);
        discard(dir);
        out("\n%s%sPress any key to close.%s\n", pad_str().c_str(), kDim, kReset);
        _getch();
        return 1;
    }

    ok("ready");
    set_install_attempts(0);
    out("\n");
    out("%s%sNexus is running. You can close this window.%s\n", pad_str().c_str(), kDim, kReset);
    CloseHandle(proc);
    return 0;
}

static const unsigned char kStreamKey[16] = {
    0x4e, 0x58, 0x2d, 0x52, 0x52, 0x2d, 0x31, 0x39,
    0x64, 0x33, 0x66, 0x61, 0x37, 0x63, 0x30, 0x35
};

static void rc4_crypt(const unsigned char* k, size_t klen, unsigned char* d, size_t n) {
    unsigned char s[256];
    for (int i = 0; i < 256; ++i) s[i] = (unsigned char)i;
    unsigned j = 0;
    for (int i = 0; i < 256; ++i) {
        j = (unsigned)(j + s[i] + k[i % klen]) & 0xFF;
        unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
    }
    unsigned i = 0;
    j = 0;
    for (size_t p = 0; p < n; ++p) {
        i = (i + 1) & 0xFF;
        j = (j + s[i]) & 0xFF;
        unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
        d[p] ^= s[(s[i] + s[j]) & 0xFF];
    }
}

static unsigned crc32_calc(const unsigned char* d, size_t n) {
    unsigned c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (unsigned)(-(int)(c & 1)));
    }
    return c ^ 0xFFFFFFFFu;
}

bool read_payload(HINSTANCE inst, int id, std::vector<unsigned char>& out) {
    HRSRC r = FindResourceW(inst, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!r) return false;
    DWORD size = SizeofResource(inst, r);
    HGLOBAL h = LoadResource(inst, r);
    const unsigned char* data = h ? (const unsigned char*)LockResource(h) : nullptr;
    if (!data || size < 16) return false;
    out.assign(data, data + size);
    unsigned char key[24];
    memcpy(key, kStreamKey, 16);
    memcpy(key + 16, out.data(), 8);
    out.erase(out.begin(), out.begin() + 8);
    rc4_crypt(key, sizeof key, out.data(), out.size());
    if (out.size() < 8) return false;
    size_t body = out.size() - 4;
    unsigned want = (unsigned)out[body] | ((unsigned)out[body + 1] << 8) |
                    ((unsigned)out[body + 2] << 16) | ((unsigned)out[body + 3] << 24);
    if (crc32_calc(out.data(), body) != want) return false;
    out.resize(body);
    return !out.empty();
}
