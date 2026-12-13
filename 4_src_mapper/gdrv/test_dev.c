#include <windows.h>
#include <stdio.h>
int main(void) {
    HANDLE h = CreateFileW(L"\\\\.\\Steam64", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    printf("Steam64: %s (handle=%p)\n", h!=INVALID_HANDLE_VALUE?"OPEN":"FAIL", h);
    if (h!=INVALID_HANDLE_VALUE) CloseHandle(h);
    return 0;
}
