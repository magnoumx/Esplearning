#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#pragma pack(push, 1)
typedef struct {
    unsigned long pid; unsigned long pad1;
    unsigned long long address, address2;
    void* process;
    unsigned long long size;
    int new_prot, old_prot;
    void* buffer;
    void* peb;
    unsigned char apc[0x50];
} CMD_DATA;
typedef struct {
    unsigned long type, pad;
    CMD_DATA data;
    int completed; unsigned long pad2;
    unsigned long long timestamp;
    long status; unsigned long pad3;
} CMD;
#pragma pack(pop)

static HANDLE g_dev;
static void* g_eproc;
static unsigned long g_pid;

static void ioctl(CMD* c) {
    DWORD ret; DeviceIoControl(g_dev, 0, c, sizeof(*c), c, sizeof(*c), &ret, NULL);
}
static unsigned long long rd64(unsigned long long va) {
    unsigned long long v = 0;
    CMD c = {0}; c.type = 4; c.data.process = g_eproc; c.data.pid = g_pid;
    c.data.address = va; c.data.buffer = &v; c.data.size = 8;
    ioctl(&c); return v;
}

int main(void) {
    g_dev = CreateFileW(L"\\\\.\\Steam64", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (g_dev == INVALID_HANDLE_VALUE) { printf("No device\n"); return 1; }

    /* Find game */
    { HANDLE snap = CreateToolhelp32Snapshot(2, 0);
      PROCESSENTRY32W pe = {sizeof(pe)};
      if (Process32FirstW(snap, &pe)) do {
          if (wcsstr(pe.szExeFile, L"ROB RUN")) { g_pid = pe.th32ProcessID; break; }
      } while (Process32NextW(snap, &pe));
      CloseHandle(snap); }
    printf("PID: %lu\n", g_pid);

    CMD c = {0}; DWORD ret;
    /* open + eprocess + base + dtb + map_pte */
    c.type = 0; c.data.pid = g_pid; ioctl(&c);
    memset(&c,0,sizeof(c)); c.type = 6; c.data.pid = g_pid; ioctl(&c);
    g_eproc = c.data.process;
    memset(&c,0,sizeof(c)); c.type = 7; c.data.process = g_eproc; ioctl(&c);
    unsigned long long base = c.data.address;
    memset(&c,0,sizeof(c)); c.type = 14; c.data.process = g_eproc; c.data.address = base; ioctl(&c);
    memset(&c,0,sizeof(c)); c.type = 12; c.data.process = g_eproc; c.data.address = base; ioctl(&c);

    /* Get PEB → find UnityPlayer.dll */
    memset(&c,0,sizeof(c)); c.type = 3; c.data.pid = g_pid; c.data.process = g_eproc; ioctl(&c);
    unsigned long long peb = (unsigned long long)c.data.peb;
    
    /* Map PEB area */
    memset(&c,0,sizeof(c)); c.type = 12; c.data.process = g_eproc; c.data.address = peb; ioctl(&c);
    
    unsigned long long ldr = rd64(peb + 0x18);
    unsigned long long head = ldr + 0x10;
    unsigned long long cur = rd64(head);
    unsigned long long unity_base = 0;
    unsigned long unity_size = 0;

    for (int i = 0; i < 200 && cur && cur != head; i++) {
        /* Map each module entry */
        memset(&c,0,sizeof(c)); c.type = 12; c.data.process = g_eproc; c.data.address = cur; ioctl(&c);
        
        unsigned short blen = (unsigned short)rd64(cur + 0x58);
        unsigned long long bbuf = rd64(cur + 0x60);
        if (blen > 0 && blen < 512 && bbuf) {
            memset(&c,0,sizeof(c)); c.type = 12; c.data.process = g_eproc; c.data.address = bbuf; ioctl(&c);
            wchar_t name[256] = {0};
            unsigned long chars = (blen & 0xFFFF) / 2;
            if (chars > 255) chars = 255;
            /* Read name */
            CMD rc = {0}; rc.type = 4; rc.data.process = g_eproc; rc.data.pid = g_pid;
            rc.data.address = bbuf; rc.data.buffer = name; rc.data.size = chars * 2;
            ioctl(&rc);
            name[chars] = 0;
            if (wcsstr(name, L"UnityPlayer")) {
                unity_base = rd64(cur + 0x30);
                unity_size = (unsigned long)rd64(cur + 0x40);
                printf("UnityPlayer.dll base=0x%llX size=0x%X\n", unity_base, unity_size);
                break;
            }
        }
        cur = rd64(cur);
    }
    if (!unity_base) { printf("UnityPlayer not found\n"); CloseHandle(g_dev); return 1; }

    /* Map UnityPlayer area */
    memset(&c,0,sizeof(c)); c.type = 12; c.data.process = g_eproc; c.data.address = unity_base; ioctl(&c);

    /* Scan for GOM: read the old RVA and nearby offsets */
    printf("\nScanning GOM candidates around 0x2230000...\n");
    unsigned long long old_rva = 0x2230768;
    for (long long off = -0x10000; off <= 0x10000; off += 8) {
        unsigned long long rva = old_rva + off;
        if (rva + 8 > unity_size) continue;
        unsigned long long val = rd64(unity_base + rva);
        /* GOM pointer should be a heap address (0x1xxxx or 0x2xxxx range) */
        if (val > 0x10000 && val < 0x800000000000ULL && (val & 0xFFF) == 0) {
            /* Check if it looks like a GOM: first 8 bytes should be a pointer to a tagged object */
            unsigned long long first = rd64(val);
            if (first > 0x10000 && first < 0x800000000000ULL) {
                printf("  RVA 0x%llX -> 0x%llX -> 0x%llX (candidate)\n",
                    rva, val, first);
            }
        }
    }

    CloseHandle(g_dev);
    return 0;
}
