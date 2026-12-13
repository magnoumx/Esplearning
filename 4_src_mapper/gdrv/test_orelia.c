#include <windows.h>
#include <stdio.h>
#include <tlhelp32.h>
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
    printf("sizeof CMD: %zu\n", sizeof(CMD));
    HANDLE h = CreateFileW(L"\\\\.\\Steam64", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("Cannot open: %lu\n", GetLastError()); return 1; }
    printf("Device opened!\n");

    /* Try get_eprocess (type=6) for a known PID */
    unsigned long game_pid = 0;
    /* Find ROB RUN PID */
    { HANDLE snap = CreateToolhelp32Snapshot(0x2, 0);
      PROCESSENTRY32W pe = {sizeof(pe)};
      if (Process32FirstW(snap, &pe)) do {
          if (wcsstr(pe.szExeFile, L"ROB RUN")) { game_pid = pe.th32ProcessID; break; }
      } while (Process32NextW(snap, &pe));
      CloseHandle(snap);
    }
    printf("Game PID: %lu\n", game_pid);
    if (!game_pid) { printf("Game not running\n"); CloseHandle(h); return 1; }

    /* Try IOCTL code 0 */
    CMD cmd = {0};
    cmd.type = 6; /* get_eprocess */
    cmd.data.pid = game_pid;
    DWORD ret = 0;
    printf("\nTrying IOCTL code 0...\n");
    BOOL ok = DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("  ok=%d ret=%lu err=%lu status=0x%lX process=%p\n",
        ok, ret, ok?0:GetLastError(), (long)cmd.status, cmd.data.process);

    /* Try IOCTL code 0x220000 (CTL_CODE FILE_DEVICE_UNKNOWN, 0, METHOD_BUFFERED) */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 6;
    cmd.data.pid = game_pid;
    printf("\nTrying IOCTL code 0x220000...\n");
    ok = DeviceIoControl(h, 0x220000, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("  ok=%d ret=%lu err=%lu status=0x%lX process=%p\n",
        ok, ret, ok?0:GetLastError(), (long)cmd.status, cmd.data.process);

    /* Try IOCTL code 0x222000 */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 6;
    cmd.data.pid = game_pid;
    printf("\nTrying IOCTL code 0x222000...\n");
    ok = DeviceIoControl(h, 0x222000, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("  ok=%d ret=%lu err=%lu status=0x%lX process=%p\n",
        ok, ret, ok?0:GetLastError(), (long)cmd.status, cmd.data.process);

    /* Try with FILE_FLAG_OVERLAPPED like injector does */
    CloseHandle(h);
    h = CreateFileW(L"\\\\.\\Steam64", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("Cannot reopen with OVERLAPPED: %lu\n", GetLastError()); return 1; }
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 6;
    cmd.data.pid = game_pid;
    printf("\nTrying OVERLAPPED + IOCTL 0...\n");
    ok = DeviceIoControl(h, 0, &cmd, sizeof(cmd), &cmd, sizeof(cmd), &ret, NULL);
    printf("  ok=%d ret=%lu err=%lu status=0x%lX process=%p\n",
        ok, ret, ok?0:GetLastError(), (long)cmd.status, cmd.data.process);

    CloseHandle(h);
    return 0;
}
