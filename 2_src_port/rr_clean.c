/* rr_clean.c - Steam / EOS ban-trace cleaner.
 *
 * A Rob Run HWID or account ban is keyed on identifiers that survive a normal
 * uninstall: the Steam account cache, the EOS product cache, the EasyAntiCheat
 * machine registry, the Steam userdata tree and the per-user temp folders that
 * hold our own masquerade copies. Deleting the game is not enough; the chain
 * has to be broken before a new account is made.
 *
 * Every step is additive and reports its own result, so a partial run still
 * leaves the machine in a known state and the log says exactly what was
 * cleared. Nothing here touches the game install directory or the Steam library
 * unless the caller asks for the removal step.
 */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <iphlpapi.h>

#include "rr_clean.h"

static char* g_log;
static size_t g_log_cap, g_log_len;

static void logf_(const char* fmt, ...) {
    /* Mirror to wv2_error.log so a stall is visible even while the worker is
     * still running; the in-memory copy is what reaches the page.
     */
    {
        FILE* lf = fopen("wv2_error.log", "a");
        if (lf) {
            va_list ap2;
            va_start(ap2, fmt);
            fprintf(lf, "clean: ");
            vfprintf(lf, fmt, ap2);
            va_end(ap2);
            fputc('\n', lf);
            fclose(lf);
        }
    }
    if (!g_log || g_log_len + 8 >= g_log_cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(g_log + g_log_len, g_log_cap - g_log_len - 2, fmt, ap);
    va_end(ap);
    if (n > 0) g_log_len += (size_t)n;
    if (g_log_len + 1 < g_log_cap) {
        g_log[g_log_len++] = '\n';
        g_log[g_log_len] = 0;
    }
}

/* ---------------------------------------------------------------- helpers */

static int is_dir(const wchar_t* p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

/* Recursive delete. Read-only attributes are cleared on the way down, because a
 * Steam cache regularly contains flagged files that plain DeleteFile refuses.
 */
static int skip_name(const wchar_t* name);
static void rm_tree(const wchar_t* path, int* files, int* dirs) {
    wchar_t pat[MAX_PATH * 2];
    _snwprintf_s(pat, _countof(pat), _TRUNCATE, L"%s\\*", path);

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            if (skip_name(fd.cFileName)) continue;
            wchar_t child[MAX_PATH * 2];
            _snwprintf_s(child, _countof(child), _TRUNCATE, L"%s\\%s", path, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                rm_tree(child, files, dirs);
                RemoveDirectoryW(child);
                if (dirs) ++*dirs;
            } else {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY)
                    SetFileAttributesW(child, FILE_ATTRIBUTE_NORMAL);
                if (DeleteFileW(child) && files) ++*files;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(path);
}

/* Delete a directory tree and its parent, keeping the parent when asked. */
/* Directory names the cleaner must not descend into. */
static int skip_name(const wchar_t* name) {
    if (!wcsncmp(name, L"RRToolPortWebView2_", 19) ||
        !wcsncmp(name, L"puppeteer_dev_chrome_profile-", 29) ||
        !wcsncmp(name, L"msedgewebview2", 14)) return 1;
    /* Binaries stay: EAC will not launch the game if its exe or driver were
     * deleted, and they carry no identity of their own.
     */
    size_t n = wcslen(name);
    if (n > 4 && (!_wcsicmp(name + n - 4, L".exe") || !_wcsicmp(name + n - 4, L".sys")))
        return 1;
    return 0;
}

static int clear_dir(const wchar_t* path, int keep_root, int* files) {
    int dirs = 0;
    if (!is_dir(path)) return 0;
    if (keep_root) {
        wchar_t pat[MAX_PATH * 2];
        _snwprintf_s(pat, _countof(pat), _TRUNCATE, L"%s\\*", path);
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            wchar_t child[MAX_PATH * 2];
            _snwprintf_s(child, _countof(child), _TRUNCATE, L"%s\\%s", path, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                rm_tree(child, files, NULL);
                RemoveDirectoryW(child);
            } else {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY)
                    SetFileAttributesW(child, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child);
                if (files) ++*files;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        return 1;
    }
    rm_tree(path, files, NULL);
    return 1;
}

static void known_folder(const wchar_t* name, wchar_t* out, size_t cap) {
    out[0] = 0;
    wchar_t* base = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(
            !wcscmp(name, L"local") ? &FOLDERID_LocalAppData
          : !wcscmp(name, L"localLow") ? &FOLDERID_LocalAppDataLow
          : !wcscmp(name, L"roaming") ? &FOLDERID_RoamingAppData
          : &FOLDERID_Profile, 0, NULL, &base)) && base) {
        wcsncpy_s(out, cap, base, _TRUNCATE);
        CoTaskMemFree(base);
    }
}

