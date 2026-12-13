/* rr_mem.c - NxPort IOCTL transport and target-module lookup.
 *
 * Open a device, load its session key and send bounded memory requests.
 * The module walker reads the target PEB and loader entries so callers can
 * locate DLLs independently of the main executable image.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "rr_mem.h"

#define MKCTL(f) ((ULONG)((0x29u << 16) | (0 << 14) | ((f) << 2) | 0))
#define IOCTL_READ  MKCTL(0x8A1u)
#define IOCTL_BASE  MKCTL(0x8A2u)
#define IOCTL_WRITE MKCTL(0x8A4u)
#define IOCTL_PEB   MKCTL(0x8A5u)   /* WM_IO_PEB: target PEB address. */

/* Request layout: key, size, pid, pad, address. Must match wm.h. */
#pragma pack(push, 1)
typedef struct { ULONG key; ULONG size; ULONG pid; ULONG pad; ULONGLONG address; } DRVCMD;
#pragma pack(pop)

typedef NTSTATUS (WINAPI* fNtCF)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK,
                                 PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
typedef NTSTATUS (WINAPI* fNtDIOC)(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID, PIO_STATUS_BLOCK,
                                   ULONG, PVOID, ULONG, PVOID, ULONG);

static HANDLE   g_dev    = NULL;
static ULONG    g_drvkey = 0;
static fNtDIOC  g_pdioc  = NULL;
static uint64_t g_peb    = 0;
/* Small-read status belongs to the calling thread: roster scanning and frame
 * sampling run concurrently and must not overwrite one another's result. */
static __declspec(thread) int g_ok = 0;

uint32_t g_rr_pid = 0;

static volatile long g_calls = 0;
static volatile long g_bytes = 0;
/* One IOCTL in flight at a time. The driver's read path attaches to the
 * target process on every request; concurrent requests from the reader
 * thread, the world sweep and the LOS raycasts wedged the device hard
 * enough that every subsequent call blocked in the kernel and the whole
 * log trail always ends right after an "aim re-pick"). Serializing costs
 * nothing at these sizes (requests are 8-64 KB, completion is
 * microseconds) and removes the concurrency the driver mishandles. */
static CRITICAL_SECTION g_ioctl_cs;
static int g_ioctl_cs_ready;
/* Called from rr_read/rr_read_batch before the first IOCTL; a plain flag
 * race would let two threads initialize the same CRITICAL_SECTION. */
static void ioctl_lock(void) {
    static LONG inited;
    if (!InterlockedCompareExchange(&inited, 1, 0)) {
        InitializeCriticalSection(&g_ioctl_cs);
        g_ioctl_cs_ready = 1;
    } else {
        while (!InterlockedCompareExchange((volatile LONG*)&g_ioctl_cs_ready, 0, 0)) SwitchToThread();
    }
    EnterCriticalSection(&g_ioctl_cs);
}
/* Watchdog counters: threads currently inside an IOCTL and how many
 * completed after >1 s. When the driver wedges, inflight pins at the
 * number of stuck threads and slow stops rising - that signature is
 * what separates a hung device from a slow one. */
static volatile LONG g_read_inflight;
static volatile LONG g_read_slow;
long rr_stat_inflight(void) { return g_read_inflight; }
long rr_stat_slow(void) { return g_read_slow; }

long rr_stat_calls(void) { return g_calls; }
long rr_stat_bytes(void) { return g_bytes; }
void rr_stat_reset(void) { g_calls = 0; g_bytes = 0; }

/* Device. */

