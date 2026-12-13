#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#pragma comment(lib, "advapi32.lib")

int main() {
    HANDLE h = CreateFileA("\\\\.\\genericdrv", GENERIC_READ|GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("no device\n"); return 1; }
    
    printf("Device opened. Scanning IOCTLs...\n");
    
    /* AMI drivers typically use device type 0x8000 or FILE_DEVICE_UNKNOWN (0x22)
     * Scan both device types with function codes 0x800-0x820 */
    uint32_t device_types[] = { 0x00220000, 0x80000000, 0x9C400000 };
    int found = 0;
    
    for (int dt = 0; dt < 3; dt++) {
        for (uint32_t fn = 0; fn < 0x40; fn++) {
            for (int method = 0; method < 4; method++) {
                uint32_t ioctl = device_types[dt] | (fn << 2) | method;
                uint8_t buf[64] = {0};
                /* Put physical address and size in various layouts */
                *(uint64_t*)(buf + 0) = 0xFE000;
                *(uint32_t*)(buf + 8) = 0x1000;
                *(uint32_t*)(buf + 12) = 4;
                DWORD ret = 0;
                BOOL ok = DeviceIoControl(h, ioctl, buf, 16, buf, 64, &ret, NULL);
                if (ok && ret > 0) {
                    printf("FOUND: ioctl=0x%08X method=%d ret=%lu\n", ioctl, method, ret);
                    for (uint32_t j = 0; j < ret && j < 32; j += 4)
                        printf("  [%02X] 0x%08X\n", j, *(uint32_t*)(buf + j));
                    found++;
                    if (found > 5) goto done;
                }
            }
        }
    }
    
    /* Also try with larger device type range */
    for (uint32_t base = 0x80000000; base <= 0x80006000; base += 0x2000) {
        for (uint32_t fn = 0; fn < 0x20; fn++) {
            uint32_t ioctl = base | (fn << 2);
            uint8_t buf[64] = {0};
            *(uint64_t*)(buf + 0) = 0xFE000;
            *(uint32_t*)(buf + 8) = 0x1000;
            DWORD ret = 0;
            if (DeviceIoControl(h, ioctl, buf, 16, buf, 64, &ret, NULL) && ret > 0) {
                printf("FOUND: ioctl=0x%08X ret=%lu\n", ioctl, ret);
                for (uint32_t j = 0; j < ret && j < 32; j += 4)
                    printf("  [%02X] 0x%08X\n", j, *(uint32_t*)(buf + j));
                found++;
            }
        }
    }

done:
    if (!found) printf("No working IOCTLs found with 16-byte buffer\n");
    
    /* Try with different buffer sizes */
    printf("\n=== Trying 8-byte input ===\n");
    for (uint32_t base = 0x00220000; base <= 0x80002000; base += (base < 0x230000 ? 0x2000 : 0x7FFD0000)) {
        for (uint32_t fn = 0; fn < 0x20; fn++) {
            uint32_t ioctl = base | (fn << 2);
            uint8_t buf[64] = {0};
            *(uint64_t*)(buf + 0) = 0xFE000;
            DWORD ret = 0;
            if (DeviceIoControl(h, ioctl, buf, 8, buf, 64, &ret, NULL) && ret > 0) {
                printf("FOUND: ioctl=0x%08X ret=%lu\n", ioctl, ret);
                for (uint32_t j = 0; j < ret && j < 32; j += 4)
                    printf("  [%02X] 0x%08X\n", j, *(uint32_t*)(buf + j));
            }
        }
    }

    CloseHandle(h);
    return 0;
}
