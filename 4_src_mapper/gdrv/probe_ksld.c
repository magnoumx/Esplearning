#include <windows.h>
#include <stdio.h>
#pragma comment(lib, "advapi32.lib")
#define KSLD_IOCTL 0x222044
int main(void) {
    HANDLE dev = CreateFileW(L"\\\\.\\KslD", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (dev == INVALID_HANDLE_VALUE) { printf("Cannot open KslD: %lu\n", GetLastError()); return 1; }
    printf("KslD opened. Probing sub-commands...\n");
    for (int cmd = 0; cmd <= 0x13; cmd++) {
        unsigned char in[64] = {};
        unsigned char out[4096] = {};
        *(unsigned long*)in = cmd;
        DWORD ret = 0;
        /* Use a timeout to avoid hangs */
        OVERLAPPED ol = {}; ol.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        BOOL ok = DeviceIoControl(dev, KSLD_IOCTL, in, 24, out, sizeof(out), &ret, &ol);
        DWORD err = GetLastError();
        if (!ok && err == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ol.hEvent, 1000) == WAIT_TIMEOUT) {
                CancelIo(dev);
                printf("  sub-cmd 0x%02X: TIMEOUT (hangs)\n", cmd);
                CloseHandle(ol.hEvent);
                continue;
            }
            GetOverlappedResult(dev, &ol, &ret, FALSE);
            ok = TRUE;
        }
        CloseHandle(ol.hEvent);
        if (ok || err == 0)
            printf("  sub-cmd 0x%02X: ok=%d ret=%lu data=%02X%02X%02X%02X%02X%02X%02X%02X\n",
                cmd, ok, (unsigned long)ret, out[0],out[1],out[2],out[3],out[4],out[5],out[6],out[7]);
        else
            printf("  sub-cmd 0x%02X: FAIL err=%lu\n", cmd, err);
    }
    CloseHandle(dev);
    return 0;
}