static int open_device(void) {
    HMODULE nd = nx_ntdll_module();
    fNtCF pCF = (fNtCF)GetProcAddress(nd, "NtCreateFile");
    if (!pCF) return 0;
    /* Try higher-numbered device names first because repeated mappings can
     * create suffixed names. This does not verify the mapped image version.
     * Both names are probed: a driver mapped earlier in the boot keeps the
     * name it was built with, and a mapped image cannot be swapped out.
     */
    static const wchar_t* const names[] = { L"\\Device\\Qn7Svc", L"\\Device\\NxPort", L"\\Device\\WmPort" };
    const char* forced = getenv("RR_DEV");
    if (forced && *forced) {
        wchar_t ft[64]; int fi = 0;
        for (; forced[fi] && fi < 60; fi++) ft[fi] = (wchar_t)forced[fi];
        ft[fi] = 0;
        UNICODE_STRING un; OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK ios;
        un.Buffer = ft;
        un.Length = (USHORT)(fi * 2);
        un.MaximumLength = (USHORT)(un.Length + 2);
        InitializeObjectAttributes(&oa, &un, 0, NULL, NULL);
        HANDLE h = NULL;
        NTSTATUS st = pCF(&h, GENERIC_READ | GENERIC_WRITE, &oa, &ios, NULL, 0,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, NULL, 0);
        if (st >= 0) { g_dev = h; return 1; }
    }
    for (size_t t = 0; t < 3 && !g_dev; ++t)
    for (int n = 7; n >= 0 && !g_dev; n--) {
        wchar_t nt[64];
        const wchar_t* base = names[t];
        int i = 0;
        for (; base[i]; i++) nt[i] = base[i];
        nt[i++] = (wchar_t)(L'0' + n);
        nt[i] = 0;

        UNICODE_STRING un; OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK ios;
        un.Buffer = (PWSTR)nt;
        un.Length = (USHORT)(wcslen(nt) * 2);
        un.MaximumLength = (USHORT)(un.Length + 2);
        InitializeObjectAttributes(&oa, &un, 0, NULL, NULL);
        HANDLE h = NULL;
        NTSTATUS st = pCF(&h, GENERIC_READ | GENERIC_WRITE, &oa, &ios, NULL, 0,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, NULL, 0);
        if (st >= 0 && h) g_dev = h;
    }
    if (g_dev) return 1;
    /* Fall back to the Win32 names in case the symlink is present but the
     * \Device\ path was shadowed by a previous mapping. */
    static const char* const links[] = { "\\\\.\\Qn7Svc", "\\\\.\\NxPort", "\\\\.\\WmPort" };
    for (size_t t = 0; t < 3 && !g_dev; ++t) {
        HANDLE h = CreateFileA(links[t], GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) g_dev = h;
    }
    /* The DOS aliases are per-instance when the driver is mapped: with the
     * Symlink registry switch off, only \\.\WmPort0..7 exist, never the bare
     * name. Without this loop a mapped driver looked "unavailable" while a
     * plain CreateFile on the indexed name succeeded.
     */
    static const char* const bases[] = { "Qn7Svc", "NxPort", "WmPort" };
    for (size_t t = 0; t < 3 && !g_dev; ++t) {
        for (int n = 7; n >= 0 && !g_dev; --n) {
            char nm[32];
            _snprintf_s(nm, sizeof nm, _TRUNCATE, "\\\\.\\%s%d", bases[t], n);
            HANDLE h = CreateFileA(nm, GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            if (h != INVALID_HANDLE_VALUE) g_dev = h;
        }
    }
    return g_dev != NULL && g_dev != INVALID_HANDLE_VALUE;
}

static int load_key(void) {
    HKEY hk = NULL;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SYSTEM\\Qn7Svc", 0, KEY_READ, &hk) != ERROR_SUCCESS || !hk) {
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SYSTEM\\NxPort", 0, KEY_READ, &hk) != ERROR_SUCCESS || !hk)
            return 0;
    }
    DWORD v = 0, sz = sizeof(v), ty = 0;
    LONG r = RegQueryValueExA(hk, "Key", NULL, &ty, (LPBYTE)&v, &sz);
    RegCloseKey(hk);
    if (r != ERROR_SUCCESS || !v) return 0;
    g_drvkey = v;
    return 1;
}

/* The driver derives its session key from the boot id and publishes it. An
 * aborted mapper run can overwrite the registry value with a key that belongs
 * to an image which never created its device, leaving the live driver with a
 * key no client knows: every read then fails silently and the overlay shows no
 * game data. Derive the same key locally and verify before trusting either. */
static ULONG rr_mix(ULONG seed) {
    ULONGLONG z = (ULONGLONG)seed + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    return (ULONG)(z ^ (z >> 32));
}

