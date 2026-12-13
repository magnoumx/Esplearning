/* rr_stealth.h - Stealth & anti-forensic module
 *
 * Phase 2 implementation:
 *   1. Random window class name per launch
 *   2. Random mutex/event names
 *   3. Self-delete after game exit
 *   4. Memory cleanup before exit
 *   5. Prefetch file cleanup
 *
 * Usage:
 *   // At startup:
 *   rr_stealth_init();
 *   WNDCLASS wc = { ... };
 *   wc.lpszClassName = rr_stealth_window_class();
 *
 *   // Before creating mutex:
 *   HANDLE mutex = CreateMutexW(NULL, FALSE, rr_stealth_mutex_name());
 *
 *   // At shutdown:
 *   rr_stealth_cleanup();
 *   rr_stealth_self_delete();  // Must be LAST - deletes the exe
 */
#ifndef RR_STEALTH_H
#define RR_STEALTH_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Internal state */
static wchar_t g_stealth_window_class[32] = L"";
static wchar_t g_stealth_mutex_name[64] = L"";
static wchar_t g_stealth_event_name[64] = L"";
static char g_stealth_exe_path[MAX_PATH] = "";
static int g_stealth_initialized = 0;

/* Generate random alphanumeric string */
static void rr_stealth_random_string(wchar_t* out, size_t len) {
    static const wchar_t charset[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    static int seeded = 0;
    
    if (!seeded) {
        LARGE_INTEGER qpc;
        QueryPerformanceCounter(&qpc);
        srand((unsigned)(qpc.QuadPart ^ GetCurrentProcessId() ^ GetTickCount()));
        seeded = 1;
    }
    
    for (size_t i = 0; i < len - 1; i++) {
        out[i] = charset[rand() % (sizeof(charset)/sizeof(wchar_t) - 1)];
    }
    out[len - 1] = L'\0';
}

/* Initialize stealth system - call once at startup */
static void rr_stealth_init(void) {
    if (g_stealth_initialized) return;
    
    /* Generate random window class name (looks like a system class) */
    wchar_t suffix[8];
    rr_stealth_random_string(suffix, 8);
    _snwprintf_s(g_stealth_window_class, 32, _TRUNCATE, L"ATL:%s", suffix);
    
    /* Generate random mutex name (looks like a Windows component) */
    wchar_t msuffix[12];
    rr_stealth_random_string(msuffix, 12);
    _snwprintf_s(g_stealth_mutex_name, 64, _TRUNCATE, L"Local\\SM0:%s", msuffix);
    
    /* Generate random event name */
    wchar_t esuffix[12];
    rr_stealth_random_string(esuffix, 12);
    _snwprintf_s(g_stealth_event_name, 64, _TRUNCATE, L"Local\\EV0:%s", esuffix);
    
    /* Save our exe path for self-delete */
    GetModuleFileNameA(NULL, g_stealth_exe_path, MAX_PATH);
    
    g_stealth_initialized = 1;
}

/* Get randomized window class name */
static const wchar_t* rr_stealth_window_class(void) {
    if (!g_stealth_initialized) rr_stealth_init();
    return g_stealth_window_class;
}

/* Get randomized mutex name */
static const wchar_t* rr_stealth_mutex_name(void) {
    if (!g_stealth_initialized) rr_stealth_init();
    return g_stealth_mutex_name;
}

/* Get randomized event name */
static const wchar_t* rr_stealth_event_name(void) {
    if (!g_stealth_initialized) rr_stealth_init();
    return g_stealth_event_name;
}

/* Zero sensitive memory regions before exit */
static void rr_stealth_cleanup(void) {
    /* Zero our window class and mutex names */
    SecureZeroMemory(g_stealth_window_class, sizeof(g_stealth_window_class));
    SecureZeroMemory(g_stealth_mutex_name, sizeof(g_stealth_mutex_name));
    SecureZeroMemory(g_stealth_event_name, sizeof(g_stealth_event_name));
}

/* Delete prefetch file for this executable */
static void rr_stealth_clean_prefetch(void) {
    char sysdir[MAX_PATH];
    UINT n = GetSystemDirectoryA(sysdir, MAX_PATH);
    if (!n || n >= MAX_PATH - 32) return;
    
    /* Get our exe name */
    char* exename = strrchr(g_stealth_exe_path, '\\');
    if (!exename) exename = g_stealth_exe_path;
    else exename++;
    
    /* Convert to uppercase for prefetch matching */
    char upper[MAX_PATH];
    size_t i;
    for (i = 0; exename[i] && i < MAX_PATH - 1; i++) {
        upper[i] = (char)toupper((unsigned char)exename[i]);
    }
    upper[i] = '\0';
    
    /* Prefetch files are in C:\Windows\Prefetch\EXENAME-HASH.pf */
    char prefetch_dir[MAX_PATH];
    _snprintf_s(prefetch_dir, sizeof(prefetch_dir), _TRUNCATE, 
                "%s\\..\\Prefetch", sysdir);
    
    WIN32_FIND_DATAA fd;
    char pattern[MAX_PATH];
    _snprintf_s(pattern, sizeof(pattern), _TRUNCATE, "%s\\%s-*.pf", prefetch_dir, upper);
    
    HANDLE hFind = FindFirstFileA(pattern, &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            char fullpath[MAX_PATH];
            _snprintf_s(fullpath, sizeof(fullpath), _TRUNCATE, 
                        "%s\\%s", prefetch_dir, fd.cFileName);
            DeleteFileA(fullpath);
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
}

/* Self-delete the executable after exit
 * Uses cmd.exe /C ping localhost -n 2 > nul & del "path"
 * The ping provides a delay while the process exits
 */
static void rr_stealth_self_delete(void) {
    if (!g_stealth_exe_path[0]) return;
    
    /* Clean prefetch first */
    rr_stealth_clean_prefetch();
    
    /* Build command: wait 2 seconds then delete */
    char cmd[MAX_PATH * 2];
    _snprintf_s(cmd, sizeof(cmd), _TRUNCATE,
        "/C ping localhost -n 3 > nul & del /f /q \"%s\"",
        g_stealth_exe_path);
    
    /* Get system directory for cmd.exe */
    char sysdir[MAX_PATH];
    GetSystemDirectoryA(sysdir, MAX_PATH);
    char cmdpath[MAX_PATH];
    _snprintf_s(cmdpath, sizeof(cmdpath), _TRUNCATE, "%s\\cmd.exe", sysdir);
    
    /* Start hidden cmd process */
    STARTUPINFOA si = { sizeof(si) };
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    
    PROCESS_INFORMATION pi = {0};
    CreateProcessA(cmdpath, cmd, NULL, NULL, FALSE, 
                   CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    
    if (pi.hProcess) CloseHandle(pi.hProcess);
    if (pi.hThread) CloseHandle(pi.hThread);
}

/* Delete a directory and all its contents */
static void rr_stealth_delete_directory(const wchar_t* path) {
    wchar_t pattern[MAX_PATH];
    _snwprintf_s(pattern, MAX_PATH, _TRUNCATE, L"%s\\*", path);
    
    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        
        wchar_t fullpath[MAX_PATH];
        _snwprintf_s(fullpath, MAX_PATH, _TRUNCATE, L"%s\\%s", path, fd.cFileName);
        
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            rr_stealth_delete_directory(fullpath);
        } else {
            SetFileAttributesW(fullpath, FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(fullpath);
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
    
    RemoveDirectoryW(path);
}

/* Clean common forensic traces */
static void rr_stealth_clean_traces(void) {
    wchar_t base[MAX_PATH];
    
    /* Clean our data directory */
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base))) {
        wchar_t path[MAX_PATH];
        
        /* Our hidden HWID file directory */
        _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\Microsoft\\DeviceSync", base);
        rr_stealth_delete_directory(path);
    }
    
    /* Clean prefetch */
    rr_stealth_clean_prefetch();
}

/* Generate a unique session ID for logging/tracking */
static void rr_stealth_session_id(char* out, size_t len) {
    if (len < 17) return;
    
    LARGE_INTEGER qpc;
    QueryPerformanceCounter(&qpc);
    unsigned int seed = (unsigned int)(qpc.QuadPart ^ GetCurrentProcessId());
    
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < 16 && i < len - 1; i++) {
        seed = seed * 1103515245 + 12345;
        out[i] = hex[(seed >> 16) & 0xF];
    }
    out[16] = '\0';
}

#ifdef __cplusplus
}
#endif
#endif /* RR_STEALTH_H */
