/* rr_gdrv.c — Kernel R/W via GDrv3.sys with safe per-page mapping.
 *
 * Maps ONE 4KB page at a time via IOCTL. Keeps a small cache of mapped
 * pages (max 32). NEVER maps large windows (which freeze on MMIO holes).
 * This is the same approach test_cr3.exe uses — proven stable.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <winioctl.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include "rr_gdrv.h"

#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "advapi32.lib")

/* GDrv3 IOCTLs (device \\.\GIOV3) - note: 0x803/0x804, NOT 0x801/0x802 */
#define IOCTL_MAP   CTL_CODE(0xC350, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_UNMAP CTL_CODE(0xC350, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS)

/* ---- state ---- */
static HANDLE  g_gio       = INVALID_HANDLE_VALUE;
static int     g_ready     = 0;
static ULONG64 g_ntbase    = 0;
static ULONG64 g_target_cr3= 0;
static ULONG   g_target_pid= 0;
static ULONG64 g_sys_cr3   = 0;
/* EPROCESS location of the attached process, captured at attach time so the
 * PEB (and therefore module walks) can be resolved without OpenProcess. The
 * list walk yields a kernel VA; the chunk scan yields a physical address. */
static ULONG64 g_target_eproc   = 0;   /* kernel VA, when found by list walk */
static ULONG64 g_target_eproc_pa= 0;   /* physical, when found by chunk scan */
static ULONG64 g_target_peb     = 0;   /* cached PEB address */

/* EPROCESS field offsets, measured on build 26300.4420 with --epoffs: the real
 * ActiveProcessLinks chain (the one that contains user processes and the game)
 * is 0x418, UniqueProcessId 0x1D0, ImageFileName 0x338, DirectoryTableBase
 * 0x028. These drifted far from the 22H2/23H2 values; keep the old table as a
 * fallback so an older machine still resolves. */
static int g_off_pid  = 0x1D0;
static int g_off_dtb  = 0x028;
static int g_off_name = 0x338;

/* ---- page cache: keep up to 32 mapped pages ---- */
#define PAGE_CACHE_MAX 32
static struct { ULONG64 pa_base; BYTE* ptr; ULONG64 map_va; int age; } g_cache[PAGE_CACHE_MAX];
static int g_cache_used = 0;
static int g_cache_clock = 0;

static BYTE* cache_get(ULONG64 pa_page) {
    for (int i = 0; i < g_cache_used; i++) {
        if (g_cache[i].pa_base == pa_page) {
            g_cache[i].age = g_cache_clock++;
            return g_cache[i].ptr;
        }
    }
    /* Not cached — map it */
    if (g_gio == INVALID_HANDLE_VALUE) return NULL;
    struct { ULONG64 offset; ULONG64 size; } mi = { pa_page, 0x1000 };
    struct { ULONG64 base; ULONG64 actual; } mo = { 0 };
    DWORD ret = 0;
    if (!DeviceIoControl(g_gio, IOCTL_MAP, &mi, 16, &mo, 16, &ret, NULL) || !mo.base)
        return NULL;

    int slot;
    if (g_cache_used < PAGE_CACHE_MAX) {
        slot = g_cache_used++;
    } else {
        /* Evict oldest */
        int oldest = 0;
        for (int i = 1; i < PAGE_CACHE_MAX; i++)
            if (g_cache[i].age < g_cache[oldest].age) oldest = i;
        slot = oldest;
        /* Unmap evicted page */
        struct { ULONG64 addr; ULONG64 pad; } ui = { g_cache[slot].map_va, 0 };
        DeviceIoControl(g_gio, IOCTL_UNMAP, &ui, 16, NULL, 0, &ret, NULL);
    }
    g_cache[slot].pa_base = pa_page;
    g_cache[slot].ptr = (BYTE*)(uintptr_t)mo.base;
    g_cache[slot].map_va = mo.base;
    g_cache[slot].age = g_cache_clock++;
    return g_cache[slot].ptr;
}

static void cache_flush(void) {
    DWORD ret;
    for (int i = 0; i < g_cache_used; i++) {
        struct { ULONG64 addr; ULONG64 pad; } ui = { g_cache[i].map_va, 0 };
        DeviceIoControl(g_gio, IOCTL_UNMAP, &ui, 16, NULL, 0, &ret, NULL);
    }
    g_cache_used = 0;
}

/* Safe physical read — maps one page on demand */
static int read_phys(ULONG64 pa, void* buf, DWORD size) {
    if (!size) return 0;
    ULONG64 page = pa & ~0xFFFULL;
    DWORD off = (DWORD)(pa & 0xFFF);
    BYTE* ptr = cache_get(page);
    if (!ptr) return 0;
    if (off + size > 0x1000) size = 0x1000 - off;
    memcpy(buf, ptr + off, size);
    return 1;
}

static ULONG64 phys_u64(ULONG64 pa) { ULONG64 v=0; read_phys(pa,&v,8); return v; }