static ULONG compute_key(void) {
    HKEY hk = NULL;
    DWORD boot = 0, sz = sizeof(boot), ty = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
        "SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters",
        0, KEY_READ, &hk) == ERROR_SUCCESS && hk) {
        RegQueryValueExA(hk, "BootId", NULL, &ty, (LPBYTE)&boot, &sz);
        RegCloseKey(hk);
    }
    if (!boot) return 0;
    ULONG k = rr_mix(boot ^ 0x5D3A17C9UL);
    return k ? k : 0x6C2D91E7UL;
}

/* Prove a key authenticates by reading one word of this process. */
static int verify_key(ULONG key) {
    if (!g_dev || !g_pdioc || !key) return 0;
    volatile uint32_t probe = 0x5A5A1234u;
    DRVCMD c;
    c.key = key;
    c.size = sizeof(probe);
    c.pid = GetCurrentProcessId();
    c.pad = 0;
    c.address = (ULONG_PTR)&probe;
    uint32_t out = 0;
    IO_STATUS_BLOCK ios;
    memset(&ios, 0, sizeof(ios));
    NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, IOCTL_READ,
                          &c, (ULONG)sizeof(c), &out, (ULONG)sizeof(out));
    return st >= 0 && ios.Information == sizeof(out) && out == probe;
}

int rr_drv_open(void) {
    if (g_dev && g_pdioc && g_drvkey) return 1;  /* already open */
    if (!open_device()) return 0;
    g_pdioc = (fNtDIOC)GetProcAddress(nx_ntdll_module(), "NtDeviceIoControlFile");
    if (!g_pdioc) { rr_drv_close(); return 0; }
    ULONG derived = compute_key();
    if (!load_key()) {
        if (!derived) { rr_drv_close(); return 0; }
        g_drvkey = derived;
        return 1;
    }
    if (derived && derived != g_drvkey && !verify_key(g_drvkey) && verify_key(derived))
        g_drvkey = derived;
    return 1;
}

void rr_drv_close(void) {
    if (g_dev) { CloseHandle(g_dev); g_dev = NULL; }
    g_pdioc = NULL;
    g_peb = 0;
    g_ok = 0;
}

int rr_drv_live(void) { return g_ok; }

int rr_drv_ready(void) { return (g_dev && g_pdioc && g_drvkey) ? 1 : 0; }

/* Veil (process list). */

#define IOCTL_VEIL MKCTL(0x8A8u)

#pragma pack(push, 1)
typedef struct { ULONG key; ULONG pid; ULONG action; ULONG pad; } VEIL_REQ;
#pragma pack(pop)

int rr_drv_hide_process(uint32_t pid, int hide) {
    if (!g_dev || !g_pdioc || !pid) return 0;
    VEIL_REQ r;
    r.key = g_drvkey;
    r.pid = pid;
    r.action = hide ? 1 : 0;   /* driver: non-zero = unlink, 0 = relink */
    r.pad = 0;
    uint64_t dummy = 0;
    IO_STATUS_BLOCK ios;
    memset(&ios, 0, sizeof(ios));
    NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, IOCTL_VEIL,
                          &r, (ULONG)sizeof(r), &dummy, (ULONG)sizeof(dummy));
    g_calls++;
    /* An image that predates this IOCTL answers STATUS_INVALID_PARAMETER /
     * STATUS_INVALID_DEVICE_REQUEST, which lands here as a failure. */
    return st >= 0;
}


/* Mouse. */

#define IOCTL_MOUSE MKCTL(0x8AEu)

#pragma pack(push, 1)
typedef struct { ULONG key; LONG dx; LONG dy; USHORT buttons; USHORT wheel; } MOUSE_REQ;
#pragma pack(pop)

/* Feed one mouse packet through the driver's class callback.
 *
 * Games that filter synthetic input drop SendInput because each packet carries
 * the injected flag; a packet pushed through the mouse class driver does not.
 * Returns 1 when the driver accepted it.
 *
 * dx/dy are counts, so the caller converts its pixel error using the same
 * sensitivity it would use for SendInput.
 */
int rr_drv_mouse_move(int dx, int dy, int buttons, int wheel) {
    MOUSE_REQ r;
    IO_STATUS_BLOCK ios;

    if (!g_dev || !g_pdioc) return 0;
    r.key = g_drvkey;
    r.dx = dx;
    r.dy = dy;
    r.buttons = (USHORT)(buttons & 7);
    r.wheel = (USHORT)(short)wheel;

    memset(&ios, 0, sizeof(ios));
    NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, IOCTL_MOUSE,
                          &r, (ULONG)sizeof(r), &r, (ULONG)sizeof(r));
    return st >= 0;
}

