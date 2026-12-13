#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#pragma comment(lib, "advapi32.lib")

int main() {
    HANDLE h = CreateFileA("\\\\.\\RTCore64", GENERIC_READ|GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("no device\n"); return 1; }

    /* Scan all IOCTL codes that appeared in the binary */
    uint32_t ioctls[] = {
        0x8000200C, 0x80002010, 0x80002014, 0x80002018, 0x8000201C,
        0x80002020, 0x80002024, 0x80002028, 0x8000202C, 0x80002030,
        0x80002034, 0x80002038, 0x8000203C, 0x80002040, 0x80002044,
        0x80002048, 0x8000204C, 0x80002050
    };
    int sizes[] = { 8, 12, 16, 20, 24, 28, 32, 36, 40, 48, 56, 64, 72 };

    for (int c = 0; c < sizeof(ioctls)/sizeof(ioctls[0]); c++) {
        for (int s = 0; s < sizeof(sizes)/sizeof(sizes[0]); s++) {
            BYTE buf[128] = {0};
            /* Put address at various offsets */
            *(uint64_t*)(buf + 0) = 0x1000;
            *(uint32_t*)(buf + 8) = 4;
            *(uint64_t*)(buf + 16) = 0x1000;
            *(uint32_t*)(buf + 24) = 4;
            DWORD ret = 0;
            BOOL ok = DeviceIoControl(h, ioctls[c], buf, sizes[s], buf, sizes[s], &ret, NULL);
            if (ok) {
                printf("FOUND! ioctl=0x%08X size=%d ret=%lu\n", ioctls[c], sizes[s], ret);
                for (int i = 0; i < sizes[s]; i += 4)
                    printf("  [%02X] 0x%08X\n", i, *(uint32_t*)(buf + i));
                goto done;
            }
            DWORD err = GetLastError();
            if (err != 87) /* Not invalid parameter - interesting */
                printf("ioctl=0x%08X size=%d err=%lu\n", ioctls[c], sizes[s], err);
        }
    }
    printf("No working IOCTL found\n");
done:
    CloseHandle(h);
    return 0;
}