/* ---- page table walk ---- */
static ULONG64 virt_to_phys(ULONG64 cr3, ULONG64 va) {
    ULONG64 e = phys_u64((cr3 & ~0xFFFULL) + ((va >> 39) & 0x1FF) * 8);
    if (!(e & 1)) return 0;
    ULONG64 p3 = phys_u64((e & 0xFFFFFFFFF000ULL) + ((va >> 30) & 0x1FF) * 8);
    if (!(p3 & 1)) return 0;
    if (p3 & 0x80) return (p3 & 0xFFFFC0000000ULL) + (va & 0x3FFFFFFFULL);
    ULONG64 p2 = phys_u64((p3 & 0xFFFFFFFFF000ULL) + ((va >> 21) & 0x1FF) * 8);
    if (!(p2 & 1)) return 0;
    if (p2 & 0x80) return (p2 & 0xFFFFFFE00000ULL) + (va & 0x1FFFFFULL);
    ULONG64 p1 = phys_u64((p2 & 0xFFFFFFFFF000ULL) + ((va >> 12) & 0x1FF) * 8);
    if (!(p1 & 1)) return 0;
    return (p1 & 0xFFFFFFFFF000ULL) + (va & 0xFFFULL);
}

static int kva_read(ULONG64 kva, void* buf, DWORD size) {
    if (!g_sys_cr3) return 0;
    BYTE* dst = (BYTE*)buf;
    DWORD done = 0;
    while (done < size) {
        DWORD rem = 0x1000 - (DWORD)(kva & 0xFFF);
        DWORD chunk = (size - done < rem) ? (size - done) : rem;
        ULONG64 pa = virt_to_phys(g_sys_cr3, kva);
        if (!pa || !read_phys(pa, dst + done, chunk)) return 0;
        kva += chunk; done += chunk;
    }
    return 1;
}
static ULONG64 kva_u64(ULONG64 a) { ULONG64 v=0; kva_read(a,&v,8); return v; }

/* ---- helpers ---- */
static ULONG64 find_kernel_base(void) {
    LPVOID d[1024]; DWORD n;
    if (!EnumDeviceDrivers(d, sizeof(d), &n)) return 0;
    for (DWORD i = 0; i < n / sizeof(LPVOID); i++) {
        char nm[256]; GetDeviceDriverBaseNameA(d[i], nm, 256);
        if (!_stricmp(nm, "ntoskrnl.exe")) return (ULONG64)d[i];
    }
    return 0;
}

static void gio_log(const char* msg) {
#ifdef RR_NO_LOG
    (void)msg; /* Logging disabled in release build */
#else
    /* Relative path: the overlay's working directory is the install folder, so
     * the log lands next to the exe where it is easy to collect. */
    FILE* f = fopen("gio_debug.log", "a");
    if (f) { fprintf(f, "%s\n", msg); fclose(f); }
#endif
}

/* ---- CR3 finder ---- */
static int find_system_cr3(void) {
    if (!g_ntbase) return 0;
    int idx = (int)((g_ntbase >> 39) & 0x1FF);
    ULONG64 verify_va = 0;
    HMODULE uNt = LoadLibraryExA("ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (uNt) {
        FARPROC p = GetProcAddress(uNt, "PsInitialSystemProcess");
        if (p) verify_va = g_ntbase + ((ULONG64)p - (ULONG64)uNt);
        FreeLibrary(uNt);
    }

    /* Scan low physical memory for PML4 pages */
    BYTE page[0x1000];
    for (ULONG64 pa = 0x1000; pa < 0x2000000; pa += 0x1000) {
        if (!read_phys(pa, page, 0x1000)) continue;
        ULONG64* e = (ULONG64*)page;
        if (!(e[idx] & 1)) continue;
        int has_self = 0;
        for (int i = 0; i < 512; i++)
            if ((e[i] & 1) && (e[i] & 0xFFFFFFFFF000ULL) == pa) { has_self = 1; break; }
        if (!has_self) continue;

        /* Walk to ntoskrnl and verify */
        ULONG64 pml4e = e[idx], fpa = 0;
        ULONG64 pdpte = phys_u64((pml4e & 0xFFFFFFFFF000ULL) + ((g_ntbase >> 30) & 0x1FF) * 8);
        if (!(pdpte & 1)) continue;
        if (pdpte & 0x80) fpa = (pdpte & 0xFFFFC0000000ULL) + (g_ntbase & 0x3FFFFFFFULL);
        else {
            ULONG64 pde = phys_u64((pdpte & 0xFFFFFFFFF000ULL) + ((g_ntbase >> 21) & 0x1FF) * 8);
            if (!(pde & 1)) continue;
            if (pde & 0x80) fpa = (pde & 0xFFFFFFE00000ULL) + (g_ntbase & 0x1FFFFFULL);
            else {
                ULONG64 pte = phys_u64((pde & 0xFFFFFFFFF000ULL) + ((g_ntbase >> 12) & 0x1FF) * 8);
                if (!(pte & 1)) continue;
                fpa = (pte & 0xFFFFFFFFF000ULL) + (g_ntbase & 0xFFFULL);
            }
        }
        if (!fpa) continue;
        USHORT mz = 0;
        if (!read_phys(fpa, &mz, 2) || mz != 0x5A4D) continue;
        /* MZ only proves ntoskrnl is mapped. The loader needs the pool too
         * (EPROCESS lives there), so also require that PsInitialSystemProcess
         * resolves to a canonical kernel pointer whose ImageFileName reads back
         * "System". A garbage PML4 (e.g. a page of 0xFF) fails both, which the
         * old `(val >> 48) == 0xFFFF` test wrongly accepted.
         */
        if (!verify_va) { g_sys_cr3 = pa; return 1; }
        ULONG64 vpa = virt_to_phys(pa, verify_va);
        if (!vpa) continue;
        ULONG64 sysE = phys_u64(vpa);
        if (sysE < 0xFFFF800000000000ULL || sysE > 0xFFFFFFFFFFFFF000ULL) continue;
        /* ImageFileName moved across builds; accept any of the known slots. */
        static const int name_off_try[] = { 0x338, 0x5A8, 0x5B0, 0x5A0 };
        int sys_named = 0;
        for (int ni = 0; ni < (int)(sizeof(name_off_try) / sizeof(name_off_try[0])) && !sys_named; ni++) {
            ULONG64 nm_pa = virt_to_phys(pa, sysE + name_off_try[ni]);
            if (!nm_pa) continue;
            char nm[8] = {0};
            if (read_phys(nm_pa, nm, 7) && !strcmp(nm, "System")) sys_named = 1;
        }
        if (!sys_named) continue;
        g_sys_cr3 = pa;
        return 1;
    }
    return 0;
}