/* Region. */
/* Allocate in the target. */

#define IOCTL_ALLOC MKCTL(0x8A9u)

#pragma pack(push, 1)
typedef struct { ULONG key; ULONG pid; ULONG protect; ULONG pad; ULONGLONG size; } ALLOC_REQ;
#pragma pack(pop)

/* Request a private allocation in the target through the driver.
 * Return 1 on success and store the address in *out.
 */
int rr_drv_alloc_remote(uint32_t pid, size_t size, uint32_t protect, uint64_t* out) {
    ALLOC_REQ r;
    uint64_t result = 0;
    IO_STATUS_BLOCK ios;

    if (out) *out = 0;
    if (!g_dev || !g_pdioc || !pid || size == 0 || size > 0x2000000u) return 0;
    if (!out) return 0;

    r.key = g_drvkey;
    r.pid = pid;
    r.protect = protect;
    r.pad = 0;
    r.size = size;

    memset(&ios, 0, sizeof(ios));
    {
        NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, IOCTL_ALLOC,
                              &r, (ULONG)sizeof(r), &result, (ULONG)sizeof(result));
        if (st < 0 || ios.Information != sizeof(result) || !result) return 0;
    }
    *out = result;
    return 1;
}

/* Thread context (read). */

#define IOCTL_CONTEXT MKCTL(0x8ADu)

#pragma pack(push, 1)
typedef struct { ULONG key; ULONG tid; } CTX_REQ;
typedef struct { ULONG tid; ULONG ok; ULONGLONG rflags, rbp, rsp, rip; } REGS_WIRE;
#pragma pack(pop)

/* Read a thread context through the driver without requesting suspension
 * or modification. Return 0 on success and fill *out.
 */
long rr_drv_get_context(uint32_t thread_id, RR_THREAD_CTX* out) {
    CTX_REQ q;
    REGS_WIRE wire;
    IO_STATUS_BLOCK ios;

    if (out) memset(out, 0, sizeof(*out));
    if (!g_dev || !g_pdioc || !thread_id || !out) return -1;

    q.key = g_drvkey;
    q.tid = thread_id;

    memset(&wire, 0, sizeof(wire));
    memset(&ios, 0, sizeof(ios));
    {
        NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, IOCTL_CONTEXT,
                              &q, (ULONG)sizeof(q), &wire, (ULONG)sizeof(wire));
        if (st < 0) return (long)st;
        if (ios.Status < 0) return (long)ios.Status;
        if (ios.Information != sizeof(wire)) return -1;
    }
    out->rip = wire.rip;
    out->rsp = wire.rsp;
    out->rbp = wire.rbp;
    out->rflags = wire.rflags;
    out->tid = wire.tid;
    out->ok = wire.ok;
    return 0;
}

int rr_query_region(uint64_t addr, RR_REGION* out) {
    if (!out) return 0;
    /* The mapped Qn7Svc image does not implement the VAD query IOCTL
     * (MKCTL 0x8A6), which left the region list empty (status reg=0) and hid
     * the BattleEntitiesUpdater view chain. VirtualQueryEx gives the same
     * committed ranges through a query-only handle. */
    {
        static HANDLE qh;
        static DWORD qpid;
        if (qpid != g_rr_pid) {
            if (qh) { CloseHandle(qh); qh = NULL; }
            qpid = g_rr_pid;
            if (qpid) qh = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, qpid);
        }
        if (qh) {
            MEMORY_BASIC_INFORMATION mbi;
            if (VirtualQueryEx(qh, (LPCVOID)(uintptr_t)addr, &mbi, sizeof mbi)) {
                out->state = (uint32_t)mbi.State;
                out->protect = mbi.Protect;
                out->type = mbi.Type;
                out->base = (uint64_t)(uintptr_t)mbi.BaseAddress;
                out->size = (uint64_t)mbi.RegionSize;
                return 1;
            }
        }
    }
    if (!g_dev || !g_pdioc) return 0;
    DRVCMD c;
    c.key = g_drvkey;
    c.size = 0;
    c.pid = g_rr_pid;
    c.pad = 0;
    c.address = (ULONG_PTR)addr;
    uint8_t buf[32];
    memset(buf, 0, sizeof(buf));
    IO_STATUS_BLOCK ios;
    memset(&ios, 0, sizeof(ios));
    NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, MKCTL(0x8A6u),
                          &c, (ULONG)sizeof(c), buf, (ULONG)sizeof(buf));
    g_calls++;
    if (st < 0 || ios.Information < 32) return 0;
    memcpy(&out->state, buf + 0, 4);
    memcpy(&out->protect, buf + 4, 4);
    memcpy(&out->type, buf + 8, 4);
    memcpy(&out->base, buf + 16, 8);
    memcpy(&out->size, buf + 24, 8);
    return 1;
}

