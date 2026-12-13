#include <windows.h>
#include <stdio.h>
int main(void) {
    const char* names[] = {"\\\\.\\cpuz165", "\\\\.\\CPUZ", "\\\\.\\cpuz152", "\\\\.\\cpuz141", NULL};
    for (int i = 0; names[i]; i++) {
        HANDLE h = CreateFileA(names[i], GENERIC_READ|GENERIC_WRITE,
            FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            printf("OPENED: %s handle=0x%p\n", names[i], h);
            /* Test read physical memory IOCTL (CPU-Z uses 0x9C402428 for phys read) */
            struct { unsigned long long addr; unsigned long size; unsigned long long result; } req = {0x1000, 8, 0};
            DWORD ret = 0;
            /* CPU-Z IOCTL codes vary by version. Common: 0x9C402428, 0x9C402430 */
            BOOL ok = DeviceIoControl(h, 0x9C402428, &req, sizeof(req), &req, sizeof(req), &ret, NULL);
            printf("  Phys read test: ok=%d ret=%lu err=%lu data=0x%llX\n", ok, ret, ok?0:GetLastError(), req.result);
            CloseHandle(h);
        } else {
            printf("FAILED: %s err=%lu\n", names[i], GetLastError());
        }
    }
    return 0;
}
