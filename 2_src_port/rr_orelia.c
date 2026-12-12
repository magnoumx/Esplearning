/* rr_orelia.c — Orelia IOCTL driver backend.
 * Custom manually-mapped driver at \\.\Steam64.
 * No service registration, no known hash, no KslD.
 * Device looks like a Steam component.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <string.h>
#include "rr_orelia.h"

/* The driver uses NtDeviceIoControlFile with ioctl_code=0.
 * Input and output are both a c_command struct (buffered I/O). */
typedef NTSTATUS(WINAPI* fNtDIOC)(HANDLE,HANDLE,PIO_APC_ROUTINE,PVOID,
    PIO_STATUS_BLOCK,ULONG,PVOID,ULONG,PVOID,ULONG);

#pragma pack(push, 1)
typedef enum {
    CMD_OPEN_PROCESS = 0,
    CMD_ATTACH_PROCESS = 1,
    CMD_DETACH_PROCESS = 2,
    CMD_GET_PROCESS_PEB = 3,
    CMD_READ_MEMORY = 4,
    CMD_WRITE_MEMORY = 5,
    CMD_GET_EPROCESS = 6,
    CMD_GET_BASE_ADDRESS = 7,
    CMD_TRANSLATE_LINEAR = 8,
    CMD_PROTECT_VIRTUAL = 9,
    CMD_ALLOCATE_VIRTUAL = 10,
    CMD_FREE_VIRTUAL = 11,
    CMD_MAP_PROCESS_PTE = 12,
    CMD_MAP_PHYSICAL = 13,
    CMD_GET_DTB = 14,
} ORELIA_CMD;

typedef struct {
    unsigned long  pid;
    unsigned long  pad1;
    unsigned long long address;
    unsigned long long address2;
    void*          process;      /* kernel EPROCESS pointer */
    unsigned long long size;
    int            new_protection;
    int            old_protection;
    void*          buffer;
    void*          peb;
    unsigned char  apc_state[0x50]; /* KAPC_STATE */
} CMD_DATA;

typedef struct {
    unsigned long  type;         /* ORELIA_CMD */
    unsigned long  pad;
    CMD_DATA       data;
    int            completed;
    unsigned long  pad2;
    unsigned long long timestamp;
    long           status;       /* NTSTATUS */
    unsigned long  pad3;
} ORELIA_COMMAND;
#pragma pack(pop)

static HANDLE  g_dev = INVALID_HANDLE_VALUE;
static fNtDIOC g_pdioc = NULL;
static int     g_ready = 0;
static void*   g_eprocess = NULL;
static unsigned long g_pid = 0;
static unsigned long long g_peb = 0;
static unsigned long long g_base = 0;
static unsigned long long g_dtb = 0;

static void orelia_log(const char* m) {
    FILE* f = fopen("C:\\Users\\hgjk\\AppData\\Local\\Temp\\orelia_debug.log","a");
    if (f) { fprintf(f, "%s\n", m); fclose(f); }
}

/* send_cmd: fire IOCTL and return DeviceIoControl result.
 * For control commands (attach/pte/dtb/peb) the result is in cmd fields.
 * For read_memory the data is written to m_buffer directly. */
static int send_cmd(ORELIA_COMMAND* cmd) {
    if (g_dev == INVALID_HANDLE_VALUE) return 0;
    DWORD ret = 0;
    return DeviceIoControl(g_dev, 0, cmd, (DWORD)sizeof(*cmd),
                           cmd, (DWORD)sizeof(*cmd), &ret, NULL) ? 1 : 0;
}

/* Safe send: for control commands where we need the result even if
 * DeviceIoControl returns FALSE (the cmd struct is still populated). */
static int send_cmd_always(ORELIA_COMMAND* cmd) {
    if (g_dev == INVALID_HANDLE_VALUE) return 0;
    DWORD ret = 0;
    DeviceIoControl(g_dev, 0, cmd, (DWORD)sizeof(*cmd),
                    cmd, (DWORD)sizeof(*cmd), &ret, NULL);
    return 1;
}

