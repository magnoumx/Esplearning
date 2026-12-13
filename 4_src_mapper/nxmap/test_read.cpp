#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#pragma comment(lib, "advapi32.lib")

#define RTCORE_IOCTL_READ 0x80002048u

#pragma pack(push, 1)
typedef struct {
    ULONG_PTR Pad0, Pad1;
    ULONG64 Address;
    ULONG Pad2, Size, Value, Pad3;
    ULONG_PTR Pad4, Pad5;
} RTCORE_BUFFER;
#pragma pack(pop)

int main() {
    /* Load RTCore */
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(NULL, path, MAX_PATH);
    wchar_t* s = wcsrchr(path, L'\\'); if (s) *(s+1)=0;
    wcscat_s(path, L"RTCore64.sys");
    SC_HANDLE svc = CreateServiceW(scm, L"RTTest2", L"RTTest2", SERVICE_ALL_ACCESS,
        SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START, SERVICE_ERROR_IGNORE, path, NULL,NULL,NULL,NULL,NULL);
    if (!svc) svc = OpenServiceW(scm, L"RTTest2", SERVICE_ALL_ACCESS);
    StartServiceW(svc, 0, NULL);
    CloseServiceHandle(svc); CloseServiceHandle(scm);
    Sleep(500);

    HANDLE h = CreateFileA("\\\\.\\RTCore64", GENERIC_READ|GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    printf("Device: %p (err=%lu)\n", h, GetLastError());
    if (h == INVALID_HANDLE_VALUE) return 1;

    /* Try reading physical address 0x1000 (should have something) */
    for (uint64_t addr = 0; addr < 0x10000; addr += 0x1000) {
        RTCORE_BUFFER buf = {0};
        buf.Address = addr;
        buf.Size = 4;
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, RTCORE_IOCTL_READ, &buf, sizeof buf, &buf, sizeof buf, &ret, NULL);
        printf("phys 0x%llX: ok=%d ret=%lu value=0x%08X\n", addr, ok, ret, buf.Value);
    }

    CloseHandle(h);
    /* Cleanup */
    scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    svc = OpenServiceW(scm, L"RTTest2", SERVICE_STOP|DELETE);
    if (svc) { SERVICE_STATUS ss; ControlService(svc, SERVICE_CONTROL_STOP, &ss); DeleteService(svc); CloseServiceHandle(svc); }
    CloseServiceHandle(scm);
    return 0;
}