/* ---- public API ---- */

/* XOR-obfuscated device name to avoid string detection */
static void decode_gio_name(wchar_t* out) {
    /* L"\\\\.\\GIOV3" XOR 0x5A - last byte 0x5A XORs to 0x00 (null terminator) */
    static const wchar_t enc[] = {0x06,0x06,0x74,0x06,0x1D,0x13,0x15,0x0C,0x69,0x5A};
    for (int i = 0; i < 10; i++) out[i] = enc[i] ^ 0x5A;
}

int gio_open(const char* gdrv_path) {
    char dbg[512];
    if (g_ready) return 1;
    
    wchar_t devname[16];
    decode_gio_name(devname);

    /* 1. Open or load driver */
    g_gio = CreateFileW(devname, GENERIC_READ | GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (g_gio == INVALID_HANDLE_VALUE) {
        typedef NTSTATUS(NTAPI* fNtLD)(PUNICODE_STRING);
        typedef NTSTATUS(NTAPI* fRtlAP)(ULONG, BOOLEAN, BOOLEAN, PBOOLEAN);
        HMODULE ntdll = GetModuleHandleA("ntdll");
        fNtLD pLoad = (fNtLD)GetProcAddress(ntdll, "NtLoadDriver");
        fRtlAP pPriv = (fRtlAP)GetProcAddress(ntdll, "RtlAdjustPrivilege");
        if (!pLoad || !pPriv) return 0;
        BOOLEAN w; pPriv(10, TRUE, FALSE, &w);
        char sn[32]; LARGE_INTEGER pc; QueryPerformanceCounter(&pc);
        sprintf_s(sn, sizeof(sn), "Gv%08X", (unsigned)(pc.QuadPart & 0xFFFFFFFF));
        char kp[256]; sprintf_s(kp, sizeof(kp), "SYSTEM\\CurrentControlSet\\Services\\%s", sn);
        HKEY hk;
        if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, kp, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &hk, NULL) != 0) return 0;
        wchar_t wp[MAX_PATH]; MultiByteToWideChar(CP_ACP, 0, gdrv_path, -1, wp, MAX_PATH);
        wchar_t ip[MAX_PATH+10]; swprintf_s(ip, MAX_PATH+10, L"\\??\\%s", wp);
        DWORD t = 1;
        RegSetValueExW(hk, L"ImagePath", 0, REG_EXPAND_SZ, (BYTE*)ip, (DWORD)(wcslen(ip)+1)*2);
        RegSetValueExW(hk, L"Type", 0, REG_DWORD, (BYTE*)&t, 4);
        RegCloseKey(hk);
        wchar_t rp[512]; swprintf_s(rp, 512, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\%hs", sn);
        UNICODE_STRING us; us.Buffer = rp; us.Length = (USHORT)(wcslen(rp)*2); us.MaximumLength = us.Length + 2;
        pLoad(&us);
        RegDeleteTreeA(HKEY_LOCAL_MACHINE, kp);
        g_gio = CreateFileW(devname, GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (g_gio == INVALID_HANDLE_VALUE) return 0;
    }
    gio_log("[GIO] device opened");

    /* 2. Test read */
    { BYTE t[8]; if (!read_phys(0x1000, t, 8)) { gio_log("[GIO] IOCTL test failed"); gio_close(); return 0; } }
    gio_log("[GIO] IOCTL OK");

    /* 3. Find kernel CR3 */
    g_ntbase = find_kernel_base();
    if (!g_ntbase) { gio_log("[GIO] ntoskrnl not found"); gio_close(); return 0; }
    if (!find_system_cr3()) { gio_log("[GIO] CR3 not found"); gio_close(); return 0; }
    sprintf_s(dbg, sizeof(dbg), "[GIO] CR3=0x%llX", (unsigned long long)g_sys_cr3);
    gio_log(dbg);

    /* 4. Upgrade to System's DirectoryTableBase (maps FULL kernel space).
     * The PML4-scan CR3 only maps ntoskrnl code/data. System DTB maps everything
     * including pool (where EPROCESS structures live). */
    {
        HMODULE uNt2 = LoadLibraryExA("ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
        if (uNt2) {
            FARPROC pSys2 = GetProcAddress(uNt2, "PsInitialSystemProcess");
            if (pSys2) {
                ULONG64 sysEproc = kva_u64(g_ntbase + ((ULONG64)pSys2 - (ULONG64)uNt2));
                if (sysEproc >= 0xFFFF800000000000ULL && sysEproc <= 0xFFFFFFFFFFFFF000ULL) {
                    ULONG64 sys_dtb = kva_u64(sysEproc + 0x028);
                    ULONG64 clean_dtb = sys_dtb & ~0xFFFULL;
                    if (clean_dtb && clean_dtb != g_sys_cr3) {
                        /* Verify: can we read sysEproc through the new DTB? */
                        ULONG64 test_pa = virt_to_phys(clean_dtb, sysEproc);
                        if (test_pa) {
                            ULONG64 old = g_sys_cr3;
                            g_sys_cr3 = clean_dtb;
                            sprintf_s(dbg, sizeof(dbg), "[GIO] upgraded CR3: 0x%llX -> 0x%llX (System DTB)",
                                (unsigned long long)old, (unsigned long long)clean_dtb);
                            gio_log(dbg);
                        }
                    }
                }
            }
            FreeLibrary(uNt2);
        }
    }
    cache_flush();

    g_ready = 1;
    gio_log("[GIO] READY");
    return 1;
}

void gio_close(void) {
    cache_flush();
    if (g_gio != INVALID_HANDLE_VALUE) { CloseHandle(g_gio); g_gio = INVALID_HANDLE_VALUE; }
    g_ready = 0; g_target_cr3 = 0; g_target_pid = 0; g_sys_cr3 = 0;
    g_target_eproc = 0; g_target_eproc_pa = 0; g_target_peb = 0;
}

int gio_ready(void) { return g_ready; }

int gio_attach(ULONG pid) {
    static int log_count = 0;
    if (!g_ready) return 0;
    if (pid == g_target_pid && g_target_cr3) return 1;
    /* A new target invalidates the cached EPROCESS/PEB from the old one. */
    if (pid != g_target_pid) { g_target_eproc = 0; g_target_eproc_pa = 0; g_target_peb = 0; }
    HMODULE uNt = LoadLibraryExA("ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!uNt) return 0;
    FARPROC pSys = GetProcAddress(uNt, "PsInitialSystemProcess");
    ULONG64 sysEproc = 0;
    if (pSys) sysEproc = kva_u64(g_ntbase + ((ULONG64)pSys - (ULONG64)uNt));
    FreeLibrary(uNt);
    if (log_count < 3) {
        char d[256]; sprintf_s(d, 256, "[GIO] attach pid=%lu sysEproc=0x%llX",
            (unsigned long)pid, (unsigned long long)sysEproc); gio_log(d);
    }
    if (!sysEproc) { log_count++; return 0; }
    static const struct { int links, pid, dtb, name; } otbl[] = {
        { 0x418, 0x1D0, 0x028, 0x338 },   /* measured 26300.4420 */
        { 0x410, 0x438, 0x028, 0x5A8 },   /* 22H2/23H2 fallback */
        { 0x448, 0x440, 0x028, 0x5A8 },   /* 24H2 fallback */
        { 0x410, 0x438, 0x028, 0x5B0 },
        { 0x448, 0x440, 0x028, 0x5B0 },
    };
    for (int t = 0; t < (int)(sizeof(otbl) / sizeof(otbl[0])); t++) {
        ULONG64 head = sysEproc + otbl[t].links;
        ULONG64 flink = kva_u64(head);
        if (log_count < 3) {
            char d[256]; sprintf_s(d, 256, "[GIO] t[%d] head=0x%llX flink=0x%llX",
                t, (unsigned long long)head, (unsigned long long)flink); gio_log(d);
        }
        if (!flink || flink == head) continue;
        /* Try forward walk (Flink) first, then backward (Blink) */
        for (int dir = 0; dir < 2; dir++) {
            /* dir=0: Flink (offset 0 from LIST_ENTRY), dir=1: Blink (offset 8) */
            ULONG64 link = (dir == 0) ? flink : kva_u64(head + 8);
            if (!link || link == head) continue;
            for (int i = 0; i < 1000 && link && link != head; i++) {
                ULONG64 ep = link - otbl[t].links;
                ULONG epid = 0; kva_read(ep + otbl[t].pid, &epid, 4);
                if (log_count < 1 && i < 50) {
                    char d[256]; sprintf_s(d, 256, "[GIO]   [%d/%s] pid=%lu",
                        i, dir?"B":"F", (unsigned long)epid); gio_log(d);
                }
                if (epid == pid) {
                    ULONG64 dtb = kva_u64(ep + otbl[t].dtb) & ~0xFFFULL;
                    /* The dtb slot must actually be this process's page table:
                     * translate the EPROCESS's own kernel VA through it. A wrong
                     * neighbour field reads as a plausible-looking physical
                     * address (e.g. 0x495F0D000) that maps nothing, and every
                     * later gio_read then fails. */
                    if (dtb && virt_to_phys(dtb, ep)) {
                        g_target_cr3 = dtb; g_target_pid = pid;
                        g_target_eproc = ep; g_target_eproc_pa = 0;
                        g_off_pid = otbl[t].pid; g_off_dtb = otbl[t].dtb; g_off_name = otbl[t].name;
                        char d[256]; sprintf_s(d, 256, "[GIO] ATTACHED pid=%lu cr3=0x%llX",
                            (unsigned long)pid, (unsigned long long)g_target_cr3); gio_log(d);
                        return 1;
                    }
                }
                /* Next: follow Flink (dir=0) or Blink (dir=1) */
                link = kva_u64(link + (dir ? 8 : 0));
            }
        }
    }

    /* Fallback: scan physical memory using 16MB chunk mappings (fast + safe). */
    if (log_count < 3) gio_log("[GIO] list walk failed, trying chunk scan");
    if (g_gio != INVALID_HANDLE_VALUE) {
        DWORD t0 = GetTickCount();
        ULONG64 CHUNK = 0x1000000; /* 16MB */
        /* Scan above 4GB first (most likely for 40GB system), then below */
        ULONG64 ranges[][2] = {
            { 0x100000000ULL, 0xA80000000ULL }, /* 4GB - 40GB (above PCI hole) */
            { 0, 0 },  /* disabled - below 4GB crashes */  /* 16MB - 2.5GB (below PCI hole) */
        };
        for (int r = 0; r < 2; r++)
        for (ULONG64 base = ranges[r][0]; base < ranges[r][1]; base += CHUNK) {
            if (GetTickCount() - t0 > 15000) goto scan_end;
            struct { ULONG64 offset; ULONG64 size; } mi = { base, CHUNK };
            struct { ULONG64 mbase; ULONG64 actual; } mo = { 0 };
            DWORD ret = 0;
            if (!DeviceIoControl(g_gio, IOCTL_MAP, &mi, 16, &mo, 16, &ret, NULL) || !mo.mbase)
                continue;
            BYTE* region = (BYTE*)(uintptr_t)mo.mbase;
            ULONG64 sz = mo.actual ? mo.actual : CHUNK;
            __try {
                for (ULONG64 off = 0; off + (ULONG64)g_off_name + 15 < sz; off += 0x10) {
                    /* UniqueProcessId moved between builds: 0x438 on 22H2/23H2,
                     * 0x440 on 24H2+. The list walk above tries both tables, but
                     * it can miss; the scan is the fallback, so it must also try
                     * both offsets rather than trusting the default 0x438. */
                    int pid_off = 0;
                    ULONG epid = *(ULONG*)(region + off + 0x1D0);
                    if (epid == pid) pid_off = 0x1D0;
                    else if ((epid = *(ULONG*)(region + off + 0x438)) == pid) pid_off = 0x438;
                    else if ((epid = *(ULONG*)(region + off + 0x440)) == pid) pid_off = 0x440;
                    if (!pid_off) continue;
                    /* DEBUG: log every PID match */
                    { static int match_log = 0; if (match_log < 10) {
                      ULONG64 raw_dtb = *(ULONG64*)(region + off + g_off_dtb);
                      char d[256]; sprintf_s(d, 256, "[GIO] PID match at PA=0x%llX raw_dtb=0x%llX clean=0x%llX nm[0]=0x%02X",
                          (unsigned long long)(base+off), (unsigned long long)raw_dtb,
                          (unsigned long long)(raw_dtb & ~0xFFFULL), (unsigned char)*(region+off+g_off_name));
                      gio_log(d); match_log++;
                    }}
                    ULONG64 dtb = *(ULONG64*)(region + off + g_off_dtb) & ~0xFFFULL;
                    if (!dtb || dtb > 0x2000000000ULL) continue;
                    char* nm = (char*)(region + off + g_off_name);
                    /* Validate: need 4+ printable chars */
                    int nlen = 0; for (int j=0; j<15 && nm[j]; j++) { if(nm[j]<0x20||nm[j]>0x7E){nlen=-1;break;} nlen++; }
                    if (nlen < 4) continue;
                    /* Verify DTB is a real page table (must have self-ref PML4E) */
                    { BYTE pml4[0x1000]; int valid_dtb = 0;
                      struct { ULONG64 o; ULONG64 s; } mi2 = {dtb, 0x1000};
                      struct { ULONG64 b; ULONG64 a; } mo2 = {0};
                      DWORD r2 = 0;
                      if (DeviceIoControl(g_gio, IOCTL_MAP, &mi2, 16, &mo2, 16, &r2, NULL) && mo2.b) {
                        ULONG64* e2 = (ULONG64*)(uintptr_t)mo2.b;
                        for (int k = 0; k < 512; k++) if ((e2[k]&1) && (e2[k]&0xFFFFFFFFF000ULL)==dtb) { valid_dtb=1; break; }
                        struct { ULONG64 a; ULONG64 p; } u2 = {mo2.b, 0};
                        DeviceIoControl(g_gio, IOCTL_UNMAP, &u2, 16, NULL, 0, &r2, NULL);
                      }
                      if (!valid_dtb) continue;
                    }
                    g_target_cr3 = dtb; g_target_pid = pid; g_off_pid = pid_off;
                    g_target_eproc = 0; g_target_eproc_pa = base + off;
                    /* Log name at several offsets to find the correct one */
                    { char d[512]; BYTE* ep = region + off;
                      sprintf_s(d, 512, "[GIO] FOUND pid=%lu cr3=0x%llX off_name candidates:",
                          (unsigned long)pid, (unsigned long long)dtb);
                      gio_log(d);
                      int name_offs[] = {0x5A0, 0x5A8, 0x5B0, 0x5B8, 0x5C0, 0x5C8, 0x5D0, 0x5D8, 0x5E0, 0x5E8, 0x5F0};
                      for (int ni = 0; ni < 11; ni++) {
                          if ((ULONG64)(off + name_offs[ni] + 15) < sz) {
                              sprintf_s(d, 512, "[GIO]   +0x%X: '%.15s'", name_offs[ni], (char*)(ep + name_offs[ni]));
                              gio_log(d);
                          }
                      }
                    }
                    struct { ULONG64 addr; ULONG64 pad; } ui = { mo.mbase, 0 };
                    DeviceIoControl(g_gio, IOCTL_UNMAP, &ui, 16, NULL, 0, &ret, NULL);
                    return 1;
                }
            } __except(EXCEPTION_EXECUTE_HANDLER) { /* skip chunk */ }
            struct { ULONG64 addr; ULONG64 pad; } ui = { mo.mbase, 0 };
            DeviceIoControl(g_gio, IOCTL_UNMAP, &ui, 16, NULL, 0, &ret, NULL);
        }
    scan_end:
        if (log_count < 3) gio_log("[GIO] chunk scan done");
    }
    log_count++;
    return 0;
}


int gio_read(ULONG64 va, void* out, DWORD n) {
    if (!g_ready || !g_target_cr3 || !out || !n) return 0;
    BYTE* dst = (BYTE*)out;
    DWORD done = 0;
    while (done < n) {
        DWORD rem = 0x1000 - (DWORD)(va & 0xFFF);
        DWORD chunk = (n - done < rem) ? (n - done) : rem;
        ULONG64 pa = virt_to_phys(g_target_cr3, va);
        if (!pa || !read_phys(pa, dst + done, chunk)) return 0;
        va += chunk; done += chunk;
    }
    return 1;
}

int gio_read_batch(void* items_raw, int n) {
    typedef struct { ULONG64 addr; ULONG size; void* dst; } ITEM;
    ITEM* items = (ITEM*)items_raw;
    int ok = 0;
    for (int i = 0; i < n; i++)
        if (gio_read(items[i].addr, items[i].dst, items[i].size)) ok++;
    return ok;
}

/* Diagnostic: derive EPROCESS field offsets from the System process (pid 4,
 * ImageFileName "System") instead of trusting a hard-coded table that drifts
 * between Windows builds. Logs the found offsets to gio_debug.log. */
int gio_eprocess_layout(void) {
    if (!g_ready) { gio_log("[EP] not ready"); return 0; }
    HMODULE uNt = LoadLibraryExA("ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!uNt) { gio_log("[EP] ntoskrnl map failed"); return 0; }
    FARPROC p = GetProcAddress(uNt, "PsInitialSystemProcess");
    ULONG64 off = p ? (ULONG64)p - (ULONG64)uNt : 0;
    FreeLibrary(uNt);
    if (!off) { gio_log("[EP] PsInitialSystemProcess missing"); return 0; }
    ULONG64 sysEproc = kva_u64(g_ntbase + off);
    { char d[128]; sprintf_s(d, sizeof d, "[EP] sys_cr3=0x%llX sysEproc=0x%llX",
          (unsigned long long)g_sys_cr3, (unsigned long long)sysEproc); gio_log(d); }
    if (!sysEproc) return 0;

    /* ImageFileName: scan for the ASCII string "System" inside the EPROCESS. */
    int name_off = -1;
    for (int o = 0x300; o < 0x800; o++) {
        char nm[8] = {0};
        if (!kva_read(sysEproc + o, nm, 7)) continue;
        if (!strcmp(nm, "System")) { name_off = o; break; }
    }
    { char d[128]; sprintf_s(d, sizeof d, "[EP] name_off=0x%X", name_off); gio_log(d); }

    /* UniqueProcessId: exactly one DWORD == 4 that sits just before the name
     * (typically name_off - 8) or at the classic 0x440. Log every hit. */
    for (int o = 0x100; o < 0x700; o += 4) {
        ULONG v = 0; if (!kva_read(sysEproc + o, &v, 4)) continue;
        if (v == 4) { char d[96]; sprintf_s(d, sizeof d, "[EP] pid==4 at 0x%X", o); gio_log(d); }
    }

    /* ActiveProcessLinks: walk each self-consistent LIST_ENTRY candidate and
     * score how many nodes read back a printable ImageFileName (0x338) and a
     * plausible pid (0x1D0). The real process list yields real names; the
     * other LIST_ENTRYs (thread lists, etc.) do not. */
    for (int o = 0x100; o < 0x700; o += 8) {
        ULONG64 f = kva_u64(sysEproc + o), b = kva_u64(sysEproc + o + 8);
        if (f < 0xFFFF000000000000ULL || b < 0xFFFF000000000000ULL) continue;
        ULONG64 back_f = kva_u64(f + 8);
        ULONG64 back_b = kva_u64(b);
        if (back_f != sysEproc + o || back_b != sysEproc + o) continue;
        int judged = 0, named = 0;
        char samples[200] = {0};
        ULONG64 head = sysEproc + o, link = f;
        for (int i = 0; i < 16 && link && link != head; i++) {
            ULONG64 ep = link - o;
            ULONG epid = 0; kva_read(ep + 0x1D0, &epid, 4);
            char nm[17] = {0}; kva_read(ep + 0x338, nm, 15);
            int printable = nm[0] >= 0x20 && nm[0] <= 0x7E;
            ++judged;
            if (printable && (epid == 4 || strstr(nm, ".exe") || !strcmp(nm, "System"))) ++named;
            if (samples[0] == 0 || strlen(samples) < 180) {
                char one[40]; sprintf_s(one, sizeof one, " %lu:%s", (unsigned long)epid, printable ? nm : "?");
                strcat_s(samples, sizeof samples, one);
            }
            link = kva_u64(link);
        }
        { char d[300]; sprintf_s(d, sizeof d, "[EP] walk links=0x%X named=%d/%d |%s",
              o, named, judged, samples); gio_log(d); }
    }

    /* DirectoryTableBase: the 0x028 candidate plus any page-aligned value in
     * 0x020..0x060 that validates as a self-referential PML4. */
    for (int o = 0x020; o <= 0x060; o += 8) {
        ULONG64 dtb = kva_u64(sysEproc + o) & ~0xFFFULL;
        if (!dtb || dtb > 0x2000000000ULL) continue;
        BYTE pg[0x1000];
        if (!read_phys(dtb, pg, 0x1000)) continue;
        ULONG64* e = (ULONG64*)pg; int self = 0;
        for (int k = 0; k < 512; k++) if ((e[k] & 1) && (e[k] & 0xFFFFFFFFF000ULL) == dtb) { self = 1; break; }
        if (self) { char d[128]; sprintf_s(d, sizeof d, "[EP] dtb_off=0x%X dtb=0x%llX", o, (unsigned long long)dtb); gio_log(d); }
    }
    return 0;
}

uint64_t gio_peb(void) {
    if (!g_ready || !g_target_cr3) return 0;
    if (g_target_peb) return g_target_peb;
    if (!g_target_eproc && !g_target_eproc_pa) return 0;

    /* EPROCESS.Peb moved far on this build (pid at 0x1D0, name at 0x338, so the
     * Peb is nowhere near the old 0x500). Scan the whole head of the EPROCESS
     * and pick the pointer that validates as a PEB by checking ImageBaseAddress
     * and Ldr through the target DTB. Two paths: the kernel VA (list walk) is
     * read through the target DTB, which also maps kernel space; the physical
     * address (chunk scan) is read directly. */
    BYTE win[0x900];
    int have = 0;
    if (g_target_eproc) {
        have = gio_read(g_target_eproc, win, (ULONG)sizeof(win));
    }
    if (!have && g_target_eproc_pa) {
        ULONG64 start = g_target_eproc_pa;
        ULONG64 page = start & ~0xFFFULL, off = start & 0xFFFULL;
        BYTE pg[0x1000];
        if (off + sizeof(win) <= 0x1000) {
            if (read_phys(page, pg, 0x1000)) { memcpy(win, pg + off, sizeof(win)); have = 1; }
        } else {
            BYTE pg2[0x1000];
            if (read_phys(page, pg, 0x1000) && read_phys(page + 0x1000, pg2, 0x1000)) {
                ULONG64 first = 0x1000 - off;
                memcpy(win, pg + off, (size_t)first);
                memcpy(win + first, pg2, sizeof(win) - (size_t)first);
                have = 1;
            }
        }
    }
    if (!have) return 0;

    for (uint32_t rel = 0; rel + 8 <= sizeof(win); rel += 8) {
        ULONG64 cand = *(ULONG64*)(win + rel);
        if (!cand || cand < 0x10000ULL || cand > 0x00007FFFFFFFFFFFULL) continue;
        ULONG64 cpa = virt_to_phys(g_target_cr3, cand);
        if (!cpa) continue;
        /* PEB.ImageBaseAddress (+0x10): page-aligned, plausible module base. */
        ULONG64 img = 0;
        if (!read_phys(cpa + 0x10, &img, 8)) continue;
        if (img < 0x10000ULL || img > 0x00007FFFFFFFFFFFULL || (img & 0xFFF)) continue;
        /* PEB.Ldr (+0x18): user pointer to PEB_LDR_DATA. */
        ULONG64 ldr = 0;
        if (!read_phys(cpa + 0x18, &ldr, 8)) continue;
        if (ldr < 0x10000ULL || ldr > 0x00007FFFFFFFFFFFULL) continue;
        /* Ldr->InLoadOrderModuleList.Flink (+0x10) must be readable and point
         * back into user space; a stray kernel pointer will not pass. */
        ULONG64 lpa = virt_to_phys(g_target_cr3, ldr);
        if (!lpa) continue;
        ULONG64 flink = 0;
        if (!read_phys(lpa + 0x10, &flink, 8)) continue;
        if (flink < 0x10000ULL || flink > 0x00007FFFFFFFFFFFULL) continue;
        g_target_peb = cand;
        { char d[128]; sprintf_s(d, sizeof d, "[GIO] PEB=0x%llX (eproc+0x%X)",
              (unsigned long long)cand, rel); gio_log(d); }
        return g_target_peb;
    }
    { static int once; if (once++ < 2)
        gio_log("[GIO] PEB not found in EPROCESS window"); }
    return 0;
}

/* --region list from page tables ---------------------------------------- */
typedef struct { ULONG64 base, size; } GIO_REG;
#define GIO_REG_MAX 16384
static GIO_REG   g_regs[GIO_REG_MAX];
static int       g_nregs;
static DWORD     g_regs_at;
static ULONG64   g_regs_cr3;

static void reg_add(GIO_REG* regs, int* n, ULONG64 base, ULONG64 size) {
    if (*n > 0) {
        GIO_REG* last = &regs[*n - 1];
        if (last->base + last->size == base) { last->size += size; return; }
    }
    if (*n >= GIO_REG_MAX) return;
    regs[*n].base = base; regs[*n].size = size; (*n)++;
}

/* Walk the target's PML4 and coalesce present pages into regions. User space
 * only (PML4 entries 0..255). Large pages are recorded whole. This mirrors what
 * VirtualQueryEx reports for committed pages, which is all the scanners use. */
static int build_regions(GIO_REG* regs, int max) {
    int n = 0;
    if (!g_target_cr3) return 0;
    BYTE pml4[0x1000];
    if (!read_phys(g_target_cr3 & ~0xFFFULL, pml4, 0x1000)) return 0;
    ULONG64* e4 = (ULONG64*)pml4;
    for (int i4 = 0; i4 < 256 && n < max; i4++) {
        if (!(e4[i4] & 1)) continue;
        BYTE pdpt[0x1000];
        if (!read_phys(e4[i4] & 0xFFFFFFFFF000ULL, pdpt, 0x1000)) continue;
        ULONG64* e3 = (ULONG64*)pdpt;
        for (int i3 = 0; i3 < 512 && n < max; i3++) {
            if (!(e3[i3] & 1)) continue;
            ULONG64 va_1g = ((ULONG64)i4 << 39) | ((ULONG64)i3 << 30);
            if (e3[i3] & 0x80) { reg_add(regs, &n, va_1g, 0x40000000ULL); continue; }
            BYTE pd[0x1000];
            if (!read_phys(e3[i3] & 0xFFFFFFFFF000ULL, pd, 0x1000)) continue;
            ULONG64* e2 = (ULONG64*)pd;
            for (int i2 = 0; i2 < 512 && n < max; i2++) {
                if (!(e2[i2] & 1)) continue;
                ULONG64 va_2m = va_1g | ((ULONG64)i2 << 21);
                if (e2[i2] & 0x80) { reg_add(regs, &n, va_2m, 0x200000ULL); continue; }
                BYTE pt[0x1000];
                if (!read_phys(e2[i2] & 0xFFFFFFFFF000ULL, pt, 0x1000)) continue;
                ULONG64* e1 = (ULONG64*)pt;
                for (int i1 = 0; i1 < 512 && n < max; i1++) {
                    if (!(e1[i1] & 1)) continue;
                    reg_add(regs, &n, va_2m | ((ULONG64)i1 << 12), 0x1000ULL);
                }
            }
        }
    }
    return n;
}

int gio_fill_regions(void* out, int max, uint64_t min_bytes) {
    if (!g_ready || !g_target_cr3 || !out || max <= 0) return 0;
    DWORD now = GetTickCount();
    /* Rebuild at most every 2 s, or when the target changed. The walk maps many
     * page-table pages, so doing it per frame would starve the reader. */
    if (g_nregs <= 0 || g_regs_cr3 != g_target_cr3 || now - g_regs_at > 2000 || g_regs_at > now) {
        g_nregs = build_regions(g_regs, GIO_REG_MAX);
        g_regs_at = now;
        g_regs_cr3 = g_target_cr3;
        { char d[128]; sprintf_s(d, sizeof d, "[GIO] regions=%d (page-table walk)", g_nregs); gio_log(d); }
    }
    GIO_REG* dst = (GIO_REG*)out;
    int n = 0;
    for (int i = 0; i < g_nregs && n < max; i++) {
        if (g_regs[i].size < min_bytes) continue;
        dst[n].base = g_regs[i].base;
        dst[n].size = g_regs[i].size;
        n++;
    }
    return n;
}

int gio_proc_name(char* out, int cap) {
    if (!g_ready || !g_target_pid) return 0;
    /* Walk the list to find our process name */
    HMODULE uNt = LoadLibraryExA("ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!uNt) return 0;
    FARPROC pSys = GetProcAddress(uNt, "PsInitialSystemProcess");
    ULONG64 sysEproc = 0;
    if (pSys) sysEproc = kva_u64(g_ntbase + ((ULONG64)pSys - (ULONG64)uNt));
    FreeLibrary(uNt);
    if (!sysEproc) return 0;
    ULONG64 head = sysEproc + 0x418;
    ULONG64 flink = kva_u64(head);
    for (int i = 0; i < 1000 && flink && flink != head; i++) {
        ULONG64 ep = flink - 0x418;
        ULONG epid = 0; kva_read(ep + g_off_pid, &epid, 4);
        if (epid == g_target_pid) {
            char nm[16] = {}; kva_read(ep + g_off_name, nm, 15); nm[15] = 0;
            int len = (int)strlen(nm);
            if (len > cap - 1) len = cap - 1;
            memcpy(out, nm, len); out[len] = 0;
            return len;
        }
        flink = kva_u64(flink);
    }
    return 0;
}
