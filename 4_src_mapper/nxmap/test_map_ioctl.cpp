#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#pragma comment(lib, "advapi32.lib")

int main() {
    HANDLE h = CreateFileA("\\\\.\\RTCore64", GENERIC_READ|GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("no device\n"); return 1; }

    /* 0x8000200C works with 8 bytes for reading a DWORD at a physical address.
     * Now let's find: what reads 1/2/4/8 bytes, and what's the write IOCTL. */
    
    /* Read physical 0x0 (should be the BDA/IVT area with known values) */
    printf("=== READ tests (0x8000200C) ===\n");
    for (uint64_t addr = 0; addr < 0x20; addr += 4) {
        uint32_t buf[2] = { (uint32_t)addr, 0 };
        DWORD ret = 0;
        DeviceIoControl(h, 0x8000200C, buf, 8, buf, 8, &ret, NULL);
        printf("  phys[0x%02llX] = 0x%08X\n", addr, buf[1]);
    }
    
    /* Try 0x80002010 as the write IOCTL */
    printf("\n=== Testing 0x80002010 as write (12 byte buf) ===\n");
    uint32_t wbuf[3] = { 0x1000, 0xDEADBEEF, 0 };  /* addr, value, pad */
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, 0x80002010, wbuf, 12, wbuf, 12, &ret, NULL);
    printf("  write: ok=%d err=%lu\n", ok, GetLastError());
    
    /* Verify the write */
    uint32_t rbuf[2] = { 0x1000, 0 };
    DeviceIoControl(h, 0x8000200C, rbuf, 8, rbuf, 8, &ret, NULL);
    printf("  readback: 0x%08X (expected 0xDEADBEEF)\n", rbuf[1]);
    
    /* Try other read sizes with different IOCTLs */
    printf("\n=== Mapping other IOCTLs ===\n");
    uint32_t codes[] = { 0x80002010, 0x80002014, 0x80002018, 0x8000201C, 0x80002020 };
    int csizes[] = { 8, 12, 16, 8, 12 };
    for (int i = 0; i < 5; i++) {
        uint8_t buf2[16] = {0};
        *(uint32_t*)buf2 = 0x1000;
        ret = 0;
        ok = DeviceIoControl(h, codes[i], buf2, csizes[i], buf2, csizes[i], &ret, NULL);
        printf("  0x%08X (sz=%d): ok=%d err=%lu ret=%lu data=", codes[i], csizes[i], ok, GetLastError(), ret);
        for (int j = 0; j < csizes[i]; j += 4)
            printf("0x%08X ", *(uint32_t*)(buf2 + j));
        printf("\n");
    }

    CloseHandle(h);
    return 0;
}
