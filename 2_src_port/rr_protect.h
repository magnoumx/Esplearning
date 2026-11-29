/* rr_protect.h - Shared anti-tamper, anti-debug, and integrity module.
 *
 * Used by both RobRunPort.exe (rr_auth.c) and Nexus.exe (loader.cpp) so
 * security checks live in one audited, maintainable header instead of
 * duplicated ad-hoc snippets.
 *
 * Design principles:
 *   - Fail closed (downgrade session / refuse launch), never crash or BSOD.
 *   - Zero false positives on clean Windows systems.
 *   - Dynamic ntdll resolution so no extra import libraries are required.
 */
#ifndef RR_PROTECT_H
#define RR_PROTECT_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winnt.h>
#include <bcrypt.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef LONG (NTAPI *RR_NtQueryInformationProcessFn)(
    HANDLE ProcessHandle,
    ULONG  ProcessInformationClass,
    PVOID  ProcessInformation,
    ULONG  ProcessInformationLength,
    PULONG ReturnLength
);

typedef LONG (NTAPI *RR_NtSetInformationThreadFn)(
    HANDLE ThreadHandle,
    ULONG  ThreadInformationClass,
    PVOID  ThreadInformation,
    ULONG  ThreadInformationLength
);

/* Hide a security/auth worker thread from user-mode debuggers (ThreadHideFromDebugger = 0x11). */
static __inline void rr_protect_hide_thread(HANDLE hThread) {
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (!ntdll) return;
    RR_NtSetInformationThreadFn fn =
        (RR_NtSetInformationThreadFn)(void*)GetProcAddress(ntdll, "NtSetInformationThread");
    if (fn) fn(hThread ? hThread : GetCurrentThread(), 0x11u, NULL, 0);
}

/* Multi-layer user-mode debugger & hardware breakpoint detection.
 * Returns bitmask:
 *   0x01 = IsDebuggerPresent / PEB->BeingDebugged
 *   0x02 = CheckRemoteDebuggerPresent
 *   0x04 = PEB->NtGlobalFlag heap debug bits (0x70)
 *   0x08 = NtQueryInformationProcess ProcessDebugPort / ProcessDebugFlags
 *   0x10 = Hardware debug registers (Dr0-Dr3) set on current thread
 */
static __inline unsigned rr_protect_check_debugger(void) {
    unsigned flags = 0;

    if (IsDebuggerPresent()) flags |= 0x01u;

    /* Direct PEB reads (x64): BeingDebugged at +0x02, NtGlobalFlag at +0xBC. */
    __try {
        const BYTE* peb = (const BYTE*)__readgsqword(0x60);
        if (peb) {
            if (peb[0x02] != 0) flags |= 0x01u;
            DWORD ngf = *(const DWORD*)(peb + 0xBC);
            if ((ngf & 0x70u) == 0x70u) flags |= 0x04u;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    BOOL remote = FALSE;
    if (CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote) && remote)
        flags |= 0x02u;

    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (ntdll) {
        RR_NtQueryInformationProcessFn qip =
            (RR_NtQueryInformationProcessFn)(void*)GetProcAddress(ntdll, "NtQueryInformationProcess");
        if (qip) {
            ULONG_PTR dbg_port = 0;
            if (qip(GetCurrentProcess(), 7u /* ProcessDebugPort */, &dbg_port, sizeof(dbg_port), NULL) == 0 &&
                dbg_port != 0) {
                flags |= 0x08u;
            }
            ULONG no_dbg_inherit = 1;
            if (qip(GetCurrentProcess(), 0x1Fu /* ProcessDebugFlags */, &no_dbg_inherit, sizeof(no_dbg_inherit), NULL) == 0 &&
                no_dbg_inherit == 0) {
                flags |= 0x08u;
            }
        }
    }

    CONTEXT ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(GetCurrentThread(), &ctx)) {
        if (ctx.Dr0 || ctx.Dr1 || ctx.Dr2 || ctx.Dr3) flags |= 0x10u;
    }

    return flags;
}