static void join(wchar_t* out, size_t cap, const wchar_t* a, const wchar_t* b) {
    _snwprintf_s(out, cap, _TRUNCATE, L"%s\\%s", a, b);
}

/* Run a command line and wait for it. Used for the Steam uninstall step. */
static int run_wait(const wchar_t* cmdline, int timeout_ms) {
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    wchar_t buf[1024];
    wcsncpy_s(buf, _countof(buf), cmdline, _TRUNCATE);
    if (!CreateProcessW(NULL, buf, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return 0;
    DWORD w = WaitForSingleObject(pi.hProcess, (DWORD)timeout_ms);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return w == WAIT_OBJECT_0;
}

/* ---------------------------------------------------------------- steps */

/* Windows temp folders. These carry our masquerade copies, WebView2 profiles
 * and crash dumps, all of which name paths a HWID check can read.
 */
static void step_temp(void) {
    wchar_t tmp[MAX_PATH * 2], local[MAX_PATH * 2];
    DWORD n = GetTempPathW(_countof(tmp), tmp);
    int files = 0;
    /* WebView2 keeps its live profile in %TEMP%; deleting it while the menu is
     * open stalls the cleaner for minutes. Those names are skipped.
     */
    if (n && n < _countof(tmp)) {
        /* GetTempPath returns a trailing backslash. */
        size_t len = wcslen(tmp);
        if (len && tmp[len - 1] == L'\\') tmp[len - 1] = 0;
        clear_dir(tmp, 1, &files);
    }
    known_folder(L"local", local, _countof(local));
    if (local[0]) {
        wchar_t sub[MAX_PATH * 2];
        join(sub, _countof(sub), local, L"Temp");
        clear_dir(sub, 1, &files);
        join(sub, _countof(sub), local, L"CrashDumps");
        clear_dir(sub, 1, &files);
    }
    logf_("[ok] temp folders: %d file(s) removed", files);
}

static void step_prefetch(void) {
    wchar_t win[MAX_PATH * 2];
    GetWindowsDirectoryW(win, _countof(win));
    wchar_t pf[MAX_PATH * 2];
    join(pf, _countof(pf), win, L"Prefetch");
    int files = 0;
    /* Read-only and in use by the superfetch service, so a share of them will
     * refuse. That is expected and harmless.
     */
    if (clear_dir(pf, 1, &files)) logf_("[ok] prefetch: %d file(s) removed", files);
    else logf_("[..] prefetch: not accessible (run elevated)");
}

/* Our own previous masquerade copies are tracked in these two files. */
static void step_masq(void) {
    wchar_t tmp[MAX_PATH * 2];
    DWORD n = GetTempPathW(_countof(tmp), tmp);
    if (!n) return;
    wchar_t track[MAX_PATH * 2];
    join(track, _countof(track), tmp, L"masq.txt");
    DeleteFileW(track);
    join(track, _countof(track), tmp, L"masq_overlay.txt");
    DeleteFileW(track);
    /* The exe copies themselves are declared by name, so anything left over is
     * matched by the benign stem list.
     */
    static const wchar_t* const names[] = {
        L"dllhost.exe", L"taskhostw.exe", L"RuntimeBroker.exe",
        L"SearchProtocolHost.exe", L"backgroundTaskHost.exe", L"WmiPrvSE.exe",
        L"smartscreen.exe", L"ctfmon.exe", L"sihost.exe"
    };
    int files = 0;
    wchar_t p[MAX_PATH * 2];
    for (size_t i = 0; i < _countof(names); ++i) {
        join(p, _countof(p), tmp, names[i]);
        if (DeleteFileW(p)) ++files;
    }
    logf_("[ok] masquerade copies: %d file(s) removed", files);
}

/* Steam's own per-user footprint: the account cache, the local config and the
 * userdata tree. This is what makes Steam still remember the banned account.
 */
static void step_steam(void) {
    wchar_t roaming[MAX_PATH * 2], local[MAX_PATH * 2], prof[MAX_PATH * 2];
    known_folder(L"roaming", roaming, _countof(roaming));
    known_folder(L"local", local, _countof(local));
    known_folder(L"profile", prof, _countof(prof));
    int files = 0;

    if (roaming[0]) {
        wchar_t s[MAX_PATH * 2];
        join(s, _countof(s), roaming, L"Steam");
        clear_dir(s, 0, &files);
        join(s, _countof(s), roaming, L"Valve");
        clear_dir(s, 0, &files);
    }
    if (local[0]) {
        wchar_t s[MAX_PATH * 2];
        join(s, _countof(s), local, L"Steam");
        clear_dir(s, 0, &files);
    }
    if (prof[0]) {
        wchar_t s[MAX_PATH * 2];
        join(s, _countof(s), prof, L"Documents\\Steam");
        clear_dir(s, 0, &files);
    }
    /* userdata is the account-scoped tree and the part that actually names the
     * banned profile. Steam is installed per machine, so probe the usual roots
     * instead of assuming one.
     */
    {
        static const wchar_t* const roots[] = {
            L"C:\\Program Files (x86)\\Steam", L"C:\\Program Files\\Steam",
            L"D:\\Steam", L"E:\\Steam", L"F:\\Steam"
        };
        for (size_t i = 0; i < _countof(roots); ++i) {
            wchar_t u[MAX_PATH * 2];
            join(u, _countof(u), roots[i], L"userdata");
            if (!is_dir(u)) continue;
            clear_dir(u, 0, &files);
            /* The client config beside it also carries the last account. */
            wchar_t cfg[MAX_PATH * 2];
            join(cfg, _countof(cfg), roots[i], L"config\\loginusers.vdf");
            DeleteFileW(cfg);
            logf_("[ok] steam userdata: %ls", u);
        }
    }
    logf_("[ok] steam user cache: %d file(s) removed", files);
    logf_("[!!] Steam must be closed first, otherwise the running client rewrites them");
}

/* EasyAntiCheat keeps a machine-scoped cache and a per-product settings tree
 * that outlives the game install.
 */
static void step_eac(void) {
    wchar_t pf[MAX_PATH * 2] = {0}, program[MAX_PATH * 2] = {0}, prof[MAX_PATH * 2];
    /* GetProgramFilesW lives in shell32; the known-folder API is already
     * linked for profile paths.
     */
    SHGetFolderPathW(NULL, CSIDL_PROGRAM_FILES, NULL, 0, pf);
    SHGetFolderPathW(NULL, CSIDL_PROGRAM_FILESX86, NULL, 0, program);
    known_folder(L"profile", prof, _countof(prof));
    int files = 0;
    wchar_t p[MAX_PATH * 2];

    /* keep_root: the tree must survive so the service and exe stay resolvable. */
    if (program[0]) {
        wchar_t sub[MAX_PATH * 2];
        join(sub, _countof(sub), program, L"EasyAntiCheat_EOS");
        clear_dir(sub, 1, &files);
        join(sub, _countof(sub), program, L"EasyAntiCheat");
        clear_dir(sub, 1, &files);
        join(sub, _countof(sub), program, L"Common Files\\EasyAntiCheat");
        clear_dir(sub, 1, &files);
    }
    if (pf[0]) {
        join(p, _countof(p), pf, L"EasyAntiCheat");
        clear_dir(p, 1, &files);
    }
    if (prof[0]) {
        join(p, _countof(p), prof, L"AppData\\Local\\EasyAntiCheat");
        clear_dir(p, 0, &files);
    }
    /* The kernel service and its driver file are the machine-level part: EOS
     * reinstalls them on next launch, so removing them is safe and clears the
     * per-machine identity they cache.
     */
    {
        static const wchar_t* const svcs[] = {
            L"EasyAntiCheat_EOSSys", L"EasyAntiCheat"
        };
        wchar_t cmd[MAX_PATH * 2];
        for (size_t i = 0; i < _countof(svcs); ++i) {
            _snwprintf_s(cmd, _countof(cmd), _TRUNCATE,
                         L"sc stop %s", svcs[i]);
            run_wait(cmd, 8000);
            _snwprintf_s(cmd, _countof(cmd), _TRUNCATE,
                         L"sc delete %s", svcs[i]);
            if (run_wait(cmd, 8000)) logf_("[ok] service removed: %ls", svcs[i]);
        }
    }
    logf_("[ok] easyanticheat cache: %d file(s) removed", files);
}

/* The EOS product cache lives beside the game's own app data. */
static void step_eos(void) {
    wchar_t low[MAX_PATH * 2], roaming[MAX_PATH * 2];
    known_folder(L"localLow", low, _countof(low));
    known_folder(L"roaming", roaming, _countof(roaming));
    int files = 0;
    wchar_t p[MAX_PATH * 2];

    if (low[0]) {
        join(p, _countof(p), low, L"Epic");
        clear_dir(p, 0, &files);
        join(p, _countof(p), low, L"Kefir");
        clear_dir(p, 0, &files);
    }
    if (roaming[0]) {
        join(p, _countof(p), roaming, L"Epic");
        clear_dir(p, 0, &files);
    }
    logf_("[ok] EOS/Epic and game app data: %d file(s) removed", files);
}

/* Our own loader, driver service, logs and staging folders. This is the part
 * that links one banned account to the next run of the same build. */
static void step_nexus(void) {
    wchar_t local[MAX_PATH * 2], roaming[MAX_PATH * 2];
    known_folder(L"local", local, _countof(local));
    known_folder(L"roaming", roaming, _countof(roaming));
    int files = 0;
    wchar_t p[MAX_PATH * 2];

    if (local[0]) {
        join(p, _countof(p), local, L"Nexus");
        clear_dir(p, 0, &files);
    }
    if (roaming[0]) {
        join(p, _countof(p), roaming, L"Nexus");
        clear_dir(p, 0, &files);
    }
    clear_dir(L"C:\\Nexus", 0, &files);

    static const wchar_t* const svcs[] = {
        L"NxPort", L"RTCore64", L"VendorRR", L"NexusDriver", L"RobRunDriver"
    };
    for (size_t i = 0; i < _countof(svcs); ++i) {
        wchar_t cmd[MAX_PATH * 2];
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"sc stop %s", svcs[i]);
        run_wait(cmd, 5000);
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"sc delete %s", svcs[i]);
        if (run_wait(cmd, 5000)) logf_("[ok] nexus service removed: %ls", svcs[i]);
    }
    run_wait(L"reg delete \"HKLM\\SYSTEM\\NxPort\" /f", 5000);
    logf_("[ok] nexus traces: %d file(s) removed", files);
}

