/* rr_wdt.c — Kernel R/W via WDTKernel.sys with page-table walking.
 *
 * The WDT driver provides raw physical memory read/write via IOCTLs.
 * We walk CR3 page tables to translate virtual addresses, same as rr_gdrv.c
 * but using the WDT IOCTLs instead of GIO ones.
 *
 * WDT IOCTL interface:
 *   READ_BYTE   (0x9C412420): input={uint64 phys_addr}, output=data bytes
 *   WRITE_BYTE  (0x9C41242C): input={uint64 phys_addr, data}, output=none
 *   READ_DWORD  (0x9C412400): input={uint64 phys_addr}, output=DWORD
 *
 * Device name: \\.\__WDT__
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <winioctl.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include "rr_wdt.h"

#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "advapi32.lib")

#define WDT_READ_BYTE       0x9C412420
#define WDT_WRITE_BYTE      0x9C41242C
#define WDT_READ_DWORD      0x9C412400
#define WDT_WRITE_DWORD     0x9C41240C
#define WDT_BULK_READ_DWORD 0x9C412418

/* ---- state ---- */
static HANDLE  g_wdt       = INVALID_HANDLE_VALUE;
static int     g_ready     = 0;
static ULONG64 g_ntbase    = 0;
static ULONG64 g_target_cr3= 0;
static ULONG   g_target_pid= 0;
static ULONG64 g_sys_cr3   = 0;

/* Win11 26300 EPROCESS offsets */
static int g_off_pid  = 0x438;
static int g_off_dtb  = 0x028;
static int g_off_name = 0x5A8;

/* ---- Physical memory I/O via WDT ---- */

/* Read n bytes from physical address pa into out. */
static int phys_read(ULONG64 pa, void* out, DWORD n) {
    if (g_wdt == INVALID_HANDLE_VALUE || !out || !n) return 0;
    /* Use bulk read byte — input is the physical address, output is the data. */
    DWORD ret = 0;
    ULONG64 addr = pa;
    if (!DeviceIoControl(g_wdt, WDT_READ_BYTE, &addr, sizeof(addr),
                         out, n, &ret, NULL))
        return 0;
    return ret == n;
}

static ULONG64 phys_u64(ULONG64 pa) {
    ULONG64 v = 0;
    phys_read(pa, &v, 8);
    return v;
}

static ULONG phys_u32(ULONG64 pa) {
    ULONG v = 0;
    phys_read(pa, &v, 4);
    return v;
}

/* ---- Page table walking ---- */

static ULONG64 virt_to_phys(ULONG64 cr3, ULONG64 va) {
    /* 4-level page table walk */
    ULONG64 pml4e_pa = (cr3 & ~0xFFFULL) + ((va >> 39) & 0x1FF) * 8;
    ULONG64 pml4e = phys_u64(pml4e_pa);
    if (!(pml4e & 1)) return 0;

    ULONG64 pdpte_pa = (pml4e & 0xFFFFFFFFF000ULL) + ((va >> 30) & 0x1FF) * 8;
    ULONG64 pdpte = phys_u64(pdpte_pa);
    if (!(pdpte & 1)) return 0;
    if (pdpte & (1ULL << 7)) /* 1GB page */
        return (pdpte & 0xFFFFC0000000ULL) + (va & 0x3FFFFFFFULL);

    ULONG64 pde_pa = (pdpte & 0xFFFFFFFFF000ULL) + ((va >> 21) & 0x1FF) * 8;
    ULONG64 pde = phys_u64(pde_pa);
    if (!(pde & 1)) return 0;
    if (pde & (1ULL << 7)) /* 2MB page */
        return (pde & 0xFFFFFE00000ULL) + (va & 0x1FFFFFULL);

    ULONG64 pte_pa = (pde & 0xFFFFFFFFF000ULL) + ((va >> 12) & 0x1FF) * 8;
    ULONG64 pte = phys_u64(pte_pa);
    if (!(pte & 1)) return 0;

    return (pte & 0xFFFFFFFFF000ULL) + (va & 0xFFFULL);
}

/* Read virtual memory from the target process */
static int kva_read(ULONG64 va, void* out, DWORD n) {
    if (!g_target_cr3 || !va || !out || !n) return 0;

    BYTE* dst = (BYTE*)out;
    DWORD done = 0;
    while (done < n) {
        ULONG64 pa = virt_to_phys(g_target_cr3, va + done);
        if (!pa) return 0;

        /* Read up to end of page */
        DWORD page_rem = 0x1000 - (DWORD)(pa & 0xFFF);
        DWORD chunk = n - done;
        if (chunk > page_rem) chunk = page_rem;

        if (!phys_read(pa, dst + done, chunk)) return 0;
        done += chunk;
    }
    return 1;
}

static ULONG64 kva_u64(ULONG64 va) {
    ULONG64 v = 0;
    kva_read(va, &v, 8);
    return v;
}

/* ---- Kernel base resolution ---- */

