/* rr_paths.c - data directory resolution. See rr_paths.h. */
#include <windows.h>
#include <sddl.h>
#include <aclapi.h>
#include <stdio.h>
#include "rr_paths.h"

/* Logs are append-only and unbounded: a long session wrote several megabytes of
 * key tracing. Rotate once past the cap so the file stays readable and the
 * directory cannot grow without limit.
 */
#define RR_LOG_MAX_BYTES (512u * 1024u)

static void rotate_log(const char* path) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) return;
    ULARGE_INTEGER size;
    size.LowPart = fad.nFileSizeLow;
    size.HighPart = fad.nFileSizeHigh;
    if (size.QuadPart < RR_LOG_MAX_BYTES) return;
    char old[MAX_PATH];
    _snprintf_s(old, sizeof old, _TRUNCATE, "%s.1", path);
    DeleteFileA(old);
    MoveFileA(path, old);
}

/* Explicit DACL for the shared data directory: Administrators and SYSTEM
 * full, Users read+execute only. Without this the directory inherits C:\'s
 * ACL (BUILTIN\Users:RX, Authenticated Users:Modify on this host), so any
 * local user could rewrite swap.bat / install_attempts.txt / key.dpapi that
 * the elevated loader later consumes (I-031/AUD-05). */
static const wchar_t* kDataDirSddl =
    L"D:P(A;OICI;GA;;;BA)(A;OICI;GA;;;SY)(A;OICI;GR;;;BU)";

static int apply_dir_acl(const char* path) {
    PSECURITY_DESCRIPTOR sd = NULL;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            kDataDirSddl, SDDL_REVISION_1, &sd, NULL))
        return 0;
    PACL dacl = NULL;
    BOOL present = FALSE, defaulted = FALSE;
    int ok = GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) &&
             present && dacl &&
             SetNamedSecurityInfoA((LPSTR)path, SE_FILE_OBJECT,
                                   DACL_SECURITY_INFORMATION |
                                   PROTECTED_DACL_SECURITY_INFORMATION,
                                   NULL, NULL, dacl, NULL);
    LocalFree(sd);
    return ok ? 1 : 0;
}

static int ensure_dir(const char* path) {
    DWORD attr = GetFileAttributesA(path);
    if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            kDataDirSddl, SDDL_REVISION_1, &sa.lpSecurityDescriptor, NULL))
        return 0;
    int created = CreateDirectoryA(path, &sa) != 0;
    LocalFree(sa.lpSecurityDescriptor);
    return created;
}

static void exe_dir(char* out, size_t n) {
    DWORD len = GetModuleFileNameA(NULL, out, (DWORD)n);
    if (!len || len >= n) { out[0] = 0; return; }
    for (DWORD i = len; i > 0; --i) {
        if (out[i - 1] == '\\' || out[i - 1] == '/') { out[i - 1] = 0; return; }
    }
    out[0] = 0;
}

int rr_home_dir(char* out, size_t n) {
    if (!out || n < 8) return 0;
    /* Preferred: a real folder on the system drive, so the key and the settings
     * survive the temp folder the overlay itself runs from. Created with (or,
     * on upgrade, re-ACLed to) the restrictive DACL above; if the ACL cannot
     * be enforced the fixed dir is rejected rather than left user-writable
     * while the elevated loader consumes files from it (I-031/AUD-05).
     */
    const char* fixed = "C:\\Nexus";
    if (ensure_dir(fixed) && apply_dir_acl(fixed)) {
        strncpy_s(out, n, fixed, _TRUNCATE);
        return 1;
    }
    char base[MAX_PATH];
    DWORD got = GetEnvironmentVariableA("LOCALAPPDATA", base, (DWORD)sizeof base);
    if (!got || got >= sizeof base) return 0;
    _snprintf_s(out, n, _TRUNCATE, "%s\\Nexus", base);
    return ensure_dir(out) ? 1 : 0;
}

void rr_data_path(const char* leaf, char* out, size_t n) {
    char home[MAX_PATH];
    if (rr_home_dir(home, sizeof home)) {
        _snprintf_s(out, n, _TRUNCATE, "%s\\%s", home, leaf);
        return;
    }
    char dir[MAX_PATH];
    exe_dir(dir, sizeof dir);
    _snprintf_s(out, n, _TRUNCATE, "%s\\%s", dir, leaf);
}

void rr_log_path(const char* leaf, char* out, size_t n) {
    static char rotated[MAX_PATH];
    char home[MAX_PATH];
    if (rr_home_dir(home, sizeof home)) {
        char logs[MAX_PATH];
        _snprintf_s(logs, sizeof logs, _TRUNCATE, "%s\\logs", home);
        if (ensure_dir(logs)) {
            _snprintf_s(out, n, _TRUNCATE, "%s\\%s", logs, leaf);
            /* Size check at most every five seconds: the log call sites are hot
             * (every key event), and a stat per line is waste.
             */
            static DWORD last_check;
            DWORD now = GetTickCount();
            if (!rotated[0] || strcmp(rotated, out) != 0) {
                _snprintf_s(rotated, sizeof rotated, _TRUNCATE, "%s", out);
                last_check = 0;
            }
            if (now - last_check > 5000) { last_check = now; rotate_log(out); }
            return;
        }
    }
    char dir[MAX_PATH];
    exe_dir(dir, sizeof dir);
    _snprintf_s(out, n, _TRUNCATE, "%s\\%s", dir, leaf);
}