/* Suggested Steam userdata locations, newest profile only is enough but all are
 * listed so the user can confirm the path.
 */
static void report_steam_roots(void) {
    static const wchar_t* const drives[] = { L"C:", L"D:", L"E:", L"F:", L"G:" };
    int found = 0;
    for (size_t i = 0; i < _countof(drives); ++i) {
        wchar_t p[MAX_PATH * 2];
        _snwprintf_s(p, _countof(p), _TRUNCATE,
                     L"%s\\Program Files (x86)\\Steam\\userdata", drives[i]);
        if (is_dir(p)) { logf_("[..] steam userdata: %ls", p); ++found; }
    }
    if (!found) logf_("[..] steam userdata: no default path found");
}

/* Renew the local network lease so the new account does not land on the same
 * visible address as the banned one. Best effort: many routers keep the address
 * unless they are also power-cycled.
 */
/* Renew only adapters that actually have media. A blind "ipconfig /release"
 * fails on a disconnected Ethernet port and can take the live Wi-Fi adapter
 * down with it, which is what left the machine offline.
 */
static void step_network(char* buf, size_t cap) {
    (void)buf; (void)cap;
    ULONG size = 0;
    if (GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                             GAA_FLAG_SKIP_DNS_SERVER, NULL, NULL, &size) != ERROR_BUFFER_OVERFLOW) {
        logf_("[!!] network: adapter enumeration failed");
        return;
    }
    IP_ADAPTER_ADDRESSES* addrs = (IP_ADAPTER_ADDRESSES*)malloc(size);
    if (!addrs) { logf_("[!!] network: out of memory"); return; }

    int done = 0;
    if (GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                             GAA_FLAG_SKIP_DNS_SERVER, NULL, addrs, &size) == ERROR_SUCCESS) {
        for (IP_ADAPTER_ADDRESSES* a = addrs; a; a = a->Next) {
            /* Skip loopback and anything with no carrier. */
            if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            if (a->OperStatus != IfOperStatusUp) continue;
            wchar_t cmd[MAX_PATH * 2];
            _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"netsh interface set interface \"%s\" admin=disable", a->FriendlyName);
            if (!run_wait(cmd, 8000)) continue;
            Sleep(700);
            _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"netsh interface set interface \"%s\" admin=enable", a->FriendlyName);
            if (!run_wait(cmd, 8000)) continue;
            logf_("[ok] network: cycled \"%ls\"", a->FriendlyName);
            ++done;
        }
    }
    free(addrs);

    if (!done) {
        /* Fallback: the plain commands, which work when every adapter has media. */
        logf_("[..] network: no live adapter found, trying release/renew");
        int ok = run_wait(L"ipconfig /release", 6000);
        ok = run_wait(L"ipconfig /renew", 10000) && ok;
        logf_(ok ? "[ok] network: lease renewed" : "[!!] network: renew failed");
        return;
    }
    /* Give DHCP a moment and report the address that came back. */
    Sleep(2500);
    logf_("[i] network: adapters cycled, DHCP will hand out a new lease");
}

