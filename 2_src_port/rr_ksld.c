/* rr_ksld.c — KslD shared-memory client. Connects to the helper process
 * via a named section (random name read from %TEMP%\nxk.id).
 * DeviceIoControl to KslD hangs in the overlay context, so all IOCTL
 * calls are proxied through the helper.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <intrin.h>
#include "rr_ksld.h"
#pragma comment(lib, "shell32.lib")

#define SHMEM_SIZE  (2*1024*1024)
#define SHMEM_MAGIC 0x4E584B44
#define DATA_OFF    0x100
#define SPIN_TRIES  500000

/* Shared memory layout — must match helper */
#pragma pack(push, 1)
typedef struct {
    volatile ULONG  magic;
    volatile ULONG  helper_ready;
    volatile ULONG64 helper_pid;
    volatile LONG   req_seq;
    volatile LONG   resp_seq;
    volatile BYTE   req_cmd;
    volatile BYTE   resp_ok;
    USHORT          reserved;
    volatile ULONG  req_pid;
    volatile ULONG64 req_addr;
    volatile ULONG  req_size;
    volatile ULONG  resp_size;
    volatile ULONG64 resp_peb;
    BYTE            pad[0x100-0x38];
} SHM_HEADER;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct { unsigned long long addr; unsigned long size; } BATCH_ITEM;
#pragma pack(pop)

static HANDLE g_map = NULL;
static SHM_HEADER* g_shm = NULL;
static BYTE* g_data = NULL;
static int g_ready = 0;
static unsigned long long g_peb_addr = 0;
static CRITICAL_SECTION g_cs;
static int g_cs_init = 0;
static void ensure_cs(void) { if (!g_cs_init) { InitializeCriticalSection(&g_cs); g_cs_init = 1; } }

static void ksld_log(const char* m) {
#ifndef RR_NO_LOG
    FILE* f = fopen("C:\\Windows\\Temp\\ksld_debug.log","a"); if(f){fprintf(f,"%s\n",m);fclose(f);}
#endif
}

/* Submit request and spin-wait for response */
static int shm_submit(BYTE cmd) {
    LONG seq = InterlockedIncrement(&g_shm->req_seq);
    MemoryBarrier();
    /* Spin until helper responds */
    for (int i = 0; i < SPIN_TRIES; i++) {
        if (g_shm->resp_seq == seq) return 1;
        _mm_pause();
        if ((i & 0xFF) == 0xFF) Sleep(0);
    }
    /* Extended wait with Sleep(1) */
    for (int i = 0; i < 5000; i++) {
        if (g_shm->resp_seq == seq) return 1;
        Sleep(1);
    }
    return 0;
}

int ksld_open(void) {
    char dbg[256];
    if (g_ready) return 1;
    /* Reuse existing mapping if still valid (after ksld_close just reset g_ready) */
    if (g_shm && g_shm->magic == SHMEM_MAGIC && g_shm->helper_ready) {
        g_ready = 1;
        return 1;
    }
    /* Read section name from temp file */
    char tmppath[MAX_PATH];
    GetTempPathA(MAX_PATH, tmppath);
    strcat(tmppath, "nxk.id");

    char sect_name[64] = {0};
    int got_name = 0;

    for (int attempt = 0; attempt < 6; attempt++) {
        /* Try to read the section name file */
        if (!got_name) {
            FILE* f = fopen(tmppath, "r");
            if (f) {
                if (fgets(sect_name, sizeof(sect_name), f) && sect_name[0]) {
                    /* Strip newline */
                    char* nl = strchr(sect_name, '\n'); if (nl) *nl = 0;
                    nl = strchr(sect_name, '\r'); if (nl) *nl = 0;
                    got_name = 1;
                }
                fclose(f);
            }
        }

        if (got_name) {
            g_map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, sect_name);
            if (g_map) {
                g_shm = (SHM_HEADER*)MapViewOfFile(g_map, FILE_MAP_ALL_ACCESS, 0, 0, SHMEM_SIZE);
                if (g_shm && g_shm->magic == SHMEM_MAGIC && g_shm->helper_ready) {
                    g_data = (BYTE*)g_shm + DATA_OFF;
                    break;
                }
                if (g_shm) { UnmapViewOfFile(g_shm); g_shm = NULL; }
                CloseHandle(g_map); g_map = NULL;
            }
        }

        /* Launch helper on first attempt only; bail if helper doesn't exist */
        if (attempt == 0) {
            char path[MAX_PATH];
            GetModuleFileNameA(NULL, path, MAX_PATH);
            char* slash = strrchr(path, '\\');
            if (slash) strcpy(slash + 1, "WdSvc.exe");
            else strcpy(path, "WdSvc.exe");

            if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
                ksld_log("[KSLD] Helper not found, skipping");
                return 0;
            }

            SHELLEXECUTEINFOA sei = { sizeof(sei) };
            sei.fMask = SEE_MASK_NOCLOSEPROCESS;
            sei.lpVerb = "runas";
            sei.lpFile = path;
            sei.nShow = SW_HIDE;
            if (ShellExecuteExA(&sei)) {
                sprintf_s(dbg, sizeof(dbg), "[KSLD] Launched helper: %s", path);
                ksld_log(dbg);
                if (sei.hProcess) CloseHandle(sei.hProcess);
            } else {
                sprintf_s(dbg, sizeof(dbg), "[KSLD] Failed to launch helper: %lu", GetLastError());
                ksld_log(dbg);
                return 0;
            }
        }
        Sleep(500);
    }

    if (!g_shm) {
        ksld_log("[KSLD] Cannot connect to shared memory");
        return 0;
    }

    /* PING */
    g_shm->req_cmd = 0;
    MemoryBarrier();
    if (!shm_submit(0)) {
        ksld_log("[KSLD] Ping timeout");
        ksld_close();
        return 0;
    }
    if (!g_shm->resp_ok) {
        ksld_log("[KSLD] Ping failed");
        ksld_close();
        return 0;
    }

    g_ready = 1;
    ksld_log("[KSLD] Shared memory connected, READY");
    return 1;
}

