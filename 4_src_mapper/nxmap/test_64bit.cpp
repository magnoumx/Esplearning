#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#pragma comment(lib, "advapi32.lib")

int main() {
    HANDLE h = CreateFileA("\\\\.\\RTCore64", GENERIC_READ|GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 1;

    printf("=== Testing 0x80002048 (64-bit read) with various sizes ===\n");
    /* The 32-bit read uses 8 bytes. 64-bit might use 12 or 16. */
    for (int sz = 12; sz <= 24; sz += 4) {
        uint8_t buf[32] = {0};
        /* Put 64-bit address at offset 0 */
        *(uint64_t*)(buf + 0) = 0x1000ULL;
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, 0x80002048, buf, sz, buf, sz, &ret, NULL);
        if (ok) {
            printf("  sz=%d: OK! ret=%lu\n", sz, ret);
            for (int i = 0; i < sz; i += 4)
                printf("    [%02X] 0x%08X\n", i, *(uint32_t*)(buf + i));
        }
    }

    /* Try with the address at different field widths */
    printf("\n=== Try 0x80002048 sz=16 with addr at offset 0 (64-bit) ===\n");
    {
        uint8_t buf[16] = {0};
        *(uint64_t*)(buf + 0) = 0x1000ULL;  /* 64-bit addr */
        *(uint32_t*)(buf + 8) = 4;           /* size */
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, 0x80002048, buf, 16, buf, 16, &ret, NULL);
        printf("  ok=%d err=%lu ret=%lu\n", ok, GetLastError(), ret);
        if (ok) for (int i = 0; i < 16; i += 4)
            printf("    [%02X] 0x%08X\n", i, *(uint32_t*)(buf + i));
    }

    /* Try layout: [addr64:8][value32:4] = 12 bytes */
    printf("\n=== Try 0x80002048 sz=12, [addr64][value32] ===\n");
    {
        uint8_t buf[12] = {0};
        *(uint64_t*)(buf + 0) = 0x1000ULL;
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, 0x80002048, buf, 12, buf, 12, &ret, NULL);
        printf("  ok=%d err=%lu ret=%lu\n", ok, GetLastError(), ret);
        if (ok) for (int i = 0; i < 12; i += 4)
            printf("    [%02X] 0x%08X\n", i, *(uint32_t*)(buf + i));
    }

    CloseHandle(h);
    return 0;
}