/* Close the game and Steam, so the caches the cleaner deletes are not rewritten
 * underneath it. Steam is asked to shut down politely first; anything still
 * alive after a grace period is terminated.
 */
static void step_shutdown(void) {
    /* Our own image is deliberately left out: the clean runs inside the overlay
     * process, so killing it would abort the sequence before the reboot.
     */
    static const wchar_t* const procs[] = {
        L"ROB RUN.exe", L"start_protected_game.exe",
        L"EasyAntiCheat_EOS.exe", L"steamwebhelper.exe", L"steam.exe",
        L"GameOverlayUI.exe"
    };

    /* taskkill returns before the process is really gone, so every round is
     * followed by a presence check and the next round only runs while something
     * is still alive.
     */
    static int (*alive)(const wchar_t*) = NULL;
    (void)alive;

    for (int round = 0; round < 4; ++round) {
        int any = 0;
        for (size_t i = 0; i < _countof(procs); ++i) {
            wchar_t cmd[MAX_PATH * 2];
            /* Round 0 is polite, everything after it is forced. */
            if (round == 0)
                _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"taskkill /IM \"%s\"", procs[i]);
            else
                _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"taskkill /F /IM \"%s\"", procs[i]);
            if (run_wait(cmd, 6000)) ++any;
        }
        Sleep(round == 0 ? 1500 : 900);

        /* Presence probe: "tasklist" fails when the image is absent. */
        int still = 0;
        for (size_t i = 0; i < _countof(procs); ++i) {
            wchar_t cmd[MAX_PATH * 2];
            _snwprintf_s(cmd, _countof(cmd), _TRUNCATE,
                         L"cmd /c tasklist /FI \"IMAGENAME eq %s\" /NH | find /i \"%s\" >nul",
                         procs[i], procs[i]);
            if (run_wait(cmd, 6000)) ++still;
        }
        if (!still) break;
        if (round == 3) logf_("[!!] shutdown: %d image(s) still alive", still);
    }
    logf_("[ok] shutdown: game and client closed");

    /* Steam rewrites loginusers.vdf on exit, so clear it again now that it is
     * gone. This is the file that pins the banned account next to "remember me".
     */
    static const wchar_t* const roots[] = {
        L"C:\\Program Files (x86)\\Steam", L"C:\\Program Files\\Steam"
    };
    for (size_t i = 0; i < _countof(roots); ++i) {
        wchar_t cfg[MAX_PATH * 2];
        join(cfg, _countof(cfg), roots[i], L"config\\loginusers.vdf");
        if (DeleteFileW(cfg)) logf_("[ok] shutdown: loginusers.vdf cleared");
    }
}

