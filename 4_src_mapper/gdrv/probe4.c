#include <windows.h>
#include <stdio.h>
#pragma comment(lib, "advapi32.lib")
#define KSLD_IOCTL 0x222044
int main(void) {
    HANDLE dev = CreateFileW(L"\\\\.\\KslD", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (dev == INVALID_HANDLE_VALUE) { printf("Cannot open: %lu\n", GetLastError()); return 1; }
    
    /* Sub-cmd 0x08 with 8-byte input: try different PID formats */
    printf("=== Sub-cmd 0x08 — ZwOpenProcess ===\n");
    unsigned long pids[] = {4, 0, 8, 100, 1000};
    for (int p = 0; p < 5; p++) {
        /* Try: input = {sub_cmd(4), pid(4)} = 8 bytes */
        unsigned char in[8] = {};
        *(unsigned long*)in = 0x08;
        *(unsigned long*)(in+4) = pids[p];
        unsigned char out[256] = {};
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(dev, KSLD_IOCTL, in, 8, out, 256, &ret, NULL);
        printf("  PID=%lu: ok=%d ret=%lu err=%lu", pids[p], ok, (unsigned long)ret, ok?0:(unsigned long)GetLastError());
        if (ok && ret >= 8) {
            printf(" out[0..7]=0x%llX", *(unsigned long long*)out);
            if (ret >= 16) printf(" out[8..15]=0x%llX", *(unsigned long long*)(out+8));
            if (ret >= 24) printf(" out[16..23]=0x%llX", *(unsigned long long*)(out+16));
        }
        printf("\n");
    }
    
    /* Now try sub-cmd 0x01 with 8-byte input too */
    printf("\n=== Sub-cmd 0x01 with 8-byte input ===\n");
    {
        unsigned char in[8] = {};
        *(unsigned long*)in = 0x01;
        *(unsigned long*)(in+4) = 0;  /* maybe a size or phys addr */
        unsigned char out[4096] = {};
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(dev, KSLD_IOCTL, in, 8, out, 4096, &ret, NULL);
        printf("  ok=%d ret=%lu err=%lu\n", ok, (unsigned long)ret, ok?0:(unsigned long)GetLastError());
    }
    
    /* Try sub-cmd 0x07 (MmGetSystemRoutineAddress) with 8 bytes */
    printf("\n=== Sub-cmd 0x07 ===\n");
    {
        unsigned char in[8] = {};
        *(unsigned long*)in = 0x07;
        unsigned char out[256] = {};
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(dev, KSLD_IOCTL, in, 8, out, 256, &ret, NULL);
        printf("  ok=%d ret=%lu err=%lu\n", ok, (unsigned long)ret, ok?0:(unsigned long)GetLastError());
    }

    CloseHandle(dev);
    return 0;
}
