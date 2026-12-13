#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#pragma comment(lib, "advapi32.lib")
#define IOCTL_MAP CTL_CODE(0xC350, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_UNMAP CTL_CODE(0xC350, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS)
int main(void) {
    SC_HANDLE scm = OpenSCManagerW(NULL,NULL,SC_MANAGER_ALL_ACCESS);
    SC_HANDLE svc = OpenServiceW(scm, L"GIOV3", SERVICE_ALL_ACCESS);
    if (!svc) svc = CreateServiceW(scm,L"GIOV3",L"GIOV3",SERVICE_ALL_ACCESS,
        SERVICE_KERNEL_DRIVER,SERVICE_DEMAND_START,SERVICE_ERROR_IGNORE,
        L"C:\\Users\\hgjk\\Downloads\\podkladka\\podkladka\\1_run\\GDrv3.sys",0,0,0,0,0);
    if (svc) { StartServiceW(svc,0,NULL); CloseServiceHandle(svc); }
    CloseServiceHandle(scm);
    HANDLE dev = CreateFileW(L"\\\\.\\GIOV3",GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if (dev == INVALID_HANDLE_VALUE) { printf("no device\n"); return 1; }
    unsigned long long addrs[] = {0x100000000ULL, 0x200000000ULL, 0x400000000ULL, 0x800000000ULL};
    for (int i = 0; i < 4; i++) {
        struct { unsigned long long offset; unsigned long long size; } mi = {addrs[i], 0x1000000};
        struct { unsigned long long base; unsigned long long actual; } mo = {0};
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(dev, IOCTL_MAP, &mi, 16, &mo, 16, &ret, NULL);
        printf("MAP PA=0x%llX (16MB): ok=%d base=0x%llX\n", addrs[i], ok, mo.base);
        if (ok && mo.base) {
            struct { unsigned long long addr; unsigned long long pad; } ui = {mo.base,0};
            DeviceIoControl(dev, IOCTL_UNMAP, &ui, 16, NULL, 0, &ret, NULL);
        }
    }
    CloseHandle(dev);
    return 0;
}