/* Batch. */
#define IOCTL_BATCH MKCTL(0x8A7u)
#define BATCH_MAX   64

#pragma pack(push, 1)
typedef struct {
    uint32_t offset;
    uint32_t size;
    uint64_t address;
} BATCH_ITEM;

typedef struct {
    uint32_t   key;
    uint32_t   count;
    uint32_t   total;
    uint32_t   pid;
    BATCH_ITEM items[BATCH_MAX];
} BATCH_REQ;
#pragma pack(pop)

long g_batch_status = 0, g_batch_info = 0, g_batch_expected = 0;
int rr_read_batch(RR_RD_REQ* items, int n) {
    size_t total = 0;
    int head = 0;
    size_t acc = 0;
    int a, b;

    if (!g_dev || !g_pdioc || !items || n <= 0 || n > BATCH_MAX) return 0;

    for (int i = 0; i < n; i++) total += items[i].size;
    if (total == 0) return 0;

    /* Split batches that exceed the driver reply budget. Each returned item
     * status must still be checked before its bytes are used.
     */
    if (total > 0xF000u) {
        while (head < n && acc + items[head].size <= 0xF000u) acc += items[head].size, head++;
        if (head == 0) return 0;                 /* one item is over budget */
        if (head == n) return 0;                 /* Guard against a recursive split that makes no progress. */
        a = rr_read_batch(items, head);
        b = rr_read_batch(items + head, n - head);
        if (a < 0 && b < 0) return -1;
        return (a > 0 ? a : 0) + (b > 0 ? b : 0);
    }

    ioctl_lock();
    size_t need = total + (size_t)n;
    if (need < sizeof(BATCH_REQ)) need = sizeof(BATCH_REQ);
    uint8_t* buf = (uint8_t*)malloc(need);
    if (!buf) { LeaveCriticalSection(&g_ioctl_cs); return 0; }
    memset(buf, 0, need);

    BATCH_REQ* req = (BATCH_REQ*)buf;
    req->key = g_drvkey;
    req->count = (uint32_t)n;
    req->total = 0;
    req->pid = g_rr_pid;
    uint32_t off = 0;
    for (int i = 0; i < n; i++) {
        req->items[i].address = items[i].addr;
        req->items[i].size = items[i].size;
        req->items[i].offset = off;
        off += items[i].size;
    }
    req->total = off;

    IO_STATUS_BLOCK ios;
    memset(&ios, 0, sizeof(ios));
    NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, IOCTL_BATCH,
                          buf, (ULONG)sizeof(BATCH_REQ),
                          buf, (ULONG)need);
    g_calls++;

    /* Expect total data bytes followed by count status bytes. Treat another
     * reply size as incompatible and let the caller use individual reads.
     */
    if (st < 0 || ios.Information != off + (ULONG)n) {
        free(buf);
        LeaveCriticalSection(&g_ioctl_cs);
        return -1;
    }

    const uint8_t* flags = buf + off;
    uint32_t dataOff = 0;
    int ok = 0;
    for (int i = 0; i < n; i++) {
        if (flags[i]) {
            memcpy(items[i].dst, buf + dataOff, items[i].size);
            ok++;
        }
        dataOff += items[i].size;
    }
    g_bytes += (long)off;
    free(buf);
    LeaveCriticalSection(&g_ioctl_cs);
    return ok > 0 ? ok : -1;
}

/* Read. */

