#include <windows.h>
#include <stdio.h>
#pragma comment(lib, "advapi32.lib")
#define RTCORE_IOCTL_READ 0x80002048u
#pragma pack(push, 1)
typedef struct { ULONG_PTR Pad0; ULONG_PTR Pad1; ULONG64 Address; ULONG Pad2; ULONG Size; ULONG Value; ULONG Pad3; ULONG_PTR Pad4; ULONG_PTR Pad5; } RTCORE_BUFFER;
#pragma pack(pop)
int main() {
    freopen("C:\\Users\\om466\\rtcore_test.log","w",stdout);
    setvbuf(stdout,NULL,_IONBF,0);
    HANDLE h = CreateFileA("\\\\.\\RTCore64", GENERIC_READ|GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("Cannot open RTCore64: %lu\n", GetLastError()); return 1; }
    printf("RTCore64 opened\n");
    ULONG64 addrs[] = { 0x1000, 0xFFFE0000ULL, 0x100000, 0x200000 };
    for (int i = 0; i < 4; i++) {
        RTCORE_BUFFER buf = {0};
        buf.Address = addrs[i]; buf.Size = 4;
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, RTCORE_IOCTL_READ, &buf, sizeof buf, &buf, sizeof buf, &ret, NULL);
        printf("phys 0x%llX => 0x%08X ok=%d ret=%lu err=%lu\n", addrs[i], buf.Value, ok, ret, GetLastError());
    }
    CloseHandle(h);
    return 0;
}
