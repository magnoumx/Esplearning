#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#pragma comment(lib, "advapi32.lib")

#pragma pack(push, 1)
struct BUF56 {
    ULONG_PTR f0;     /* 0x00 */
    ULONG_PTR f8;     /* 0x08 */
    ULONG64   addr;   /* 0x10 */
    ULONG     f18;    /* 0x18 */
    ULONG     size;   /* 0x1C */
    ULONG     value;  /* 0x20 */
    ULONG     f24;    /* 0x24 */
    ULONG_PTR f28;    /* 0x28 */
    ULONG_PTR f30;    /* 0x30 */
}; /* 56 = 0x38 */
#pragma pack(pop)

int main() {
    /* Try every possible access flag combination */
    struct { DWORD access; const char* name; } modes[] = {
        { GENERIC_READ | GENERIC_WRITE, "GEN_RW" },
        { FILE_READ_DATA | FILE_WRITE_DATA, "FILE_RW_DATA" },
        { FILE_ANY_ACCESS, "ANY_ACCESS(0)" },
        { MAXIMUM_ALLOWED, "MAX_ALLOWED" },
        { FILE_READ_DATA | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES, "RW+ATTR" },
        { 0xC0000000, "GENERIC_RW_ALT" },
    };
    
    for (int m = 0; m < 6; m++) {
        HANDLE h = CreateFileA("\\\\.\\RTCore64", modes[m].access, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) { printf("[%s] open failed %lu\n", modes[m].name, GetLastError()); continue; }
        
        BUF56 buf = {0};
        buf.addr = 0xFE000;  /* BIOS shadow area */
        buf.size = 4;
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, 0x80002048, &buf, sizeof buf, &buf, sizeof buf, &ret, NULL);
        printf("[%s] ioctl: ok=%d err=%lu val=0x%08X\n", modes[m].name, ok, GetLastError(), buf.value);
        
        /* Also try with just input (no output buffer) */
        buf = {0}; buf.addr = 0xFE000; buf.size = 4;
        ok = DeviceIoControl(h, 0x80002048, &buf, sizeof buf, NULL, 0, &ret, NULL);
        printf("[%s] no-out: ok=%d err=%lu\n", modes[m].name, ok, GetLastError());
        
        CloseHandle(h);
    }
    return 0;
}
