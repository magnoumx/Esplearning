#include <windows.h>
#include <stdio.h>
#pragma comment(lib, "advapi32.lib")
#define WDT_READ_DWORD 0x9C412400u
int main() {
    freopen("C:\\Users\\om466\\wdt_read_test.log","w",stdout);
    setvbuf(stdout,NULL,_IONBF,0);
    HANDLE h = CreateFileA("\\\\.\\__WDT__", GENERIC_READ|GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    printf("Device open: %s (err=%lu)\n", h!=INVALID_HANDLE_VALUE?"OK":"FAIL", GetLastError());
    if (h == INVALID_HANDLE_VALUE) return 1;
    // Test: read physical 0x1000
    for (int i = 0; i < 5; i++) {
        ULONG64 addr = 0x1000 * (i + 1);
        ULONG val = 0;
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, WDT_READ_DWORD, &addr, sizeof(addr), &val, sizeof(val), &ret, NULL);
        printf("phys 0x%llX => 0x%08X ok=%d ret=%lu\n", addr, val, ok, ret);
    }
    CloseHandle(h);
    return 0;
}
