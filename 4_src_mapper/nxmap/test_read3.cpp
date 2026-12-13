#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#pragma comment(lib, "advapi32.lib")

#pragma pack(push, 1)
struct RTCORE_MEM {
    UCHAR  pad0[16];    /* 0x00-0x0F */
    UINT64 addr;        /* 0x10 */
    UCHAR  pad1[4];     /* 0x18 */
    UINT32 size;        /* 0x1C */
    UINT32 value;       /* 0x20 */
    UCHAR  pad2[20];    /* 0x24-0x37 */
}; /* 0x38 = 56 bytes */
#pragma pack(pop)

int main() {
    /* Try different open modes */
    const char* modes[] = { "GENERIC_READ|WRITE", "FILE_ANY_ACCESS", "MAXIMUM_ALLOWED" };
    DWORD access[] = { GENERIC_READ|GENERIC_WRITE, 0, MAXIMUM_ALLOWED };
    
    for (int m = 0; m < 3; m++) {
        HANDLE h = CreateFileA("\\\\.\\RTCore64", access[m], 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            printf("[%s] open failed (%lu)\n", modes[m], GetLastError());
            continue;
        }
        printf("[%s] handle=0x%p\n", modes[m], h);
        
        /* Try read at 0x1000 */
        RTCORE_MEM buf = {};
        buf.addr = 0x1000;
        buf.size = 4;
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, 0x80002048, &buf, sizeof buf, &buf, sizeof buf, &ret, NULL);
        printf("  read: ok=%d err=%lu ret=%lu val=0x%08X\n", ok, GetLastError(), ret, buf.value);
        
        /* Also try the IOCTL with just input, no output */
        buf = {};
        buf.addr = 0x1000;
        buf.size = 4;
        ok = DeviceIoControl(h, 0x80002048, &buf, sizeof buf, NULL, 0, &ret, NULL);
        printf("  read(no out): ok=%d err=%lu\n", ok, GetLastError());
        
        /* Try with output only */
        RTCORE_MEM out = {};
        ok = DeviceIoControl(h, 0x80002048, &buf, sizeof buf, &out, sizeof out, &ret, NULL);
        printf("  read(in+out): ok=%d err=%lu val=0x%08X\n", ok, GetLastError(), out.value);
        
        CloseHandle(h);
    }
    return 0;
}
