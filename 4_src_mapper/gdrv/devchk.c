#include <windows.h>
#include <stdio.h>
int main(void) {
    HANDLE h = CreateFileW(L"\\\\.\\Steam64", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        printf("Steam64: OPEN handle=%p\n", h);
        CloseHandle(h);
    } else {
        printf("Steam64: err=%lu\n", GetLastError());
    }
    return 0;
}