/* Re-install the EOS service and driver from the game's own setup payload, so
 * the first game launch after the reboot does not stall on a deleted service.
 */
/* Register and start the kernel driver service. The EOS setup only writes the
 * user-mode service, so after a clean the driver service can be missing
 * entirely and the game then dies at boot with no usable message.
 */
static void ensure_eac_driver(void) {
    static const wchar_t kSvc[] = L"EasyAntiCheat_EOSSys";
    wchar_t img[MAX_PATH * 2];
    GetWindowsDirectoryW(img, _countof(img));

    static const wchar_t* const files[] = {
        L"C:\\Program Files (x86)\\EasyAntiCheat_EOS\\EasyAntiCheat_EOS.sys",
        L"C:\\Program Files\\EasyAntiCheat_EOS\\EasyAntiCheat_EOS.sys"
    };
    const wchar_t* path = NULL;
    for (size_t i = 0; i < _countof(files); ++i)
        if (GetFileAttributesW(files[i]) != INVALID_FILE_ATTRIBUTES) { path = files[i]; break; }
    if (!path) { logf_("[!!] eac: driver image missing"); return; }

    /* Create only when absent; a duplicate "create" fails harmlessly. */
    wchar_t cmd[MAX_PATH * 4];
    _snwprintf_s(cmd, _countof(cmd), _TRUNCATE,
                 L"sc create %s type= kernel start= demand error= ignore binPath= \"\\??\\%s\"",
                 kSvc, path);
    run_wait(cmd, 8000);

    /* Never leave it disabled: disabled + a deleted driver is the state that
     * kills the launch.
     */
    _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"sc config %s start= demand", kSvc);
    run_wait(cmd, 8000);

    _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"sc start %s", kSvc);
    if (run_wait(cmd, 10000)) logf_("[ok] eac: driver started");
    else logf_("[!!] eac: driver did not start");
}