void ksld_close(void) {
    /* Keep shared memory mapped — ksld_open will reconnect using existing mapping.
     * Only truly unmap on process exit. The 'target process lost' cycle calls
     * rr_drv_close → ksld_close → rr_drv_open → ksld_open, and the nxk.id file
     * is gone after the first connect, so we must keep the mapping alive. */
    g_ready = 0;
}

int ksld_ready(void) { return g_ready; }

int ksld_attach(unsigned long pid) {
    if (!g_ready) return 0;
    ensure_cs(); EnterCriticalSection(&g_cs);
    g_shm->req_pid = pid;
    g_shm->req_cmd = 1;
    MemoryBarrier();
    if (!shm_submit(1)) { LeaveCriticalSection(&g_cs); return 0; }
    if (g_shm->resp_ok) g_peb_addr = g_shm->resp_peb;
    LeaveCriticalSection(&g_cs);
    char dbg[128];
    sprintf_s(dbg, sizeof(dbg), "[KSLD] attach(%lu) = %d peb=0x%llX",
        (unsigned long)pid, (int)g_shm->resp_ok, (unsigned long long)g_peb_addr);
    ksld_log(dbg);
    return g_shm->resp_ok;
}

unsigned long long ksld_peb(void) { return g_peb_addr; }

int ksld_read(unsigned long long va, void* out, unsigned long n) {
    if (!g_ready || !out || !n) return 0;
    ULONG max_data = SHMEM_SIZE - DATA_OFF;
    if (n > max_data) return 0;
    ensure_cs(); EnterCriticalSection(&g_cs);
    g_shm->req_addr = va;
    g_shm->req_size = n;
    g_shm->req_cmd = 2;
    MemoryBarrier();
    if (!shm_submit(2)) { LeaveCriticalSection(&g_cs); return 0; }
    int ok = 0;
    if (g_shm->resp_ok) { memcpy(out, g_data, n); ok = 1; }
    LeaveCriticalSection(&g_cs);
    return ok;
}

int ksld_read_batch(void* raw, int count) {
    if (!g_ready || !raw || count <= 0) return 0;
    if (count > 64) count = 64;
    typedef struct { unsigned long long addr; unsigned long size; void* dst; } RR_ITEM;
    RR_ITEM* items = (RR_ITEM*)raw;

    ULONG max_data = SHMEM_SIZE - DATA_OFF;
    DWORD req_size = 4 + count * sizeof(BATCH_ITEM);
    if (req_size > max_data) return 0;

    ensure_cs(); EnterCriticalSection(&g_cs);
    *(ULONG*)g_data = (ULONG)count;
    BATCH_ITEM* sitems = (BATCH_ITEM*)(g_data + 4);
    for (int i = 0; i < count; i++) {
        sitems[i].addr = items[i].addr;
        sitems[i].size = items[i].size;
    }
    g_shm->req_cmd = 3;
    MemoryBarrier();
    if (!shm_submit(3) || !g_shm->resp_ok) { LeaveCriticalSection(&g_cs); return 0; }

    int ok = 0;
    DWORD off = 0;
    for (int i = 0; i < count; i++) {
        if (g_data[off]) { memcpy(items[i].dst, g_data + off + 1, items[i].size); ok++; }
        off += 1 + items[i].size;
    }
    LeaveCriticalSection(&g_cs);
    return ok;
}