int rr_read(uint64_t addr, void* out, size_t n) {
    if (!g_dev || !g_pdioc || !out || n == 0 || n > 0x10000u) return 0;
    /* The live driver image accepts small single reads; a larger buffer
     * fails as a whole. Chunk so every caller (bulk scans included) works. */
    if (n > 0x200) {
        uint8_t* p = (uint8_t*)out; size_t off = 0;
        while (off < n) {
            size_t k = n - off > 0x200 ? 0x200 : n - off;
            if (!rr_read(addr + off, p + off, k)) return 0;
            off += k;
        }
        return 1;
    }
    ioctl_lock();
    DWORD t0 = GetTickCount();
    InterlockedIncrement(&g_read_inflight);
    DRVCMD c;
    c.size = n;
    c.pid = g_rr_pid;
    c.pad = 0;
    c.address = (ULONG_PTR)addr;
    IO_STATUS_BLOCK ios;
    memset(&ios, 0, sizeof(ios));
    NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, IOCTL_READ,
                          &c, (ULONG)sizeof(c), out, (ULONG)n);
    InterlockedDecrement(&g_read_inflight);
    if (GetTickCount() - t0 > 1000) InterlockedIncrement(&g_read_slow);
    g_calls++;
    g_bytes += (long)n;
    if (st >= 0 && ios.Information == n) {
        g_ok = 1;
        LeaveCriticalSection(&g_ioctl_cs);
        return 1;
    }
    LeaveCriticalSection(&g_ioctl_cs);
    /* The running driver image's single-read IOCTL rejects
     * transfers its own batch path completes (proven live by
     * --writetest: write accepted, read back rejected, 64x4KB
     * batch matched). Fall back to a one-item batch so callers
     * that go through rr_read/rr_u32/rr_u64 keep working
     * against that image. */
    RR_RD_REQ one;
    one.addr = addr;
    one.dst = out;
    one.size = (uint32_t)n;
    return rr_read_batch(&one, 1) > 0;
}

int rr_write(uint64_t addr, const void* in, size_t n) {
    if (!g_dev || !g_pdioc || !in || n == 0 || n > 0x10000u) return 0;
    size_t total = sizeof(DRVCMD) + n;
    uint8_t* buf = (uint8_t*)malloc(total);
    if (!buf) return 0;
    DRVCMD* c = (DRVCMD*)buf;
    c->key = g_drvkey;
    c->size = n;
    c->pid = g_rr_pid;
    c->pad = 0;
    c->address = (ULONG_PTR)addr;
    memcpy(buf + sizeof(DRVCMD), in, n);
    uint64_t dummy = 0;
    IO_STATUS_BLOCK ios;
    memset(&ios, 0, sizeof(ios));
    NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, IOCTL_WRITE,
                          buf, (ULONG)total, &dummy, (ULONG)sizeof(dummy));
    free(buf);
    g_calls++;
    g_bytes += (long)n;
    return st >= 0;
}

int rr_ok(void) { return g_ok; }

uint64_t rr_u64(uint64_t a) { uint64_t v = 0; g_ok = 0; rr_read(a, &v, 8); return v; }
uint32_t rr_u32(uint64_t a) { uint32_t v = 0; g_ok = 0; rr_read(a, &v, 4); return v; }
int32_t  rr_i32(uint64_t a) { int32_t  v = 0; g_ok = 0; rr_read(a, &v, 4); return v; }
float    rr_f32(uint64_t a) { float    v = 0; g_ok = 0; rr_read(a, &v, 4); return v; }

/* Process. */

typedef struct _RR_PE32 { DWORD dwSize, cntUsage, th32ProcessID; ULONG_PTR th32DefaultHeapID;
    DWORD th32ModuleID, cntThreads, th32ParentProcessID; LONG pcPriClassBase; DWORD dwFlags;
    CHAR szExeFile[MAX_PATH]; } RR_PE32;

int rr_process_visible(uint32_t pid) {
    if (!pid) return 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return -1;
    RR_PE32 e;
    e.dwSize = sizeof(e);
    typedef BOOL (WINAPI* F)(HANDLE, RR_PE32*);
    F first = (F)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Process32First");
    F next  = (F)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Process32Next");
    int found = 0;
    if (first && first(snap, &e)) {
        do {
            if (e.th32ProcessID == pid) { found = 1; break; }
        } while (next && next(snap, &e));
    }
    CloseHandle(snap);
    return found;
}