/* Check for software INT3 (0xCC) breakpoints in the prologue of a critical function. */
/* Entry breakpoint check.
 *
 * Only the first bytes are inspected. A 16-byte window ran past the end of the
 * short getters it is pointed at (rr_auth_live, rr_auth_gain) and landed in the
 * compiler's 0xCC alignment padding, which flagged every build as tampered and
 * refused to sign in. Three bytes is the real entry patch window.
 */
static __inline int rr_protect_has_int3(const void* fn_ptr) {
    if (!fn_ptr) return 0;
    const BYTE* p = (const BYTE*)fn_ptr;
    __try {
        for (int i = 0; i < 3; ++i) {
            if (p[i] == 0xCCu) return 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 0;
}

/* Detect local hosts-file redirection of the auth domain (e.g. 127.0.0.1 tickets.thenexus.cc). */
static __inline int rr_protect_hosts_tampered(const char* domain) {
    if (!domain || !*domain) return 0;
    char sysdir[MAX_PATH];
    UINT n = GetSystemDirectoryA(sysdir, (UINT)sizeof(sysdir));
    if (!n || n >= sizeof(sysdir) - 32) return 0;
    char path[MAX_PATH];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\drivers\\etc\\hosts", sysdir);

    FILE* f = NULL;
    if (fopen_s(&f, path, "r") != 0 || !f) return 0;

    char line[512];
    size_t dlen = strlen(domain);
    int tampered = 0;
    while (fgets(line, sizeof(line), f)) {
        /* Strip comments starting at '#' */
        char* hash = strchr(line, '#');
        if (hash) *hash = 0;
        /* Case-insensitive substring scan on active lines */
        for (char* p = line; *p; ++p) {
            if (_strnicmp(p, domain, dlen) == 0) {
                char prev = (p == line) ? ' ' : p[-1];
                char next = p[dlen];
                if ((prev == ' ' || prev == '\t') &&
                    (next == 0 || next == ' ' || next == '\t' || next == '\r' || next == '\n')) {
                    tampered = 1;
                    break;
                }
            }
        }
        if (tampered) break;
    }
    fclose(f);
    return tampered;
}

/* Compute the 32-byte .text section integrity digest (matches stamp_hash.ps1). */
static __inline int rr_protect_hash_text(unsigned char out[32]) {
    HMODULE mod = GetModuleHandleA(NULL);
    if (!mod || !out) return 0;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)mod;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)((const BYTE*)mod + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (sec[i].Characteristics & IMAGE_SCN_CNT_CODE) {
            const BYTE* p = (const BYTE*)mod + sec[i].VirtualAddress;
            DWORD len = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            if (!len) return 0;
            unsigned __int64 h1 = 0xCBF29CE484222325ull;
            unsigned __int64 h2 = 0x9E3779B97F4A7C15ull;
            for (DWORD k = 0; k < len; k += 8) {
                unsigned __int64 v = 0;
                memcpy(&v, p + k, (len - k) >= 8 ? 8 : (len - k));
                h1 = (h1 ^ v) * 0x100000001B3ull;
                h2 = (h2 + v) * 0x9E3779B97F4A7C15ull;
            }
            memcpy(out, &h1, 8);
            memcpy(out + 8, &h2, 8);
            h1 ^= len;
            h2 += len;
            memcpy(out + 16, &h1, 8);
            memcpy(out + 24, &h2, 8);
            return 1;
        }
    }
    return 0;
}

/* Cryptographic random bytes via Windows CNG (BCryptGenRandom), with fallback. */
static __inline void rr_protect_random(void* buf, size_t len) {
    if (!buf || !len) return;
    if (BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0)
        return;
    /* Fallback if CNG RNG unavailable */
    unsigned __int64 s = (unsigned __int64)GetTickCount64() ^ ((unsigned __int64)GetCurrentProcessId() << 32);
    BYTE* b = (BYTE*)buf;
    for (size_t i = 0; i < len; ++i) {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        b[i] = (BYTE)(s >> 56);
    }
}

#ifdef __cplusplus
}
#endif
#endif /* RR_PROTECT_H */