int orelia_open(void) {
    char dbg[256];
    if (g_ready) return 1;
    /* Reuse existing handle if still valid */
    if (g_dev != INVALID_HANDLE_VALUE) {
        g_ready = 1;
        return 1;
    }
    g_dev = CreateFileW(L"\\\\.\\Steam64", GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (g_dev == INVALID_HANDLE_VALUE) {
        sprintf_s(dbg, sizeof(dbg), "[ORELIA] open failed: %lu", GetLastError());
        orelia_log(dbg); return 0;
    }
    g_pdioc = (fNtDIOC)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtDeviceIoControlFile");
    if (!g_pdioc) { CloseHandle(g_dev); g_dev = INVALID_HANDLE_VALUE; return 0; }
    g_ready = 1;
    orelia_log("[ORELIA] device opened (Steam64)");
    return 1;
}

void orelia_close(void) {
    /* Keep handle alive across target-lost cycles */
    g_ready = 0;
}

int orelia_ready(void) { return g_ready && g_dev != INVALID_HANDLE_VALUE; }

int orelia_attach(unsigned long pid) {
    char dbg[256];
    if (!g_ready) return 0;
    if (pid == g_pid && g_eprocess) {
        g_ready = 1; return 1;
    }

    /* Open process handle (needed for read context) */
    ORELIA_COMMAND cmd = {0};
    cmd.type = CMD_OPEN_PROCESS;
    cmd.data.pid = pid;
    if (!send_cmd_always(&cmd) || cmd.status < 0) {
        orelia_log("[ORELIA] open_process failed");
    }

    /* Get EPROCESS */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_GET_EPROCESS;
    cmd.data.pid = pid;
    if (!send_cmd_always(&cmd) || cmd.status < 0 || !cmd.data.process) {
        orelia_log("[ORELIA] get_eprocess failed");
        return 0;
    }
    g_eprocess = cmd.data.process;
    g_pid = pid;

    /* Get base address */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_GET_BASE_ADDRESS;
    cmd.data.process = g_eprocess;
    if (!send_cmd_always(&cmd) || cmd.status < 0) {
        orelia_log("[ORELIA] get_base_address failed");
        return 0;
    }
    g_base = cmd.data.address;

    /* Get DTB */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_GET_DTB;
    cmd.data.process = g_eprocess;
    cmd.data.address = g_base;
    if (!send_cmd_always(&cmd) || cmd.status < 0) {
        orelia_log("[ORELIA] get_dtb failed");
    } else {
        g_dtb = cmd.data.address2;
    }

    /* Map process page tables into driver's paging cache */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_MAP_PROCESS_PTE;
    cmd.data.process = g_eprocess;
    cmd.data.address = g_base;
    if (!send_cmd_always(&cmd) || cmd.status < 0) {
        orelia_log("[ORELIA] map_process_pte failed");
    } else {
        orelia_log("[ORELIA] page tables mapped");
    }

    /* Get PEB */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_GET_PROCESS_PEB;
    cmd.data.pid = pid;
    cmd.data.process = g_eprocess;
    if (!send_cmd_always(&cmd) || cmd.status < 0) {
        orelia_log("[ORELIA] get_peb failed");
    } else {
        g_peb = (unsigned long long)cmd.data.peb;
    }

    sprintf_s(dbg, sizeof(dbg), "[ORELIA] attached pid=%lu eproc=%p base=0x%llX dtb=0x%llX peb=0x%llX",
        (unsigned long)pid, g_eprocess, g_base, g_dtb, g_peb);
    orelia_log(dbg);
    return 1;
}

unsigned long long orelia_peb(void) { return g_peb; }

int orelia_read(unsigned long long va, void* out, unsigned long n) {
    if (!g_ready || !g_eprocess || !out || !n) return 0;
    unsigned char* dst = (unsigned char*)out;
    unsigned long done = 0;
    while (done < n) {
        unsigned long page_left = 0x1000 - (unsigned long)(va & 0xFFF);
        unsigned long chunk = (n - done < page_left) ? n - done : page_left;

        /* Step 1: check if VA is translatable (safe, no physical access) */
        ORELIA_COMMAND tcmd = {0};
        tcmd.type = CMD_TRANSLATE_LINEAR;
        tcmd.data.process = g_eprocess;
        tcmd.data.address = va;
        send_cmd_always(&tcmd);

        if (!tcmd.data.address2) {
            /* Page not mapped — try map_process_pte and retry translate */
            ORELIA_COMMAND mcmd = {0};
            mcmd.type = CMD_MAP_PROCESS_PTE;
            mcmd.data.process = g_eprocess;
            mcmd.data.address = va & ~0xFFFULL;
            send_cmd_always(&mcmd);

            memset(&tcmd, 0, sizeof(tcmd));
            tcmd.type = CMD_TRANSLATE_LINEAR;
            tcmd.data.process = g_eprocess;
            tcmd.data.address = va;
            send_cmd_always(&tcmd);

            if (!tcmd.data.address2) {
                /* Still can't translate — page genuinely not present */
                return 0;
            }
        }

        /* Step 2: translate succeeded, safe to read */
        ORELIA_COMMAND cmd = {0};
        cmd.type = CMD_READ_MEMORY;
        cmd.data.process = g_eprocess;
        cmd.data.pid = g_pid;
        cmd.data.address = va;
        cmd.data.buffer = dst + done;
        cmd.data.size = chunk;
        send_cmd_always(&cmd);  /* data written directly to dst+done */

        va += chunk;
        done += chunk;
    }
    return 1;
}

int orelia_read_batch(void* raw, int count) {
    if (!g_ready || !raw || count <= 0) return 0;
    typedef struct { unsigned long long addr; unsigned long size; void* dst; } ITEM;
    ITEM* items = (ITEM*)raw;
    int ok = 0;
    for (int i = 0; i < count; i++) {
        if (orelia_read(items[i].addr, items[i].dst, items[i].size)) ok++;
    }
    return ok;
}
