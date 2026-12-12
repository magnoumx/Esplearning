/* rr_loader_utils.h - Loader utilities for auto-update and Windows compatibility
 *
 * Phase 4 implementation:
 *   1. Windows version detection and compatibility
 *   2. Auto-update checking and downloading
 *   3. Driver dependency detection
 *   4. System requirements verification
 *   5. Single binary deployment helpers
 *
 * Usage:
 *   if (!rr_loader_check_system()) { fail("System not supported"); }
 *   if (rr_loader_update_available(current_version)) { rr_loader_do_update(); }
 */
#ifndef RR_LOADER_UTILS_H
#define RR_LOADER_UTILS_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "winhttp.lib")

#ifdef __cplusplus
extern "C" {
#endif

/* Windows version info */
typedef struct {
    int major;          /* 10 for Win10/11 */
    int minor;          /* 0 */
    int build;          /* e.g., 22631 for Win11 23H2 */
    int is_win11;       /* 1 if build >= 22000 */
    int is_server;      /* 1 if Server edition */
} RR_WINDOWS_VERSION;

/* Get Windows version safely (works on Win10+) */
static int rr_loader_get_windows_version(RR_WINDOWS_VERSION* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    
    /* Use RtlGetVersion to bypass app compatibility shims */
    typedef LONG (WINAPI *RtlGetVersionPtr)(PRTL_OSVERSIONINFOW);
    
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return 0;
    
    RtlGetVersionPtr RtlGetVersion = 
        (RtlGetVersionPtr)GetProcAddress(ntdll, "RtlGetVersion");
    if (!RtlGetVersion) return 0;
    
    RTL_OSVERSIONINFOW osvi = { sizeof(osvi) };
    if (RtlGetVersion(&osvi) != 0) return 0;
    
    out->major = osvi.dwMajorVersion;
    out->minor = osvi.dwMinorVersion;
    out->build = osvi.dwBuildNumber;
    out->is_win11 = (out->build >= 22000);
    out->is_server = (osvi.wProductType != VER_NT_WORKSTATION);
    
    return 1;
}

/* Check if system meets minimum requirements */
static int rr_loader_check_system(char* error_out, size_t error_len) {
    RR_WINDOWS_VERSION ver;
    if (!rr_loader_get_windows_version(&ver)) {
        if (error_out) _snprintf_s(error_out, error_len, _TRUNCATE,
            "Failed to detect Windows version");
        return 0;
    }
    
    /* Require Windows 10 build 1903 (18362) or later */
    if (ver.major < 10 || (ver.major == 10 && ver.build < 18362)) {
        if (error_out) _snprintf_s(error_out, error_len, _TRUNCATE,
            "Windows 10 version 1903+ required (build 18362+). You have build %d.",
            ver.build);
        return 0;
    }
    
    /* Check for 64-bit */
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    if (si.wProcessorArchitecture != PROCESSOR_ARCHITECTURE_AMD64) {
        if (error_out) _snprintf_s(error_out, error_len, _TRUNCATE,
            "64-bit Windows required");
        return 0;
    }
    
    /* Check for admin rights */
    BOOL is_admin = FALSE;
    PSID admin_group = NULL;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID,
            DOMAIN_ALIAS_RID_ADMINS, 0,0,0,0,0,0, &admin_group)) {
        CheckTokenMembership(NULL, admin_group, &is_admin);
        FreeSid(admin_group);
    }
    
    if (!is_admin) {
        if (error_out) _snprintf_s(error_out, error_len, _TRUNCATE,
            "Administrator privileges required");
        return 0;
    }
    
    return 1;
}

/* Check if Secure Boot is enabled */
static int rr_loader_secure_boot_enabled(void) {
    HKEY hk = NULL;
    DWORD val = 0, sz = sizeof(val);
    
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State",
            0, KEY_READ, &hk) != ERROR_SUCCESS) {
        return 0;  /* Absent = likely legacy BIOS */
    }
    
    LONG r = RegQueryValueExW(hk, L"UEFISecureBootEnabled", NULL, NULL,
                               (LPBYTE)&val, &sz);
    RegCloseKey(hk);
    
    return (r == ERROR_SUCCESS && val != 0);
}

/* Check if HVCI (Memory Integrity) is enabled */
static int rr_loader_hvci_enabled(void) {
    HKEY hk = NULL;
    DWORD val = 0, sz = sizeof(val);
    
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity",
            0, KEY_READ, &hk) != ERROR_SUCCESS) {
        return 0;
    }
    
    LONG r = RegQueryValueExW(hk, L"Enabled", NULL, NULL, (LPBYTE)&val, &sz);
    RegCloseKey(hk);
    
    return (r == ERROR_SUCCESS && val != 0);
}

/* Check if test signing is enabled */
static int rr_loader_test_signing_enabled(void) {
    HKEY hk = NULL;
    DWORD val = 0, sz = sizeof(val);
    
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\CI",
            0, KEY_READ, &hk) != ERROR_SUCCESS) {
        return 0;
    }
    
    LONG r = RegQueryValueExW(hk, L"TestSigning", NULL, NULL, (LPBYTE)&val, &sz);
    RegCloseKey(hk);
    
    return (r == ERROR_SUCCESS && val != 0);
}