static uint32_t g_forced_pid = 0;

void rr_force_pid(uint32_t pid) { g_forced_pid = pid; }

int rr_attach(const char* exe_name) {
    if (g_forced_pid) { g_rr_pid = g_forced_pid; return 1; }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    RR_PE32 e;
    e.dwSize = sizeof(e);
    typedef BOOL (WINAPI* F)(HANDLE, RR_PE32*);
    F first = (F)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Process32First");
    F next  = (F)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Process32Next");
    int found = 0;
    if (first && first(snap, &e)) {
        do {
            if (!_stricmp(e.szExeFile, exe_name)) { g_rr_pid = e.th32ProcessID; found = 1; break; }
        } while (next && next(snap, &e));
    }
    CloseHandle(snap);
    return found;
}

static int ioctl_ptr(ULONG code, uint64_t* out) {
    if (!g_dev || !g_pdioc) return 0;
    DRVCMD c;
    c.key = g_drvkey;
    c.size = 0;
    c.pid = g_rr_pid;
    c.pad = 0;
    c.address = 0;
    IO_STATUS_BLOCK ios;
    memset(&ios, 0, sizeof(ios));
    *out = 0;
    NTSTATUS st = g_pdioc(g_dev, NULL, NULL, NULL, &ios, code, &c, (ULONG)sizeof(c),
                          out, (ULONG)sizeof(uint64_t));
    return st >= 0 && ios.Information == sizeof(uint64_t) && *out != 0;
}

uint64_t rr_image_base(void) {
    uint64_t b = 0;
    return ioctl_ptr(IOCTL_BASE, &b) ? b : 0;
}

uint64_t rr_peb(void) {
    uint64_t b = 0;
    if (g_peb) return g_peb;
    if (ioctl_ptr(IOCTL_PEB, &b)) g_peb = b;
    return g_peb;
}

/* Windows x64 PEB/LDR offsets used by this reader. Verify on other builds:
 *   PEB +0x10: ImageBaseAddress; +0x18: Ldr
 *   LDR +0x10: InLoadOrderModuleList head
 *   Entry +0x00: Flink; +0x30: DllBase; +0x40: SizeOfImage
 *   Entry +0x58: BaseDllName (counted UNICODE_STRING).
 */
#define PL(v) ((v) >= 0x10000ULL && (v) < 0x00007FFFFFFFFFFFULL)

int rr_module(const char* name, uint64_t* base, uint32_t* size) {
    *base = 0;
    if (size) *size = 0;
    uint64_t peb = rr_peb();
    if (!peb) return 0;

    uint64_t ldr = rr_u64(peb + 0x18);
    if (!PL(ldr)) return 0;
    uint64_t head = ldr + 0x10;
    uint64_t cur  = rr_u64(head);
    if (!PL(cur)) return 0;

    wchar_t want[64];
    MultiByteToWideChar(CP_ACP, 0, name, -1, want, 64);
    size_t want_len = wcslen(want);

    for (int i = 0; i < 512; i++) {
        if (cur == head || !PL(cur)) break;

        /* BaseDllName is a UNICODE_STRING at entry+0x58 */
        USHORT blen = (USHORT)rr_u32(cur + 0x58);
        uint64_t bbuf = rr_u64(cur + 0x60);
        if (blen > 0 && blen < 512 && PL(bbuf)) {
            wchar_t got[256];
            size_t chars = blen / 2;
            if (chars > 255) chars = 255;
            if (rr_read(bbuf, got, chars * 2)) {
                got[chars] = 0;
                if (_wcsicmp(got, want) == 0) {
                    *base = rr_u64(cur + 0x30);
                    if (size) *size = rr_u32(cur + 0x40);
                    return PL(*base) ? 1 : 0;
                }
            }
        }
        /* A transient read failure of the flink aborts the whole walk and
         * turns "GameAssembly.dll is loaded" into "missed" (seen live: the
         * walk logged 5 entries, stopped, and module discovery reported the
         * game image as not found while the game was running a match). Retry
         * the link a few times before giving up. */
        uint64_t next = rr_u64(cur);
        for (int r = 0; !PL(next) && r < 3; r++) { Sleep(2); next = rr_u64(cur); }
        cur = next;
    }
    return 0;
}