static ULONG64 find_ntbase(void) {
    LPVOID drivers[1024];
    DWORD needed;
    if (!EnumDeviceDrivers(drivers, sizeof(drivers), &needed)) return 0;
    return (ULONG64)drivers[0]; /* ntoskrnl is always first */
}

static ULONG64 find_eprocess(ULONG pid) {
    if (!g_ntbase || !g_sys_cr3) return 0;

    /* Get PsInitialSystemProcess from ntoskrnl */
    HMODULE uNt = LoadLibraryExA("ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!uNt) return 0;
    FARPROC pSys = GetProcAddress(uNt, "PsInitialSystemProcess");
    ULONG64 offset = pSys ? ((ULONG64)pSys - (ULONG64)uNt) : 0;
    FreeLibrary(uNt);
    if (!offset) return 0;

    ULONG64 sys_eproc = kva_u64(g_ntbase + offset);
    if (!sys_eproc) return 0;

    /* Walk the ActiveProcessLinks list */
    ULONG64 head = sys_eproc + 0x448; /* ActiveProcessLinks for Win11 26300 */
    ULONG64 flink = kva_u64(head);
    for (int i = 0; i < 2000 && flink && flink != head; i++) {
        ULONG64 ep = flink - 0x448;
        ULONG epid = 0;
        kva_read(ep + g_off_pid, &epid, 4);
        if (epid == pid) return ep;
        flink = kva_u64(flink);
    }
    return 0;
}

/* DISABLED: Embedding WDT driver exposes detectable strings (WDTKernel.pdb path).
 * We only use the WDT device if the spoofer has already loaded it.
 * Primary transport is now GDrv3. */
#if 0
#include "wdt_driver_bytes.h"
#endif

static char g_drv_path[MAX_PATH] = {0};
static SC_HANDLE g_scm = NULL;
static SC_HANDLE g_svc = NULL;

/* Disabled - don't embed WDT driver */
static int load_wdt_driver(void) {
    return 0; /* Always fail - forces use of GDrv3 */
#if 0  /* Original code disabled */
    /* Write driver to temp file with random name */
    char tmp[MAX_PATH];
    GetTempPathA(MAX_PATH, tmp);
    DWORD tick = GetTickCount();
    char name[32];
    _snprintf_s(name, sizeof name, _TRUNCATE, "dw%08X.sys", tick ^ 0x5A3C1D7E);
    strcat_s(tmp, MAX_PATH, name);
    
    HANDLE hf = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    DWORD written = 0;
    WriteFile(hf, wdt_driver_bytes, WDT_DRIVER_SIZE, &written, NULL);
    CloseHandle(hf);
    if (written != WDT_DRIVER_SIZE) { DeleteFileA(tmp); return 0; }
    strcpy_s(g_drv_path, MAX_PATH, tmp);

    /* Create a temporary service */
    g_scm = OpenSCManagerA(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    if (!g_scm) { DeleteFileA(tmp); return 0; }
    
    char svc_name[32];
    _snprintf_s(svc_name, sizeof svc_name, _TRUNCATE, "dw%08X", tick ^ 0x5A3C1D7E);
    
    g_svc = CreateServiceA(g_scm, svc_name, svc_name,
                           SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER,
                           SERVICE_DEMAND_START, SERVICE_ERROR_IGNORE,
                           tmp, NULL, NULL, NULL, NULL, NULL);
    if (!g_svc) {
        g_svc = OpenServiceA(g_scm, svc_name, SERVICE_ALL_ACCESS);
        if (!g_svc) { CloseServiceHandle(g_scm); g_scm = NULL; DeleteFileA(tmp); return 0; }
    }
    
    if (!StartServiceA(g_svc, 0, NULL)) {
        DWORD err = GetLastError();
        if (err != ERROR_SERVICE_ALREADY_RUNNING) {
            DeleteService(g_svc);
            CloseServiceHandle(g_svc); g_svc = NULL;
            CloseServiceHandle(g_scm); g_scm = NULL;
            DeleteFileA(tmp);
            return 0;
        }
    }
    return 1;
#endif /* disabled embedded driver */
}

static void unload_wdt_driver(void) {
    /* Disabled - no embedded driver to unload */
    (void)0;
#if 0 /* Original code disabled */
    if (g_svc) {
        SERVICE_STATUS ss;
        ControlService(g_svc, SERVICE_CONTROL_STOP, &ss);
        DeleteService(g_svc);
        CloseServiceHandle(g_svc);
        g_svc = NULL;
    }
    if (g_scm) { CloseServiceHandle(g_scm); g_scm = NULL; }
    if (g_drv_path[0]) {
        /* Zero the file before deleting */
        HANDLE hf = CreateFileA(g_drv_path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (hf != INVALID_HANDLE_VALUE) {
            BYTE zeros[4096] = {0};
            for (int i = 0; i < (WDT_DRIVER_SIZE + 4095) / 4096; i++) {
                DWORD w; WriteFile(hf, zeros, sizeof zeros, &w, NULL);
            }
            CloseHandle(hf);
        }
        DeleteFileA(g_drv_path);
        g_drv_path[0] = 0;
    }
#endif /* disabled embedded driver */
}

/* ---- Public API ---- */

/* XOR-obfuscated device name to avoid string detection */
static void decode_wdt_name(char* out) {
    /* "\\\\.\\__WDT__" XOR 0x5A */
    static const unsigned char enc[] = {0x66,0x66,0x74,0x66,0x75,0x75,0x0D,0x0E,0x1E,0x75,0x75,0x00};
    for (int i = 0; i < 12; i++) out[i] = enc[i] ^ 0x5A;
}

int wdt_open(void) {
    if (g_ready) return 1;
    
    char devname[16];
    decode_wdt_name(devname);

    /* Try existing device first (spoofer may have loaded it) */
    g_wdt = CreateFileA(devname, GENERIC_READ | GENERIC_WRITE,
                        0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    
    /* If not available, load our own copy */
    if (g_wdt == INVALID_HANDLE_VALUE) {
        if (!load_wdt_driver()) return 0;
        Sleep(500); /* Wait for driver to initialize */
        g_wdt = CreateFileA(devname, GENERIC_READ | GENERIC_WRITE,
                            0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (g_wdt == INVALID_HANDLE_VALUE) {
            unload_wdt_driver();
            return 0;
        }
    }

    /* Verify we can read physical memory */
    ULONG64 test_addr = 0x1000;
    ULONG test_val = 0;
    if (!phys_read(test_addr, &test_val, 4)) {
        CloseHandle(g_wdt);
        g_wdt = INVALID_HANDLE_VALUE;
        unload_wdt_driver();
        return 0;
    }

    g_ntbase = find_ntbase();
    if (!g_ntbase) {
        CloseHandle(g_wdt);
        g_wdt = INVALID_HANDLE_VALUE;
        return 0;
    }

    /* Get system CR3 from CR3 register context — read from KPCR or use
     * a known physical address trick: the system EPROCESS's DirectoryTableBase. */
    /* For the system process (PID 4), CR3 is in EPROCESS+0x28.
     * But we need a way to get it without already having it.
     * Use the trick: scan the first 128MB of physical memory for the system EPROCESS. */
    
    /* Simpler: read the system process CR3 from the kernel.
     * ntoskrnl maps to kernel VA at known offset. The system process EPROCESS
     * is pointed to by PsInitialSystemProcess global. We know ntbase.
     * But we need CR3 to read kernel VA... bootstrap problem.
     *
     * Solution: scan low physical memory for a page table that maps ntbase. */
    
    /* Bootstrap CR3: scan DTB candidates from physical memory.
     * The system CR3 self-references at PML4[511] on most Windows builds. */
    for (ULONG64 pa = 0x1000; pa < 0x8000000ULL; pa += 0x1000) {
        /* Check if PML4[511] self-references this page */
        ULONG64 pml4_511 = phys_u64(pa + 511 * 8);
        if ((pml4_511 & 0xFFFFFFFFF000ULL) == pa && (pml4_511 & 0x67) == 0x63) {
            /* Verify it can resolve ntbase */
            ULONG64 test_pa = virt_to_phys(pa, g_ntbase);
            if (test_pa) {
                USHORT mz = 0;
                phys_read(test_pa, &mz, 2);
                if (mz == 0x5A4D) { /* MZ header */
                    g_sys_cr3 = pa;
                    g_target_cr3 = pa; /* Start with system CR3 for kernel reads */
                    break;
                }
            }
        }
    }

    if (!g_sys_cr3) {
        CloseHandle(g_wdt);
        g_wdt = INVALID_HANDLE_VALUE;
        return 0;
    }

    g_ready = 1;
    return 1;
}

void wdt_close(void) {
    if (g_wdt != INVALID_HANDLE_VALUE) {
        CloseHandle(g_wdt);
        g_wdt = INVALID_HANDLE_VALUE;
    }
    unload_wdt_driver();
    g_ready = 0;
    g_target_cr3 = 0;
    g_target_pid = 0;
}

int wdt_ready(void) { return g_ready; }

int wdt_attach(unsigned long pid) {
    if (!g_ready || !pid) return 0;
    
    /* Use system CR3 to find target EPROCESS */
    g_target_cr3 = g_sys_cr3;
    ULONG64 eproc = find_eprocess(pid);
    if (!eproc) return 0;

    /* Read the target's DirectoryTableBase (CR3) */
    ULONG64 dtb = 0;
    kva_read(eproc + g_off_dtb, &dtb, 8);
    if (!dtb) return 0;

    g_target_cr3 = dtb;
    g_target_pid = pid;
    return 1;
}

int wdt_read(uint64_t va, void* out, unsigned long n) {
    if (!g_ready || !g_target_cr3) return 0;
    return kva_read(va, out, n);
}

int wdt_read_batch(void* items, int n) {
    /* items = array of {uint64_t addr; uint32_t size; void* dst;} */
    typedef struct { uint64_t addr; uint32_t size; void* dst; } RD;
    RD* rd = (RD*)items;
    int ok = 0;
    for (int i = 0; i < n; i++)
        if (wdt_read(rd[i].addr, rd[i].dst, rd[i].size)) ok++;
    return ok;
}