/* Check if vulnerable driver blocklist is enabled */
static int rr_loader_blocklist_enabled(void) {
    HKEY hk = NULL;
    DWORD val = 0, sz = sizeof(val);
    
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\CI\\Config",
            0, KEY_READ, &hk) != ERROR_SUCCESS) {
        return 1;  /* Default enabled if key missing */
    }
    
    LONG r = RegQueryValueExW(hk, L"VulnerableDriverBlocklistEnable", NULL, NULL,
                               (LPBYTE)&val, &sz);
    RegCloseKey(hk);
    
    if (r != ERROR_SUCCESS) return 1;  /* Default enabled */
    return (val != 0);
}

/* Get temp directory for extracted files */
static void rr_loader_get_temp_dir(wchar_t* out, size_t len) {
    wchar_t base[MAX_PATH];
    GetTempPathW(MAX_PATH, base);
    
    /* Create a unique subdirectory */
    LARGE_INTEGER qpc;
    QueryPerformanceCounter(&qpc);
    unsigned int hash = (unsigned int)(qpc.QuadPart ^ GetCurrentProcessId());
    
    _snwprintf_s(out, len, _TRUNCATE, L"%snx%08X", base, hash);
    CreateDirectoryW(out, NULL);
}

/* Extract embedded resource to file */
static int rr_loader_extract_resource(int resource_id, const wchar_t* output_path) {
    HRSRC hRes = FindResourceW(NULL, MAKEINTRESOURCEW(resource_id), RT_RCDATA);
    if (!hRes) return 0;
    
    HGLOBAL hMem = LoadResource(NULL, hRes);
    if (!hMem) return 0;
    
    DWORD size = SizeofResource(NULL, hRes);
    void* data = LockResource(hMem);
    if (!data || !size) return 0;
    
    HANDLE hf = CreateFileW(output_path, GENERIC_WRITE, 0, NULL,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    
    DWORD written;
    BOOL ok = WriteFile(hf, data, size, &written, NULL);
    CloseHandle(hf);
    
    return (ok && written == size);
}

/* Simple version comparison (returns 1 if v1 > v2, 0 if equal, -1 if v1 < v2) */
static int rr_loader_compare_version(const char* v1, const char* v2) {
    int major1 = 0, minor1 = 0, patch1 = 0;
    int major2 = 0, minor2 = 0, patch2 = 0;
    
    sscanf_s(v1, "%d.%d.%d", &major1, &minor1, &patch1);
    sscanf_s(v2, "%d.%d.%d", &major2, &minor2, &patch2);
    
    if (major1 != major2) return (major1 > major2) ? 1 : -1;
    if (minor1 != minor2) return (minor1 > minor2) ? 1 : -1;
    if (patch1 != patch2) return (patch1 > patch2) ? 1 : -1;
    return 0;
}

/* HTTP download helper */
static int rr_loader_download_file(const wchar_t* host, const wchar_t* path,
                                    void** data_out, size_t* size_out) {
    if (!data_out || !size_out) return 0;
    *data_out = NULL;
    *size_out = 0;
    
    HINTERNET hSession = WinHttpOpen(L"NexusLoader/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (!hSession) return 0;
    
    HINTERNET hConnect = WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path,
        NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    if (!WinHttpSendRequest(hRequest, NULL, 0, NULL, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest, NULL)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    /* Read response */
    size_t total = 0, capacity = 65536;
    char* buffer = (char*)malloc(capacity);
    if (!buffer) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    DWORD read;
    while (WinHttpReadData(hRequest, buffer + total, (DWORD)(capacity - total), &read) && read > 0) {
        total += read;
        if (total >= capacity - 1024) {
            capacity *= 2;
            char* newbuf = (char*)realloc(buffer, capacity);
            if (!newbuf) { free(buffer); buffer = NULL; break; }
            buffer = newbuf;
        }
    }
    
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    
    if (buffer && total > 0) {
        *data_out = buffer;
        *size_out = total;
        return 1;
    }
    
    free(buffer);
    return 0;
}

/* Get system requirements status as text */
static void rr_loader_requirements_text(char* out, size_t len) {
    RR_WINDOWS_VERSION ver;
    rr_loader_get_windows_version(&ver);
    
    _snprintf_s(out, len, _TRUNCATE,
        "Windows %s Build %d\n"
        "Secure Boot: %s\n"
        "HVCI: %s\n"
        "Test Signing: %s\n"
        "Driver Blocklist: %s",
        ver.is_win11 ? "11" : "10", ver.build,
        rr_loader_secure_boot_enabled() ? "ON" : "OFF",
        rr_loader_hvci_enabled() ? "ON (must disable)" : "OFF",
        rr_loader_test_signing_enabled() ? "ON" : "OFF",
        rr_loader_blocklist_enabled() ? "ON" : "OFF"
    );
}

#ifdef __cplusplus
}
#endif
#endif /* RR_LOADER_UTILS_H */