/* Scan. */

int rr_modules(char* names, uint64_t* bases, uint32_t* sizes, int max) {
    if (!names || !bases || max <= 0) return 0;
    uint64_t peb = rr_peb();
    if (!peb) return 0;
    uint64_t ldr = rr_u64(peb + 0x18);
    if (!PL(ldr)) return 0;
    uint64_t head = ldr + 0x10;
    uint64_t cur = rr_u64(head);
    if (!PL(cur)) return 0;

    int n = 0;
    for (int i = 0; i < 512 && n < max; i++) {
        if (cur == head || !PL(cur)) break;
        USHORT blen = (USHORT)rr_u32(cur + 0x58);
        uint64_t bbuf = rr_u64(cur + 0x60);
        char* slot = names + (size_t)n * 64;
        slot[0] = 0;
        if (blen > 0 && blen < 512 && PL(bbuf)) {
            wchar_t got[256];
            size_t chars = blen / 2;
            if (chars > 255) chars = 255;
            if (rr_read(bbuf, got, chars * 2)) {
                got[chars] = 0;
                WideCharToMultiByte(CP_ACP, 0, got, -1, slot, 64, NULL, NULL);
            }
        }
        bases[n] = rr_u64(cur + 0x30);
        if (sizes) sizes[n] = rr_u32(cur + 0x40);
        if (slot[0]) n++;
        cur = rr_u64(cur);
    }
    return n;
}

int rr_scan(uint64_t start, uint64_t size, const uint8_t* pat, const char* mask,
            uint64_t* hits, int max_hits) {
    if (!size || !pat || !mask) return 0;
    size_t plen = strlen(mask);
    if (!plen || plen > 128 || size < plen) return 0;

    enum { CHUNK = 0x10000 };
    static uint8_t buf[CHUNK + 128];
    int found = 0;

    for (uint64_t off = 0; off + plen <= size; off += CHUNK) {
        size_t want = (size_t)((size - off) < CHUNK ? (size - off) : CHUNK);
        size_t read_n = want + plen - 1;
        if (read_n > sizeof(buf)) read_n = sizeof(buf);
        if (!rr_read(start + off, buf, read_n)) continue;

        for (size_t i = 0; i + plen <= read_n; i++) {
            size_t k = 0;
            for (; k < plen; k++) {
                if (mask[k] == 'x' && buf[i + k] != pat[k]) break;
            }
            if (k == plen) {
                if (found < max_hits) hits[found] = start + off + i;
                found++;
                if (found >= max_hits) return found;
            }
        }
    }
    return found;
}








/* --drvcheck support: report what the device layer actually sees. */
int rr_drv_diag(char* out, size_t cap) {
    if (!out || cap < 64) return 0;
    size_t used = 0;
    out[0] = 0;
    static const char* const links[] = {
        "\\\\.\\Qn7Svc", "\\\\.\\NxPort", "\\\\.\\WmPort",
        "\\\\.\\NxPort0", "\\\\.\\WmPort0",
        "\\\\.\\NxPort7", "\\\\.\\WmPort7",
        "\\\\.\\GLOBALROOT\\Device\\NxPort0",
        "\\\\.\\GLOBALROOT\\Device\\WmPort0"
    };
    for (size_t i = 0; i < sizeof links / sizeof links[0] && used + 96 < cap; ++i) {
        HANDLE h = CreateFileA(links[i], GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        DWORD err = (h == INVALID_HANDLE_VALUE) ? GetLastError() : 0;
        int n = _snprintf_s(out + used, cap - used, _TRUNCATE, "%-38s %s err=%lu\n",
                            links[i], h == INVALID_HANDLE_VALUE ? "fail" : "ok", (unsigned long)err);
        if (n < 0) break;
        used += (size_t)n;
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    {
        ULONG derived = compute_key();
        ULONG reg = 0;
        int have = load_key();
        if (have) reg = g_drvkey;
        int n = _snprintf_s(out + used, cap - used, _TRUNCATE,
                            "derived_key=%08lX registry_key=%08lX present=%d\n",
                            (unsigned long)derived, (unsigned long)reg, have);
        if (n > 0) used += (size_t)n;
    }
    return (int)used;
}