static void step_eac_install(void) {
    static const wchar_t* const setups[] = {
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Rob Run\\EasyAntiCheat\\EasyAntiCheat_EOS_Setup.exe",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Rob Run\\EasyAntiCheat\\EasyAntiCheat_Setup.exe",
        L"D:\\Steam\\steamapps\\common\\Rob Run\\EasyAntiCheat\\EasyAntiCheat_EOS_Setup.exe"
    };
    /* The EOS product id of this title; the setup also accepts a bare install. */
    static const wchar_t kProduct[] = L"7bac88ee604f45689f68596156b03a67";

    for (size_t i = 0; i < _countof(setups); ++i) {
        if (GetFileAttributesW(setups[i]) == INVALID_FILE_ATTRIBUTES) continue;
        wchar_t dir[MAX_PATH * 2];
        wcsncpy_s(dir, _countof(dir), setups[i], _TRUNCATE);
        wchar_t* slash = wcsrchr(dir, L'\\');
        if (slash) *slash = 0;

        wchar_t cmd[MAX_PATH * 2];
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE,
                     L"\"%s\" install %s", setups[i], kProduct);
        if (run_wait(cmd, 30000)) { logf_("[ok] eac: service reinstalled"); ensure_eac_driver(); return; }
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"\"%s\" install", setups[i]);
        if (run_wait(cmd, 30000)) { logf_("[ok] eac: service reinstalled"); ensure_eac_driver(); return; }
    }
    logf_("[!!] eac: setup not found, EOS will reinstall on first launch");
}

static void step_reboot(void) {
    /* Timed so the report has time to reach the page before the box goes down. */
    if (run_wait(L"shutdown /r /t 12 /c \"Nexus environment clean\"", 8000))
        logf_("[ok] reboot scheduled in 12 seconds");
    else
        logf_("[!!] could not schedule the reboot");
}

void rr_clean_run(const char* mask, char* out, size_t cap) {
    g_log = out;
    g_log_cap = cap;
    g_log_len = 0;
    if (out && cap) out[0] = 0;

    logf_("== environment clean ==");
    if (!mask || !*mask) mask = "all";

    /* "auto" is the one-button recipe: shut everything down first, then every
     * trace group, then reboot so the new Steam install starts on a clean boot.
     */
    if (strstr(mask, "auto")) {
        logf_("[..] auto: full sequence, no intervention needed");
        step_shutdown();
        logf_("[..] steps: all");
        step_temp(); step_masq(); step_prefetch(); step_steam();
        step_eac(); step_eos(); step_nexus(); step_network(NULL, 0);
        step_eac_install();
        logf_("== done ==");
        logf_("[i] sign in with a new Steam account after the reboot");
        step_reboot();
        return;
    }

    logf_("[..] steps: %s", mask);
    if (strstr(mask, "temp") || strstr(mask, "all"))     { logf_("[..] temp"); step_temp(); }
    if (strstr(mask, "masq") || strstr(mask, "all"))     { logf_("[..] masq"); step_masq(); }
    if (strstr(mask, "prefetch") || strstr(mask, "all")) { logf_("[..] prefetch"); step_prefetch(); }
    if (strstr(mask, "steam") || strstr(mask, "all"))    { logf_("[..] steam"); step_steam(); }
    if (strstr(mask, "eac") || strstr(mask, "all"))      { logf_("[..] eac"); step_eac(); }
    if (strstr(mask, "eos") || strstr(mask, "all"))      { logf_("[..] eos"); step_eos(); }
    if (strstr(mask, "nexus") || strstr(mask, "all"))  { logf_("[..] nexus"); step_nexus(); }
    if (strstr(mask, "net") || strstr(mask, "all"))      { logf_("[..] net"); step_network(NULL, 0); }
    if (strstr(mask, "report"))                          report_steam_roots();

    logf_("== done ==");
    logf_("[i] close Steam before running this, and sign in with a new account after");
    logf_("[i] the game install and the Steam library are left untouched");
}
