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
int main(void) {
    HANDLE h = CreateFileW(L"\\\\.\\Steam64", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("No device\n"); return 1; }
    
    /* Find game */
    unsigned long gpid = 0;
    { HANDLE snap = CreateToolhelp32Snapshot(2, 0);
      PROCESSENTRY32W pe = {sizeof(pe)};
      if (Process32FirstW(snap, &pe)) do {
          if (wcsstr(pe.szExeFile, L"ROB RUN")) { gpid = pe.th32ProcessID; break; }
      } while (Process32NextW(snap, &pe));
      CloseHandle(snap);
    }
    printf("Game PID: %lu\n", gpid);
    if (!gpid) return 1;

    /* open_process */
    CMD cmd = {0}; DWORD ret;
    cmd.type = 0; cmd.data.pid = gpid;
    DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("open_process: st=0x%lX\n", (long)cmd.status);

    /* get_eprocess */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 6; cmd.data.pid = gpid;
    DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    void* eproc = cmd.data.process;
    printf("get_eprocess: st=0x%lX eproc=%p\n", (long)cmd.status, eproc);

    /* get_base_address */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 7; cmd.data.process = eproc;
    DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    unsigned long long base = cmd.data.address;
    printf("get_base: st=0x%lX base=0x%llX\n", (long)cmd.status, base);

    /* get_dtb */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 14; cmd.data.process = eproc; cmd.data.address = base;
    DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("get_dtb: st=0x%lX dtb=0x%llX\n", (long)cmd.status, cmd.data.address2);

    /* map_process_pte for base */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 12; cmd.data.process = eproc; cmd.data.address = base;
    DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("map_pte(base): st=0x%lX\n", (long)cmd.status);

    /* NOW try read_memory at base (should read MZ header) */
    unsigned char mz[16] = {0};
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 4; /* read_memory */
    cmd.data.process = eproc;
    cmd.data.pid = gpid;
    cmd.data.address = base;
    cmd.data.buffer = mz;
    cmd.data.size = 2;
    BOOL ok = DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("read(base): ok=%d st=0x%lX ret=%lu err=%lu mz=%02X%02X\n",
        ok, (long)cmd.status, ret, ok?0:GetLastError(), mz[0], mz[1]);

    /* Try map_pte for the PEB address first */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 3; cmd.data.pid = gpid; cmd.data.process = eproc;
    DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    unsigned long long peb = (unsigned long long)cmd.data.peb;
    printf("get_peb: st=0x%lX peb=0x%llX\n", (long)cmd.status, peb);

    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 12; cmd.data.process = eproc; cmd.data.address = peb;
    DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("map_pte(peb): st=0x%lX\n", (long)cmd.status);

    /* Read PEB+0x18 (Ldr) */
    unsigned long long ldr = 0;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 4;
    cmd.data.process = eproc;
    cmd.data.pid = gpid;
    cmd.data.address = peb + 0x18;
    cmd.data.buffer = &ldr;
    cmd.data.size = 8;
    ok = DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("read(peb+18): ok=%d st=0x%lX ldr=0x%llX\n", ok, (long)cmd.status, ldr);

    CloseHandle(h);
    return 0;
}
