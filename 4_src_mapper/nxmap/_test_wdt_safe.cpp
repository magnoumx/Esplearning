/* Minimal WDTKernel test: load, read one DWORD from phys 0x1000, unload.
 * If this BSODs, WDTKernel is broken on this system.
 * If it prints "PASS", WDTKernel works and we can use it. */
#include <windows.h>
#include <stdio.h>
#pragma comment(lib,"advapi32.lib")

#define WDT_READ  0x9C412400u  /* Read DWORD from physical address */
#define WDT_WRITE 0x9C412404u  /* Write DWORD to physical address (guessed +4) */

int main(void) {
    FILE* f = fopen("C:\\podkladka\\podkladka\\1_run\\wdt_test_result.txt","w");
    if (!f) f = stdout;
    setvbuf(f, NULL, _IONBF, 0);

    fprintf(f, "=== WDTKernel Safe Test ===\n");

    /* Load driver */
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    if (!scm) { fprintf(f, "FAIL: OpenSCManager %lu\n", GetLastError()); return 1; }

    wchar_t path[MAX_PATH];
    GetModuleFileNameW(NULL, path, MAX_PATH);
    wchar_t* sl = wcsrchr(path, L'\\');
    if (sl) wcscpy(sl + 1, L"WDTKernel.sys");

    /* Use random service name */
    LARGE_INTEGER pc; QueryPerformanceCounter(&pc);
    wchar_t sn[32]; swprintf(sn, 32, L"wdt%08X", (unsigned)(pc.QuadPart & 0xFFFFFFFF));
    
    SC_HANDLE svc = CreateServiceW(scm, sn, sn,
        SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START,
        SERVICE_ERROR_IGNORE, path, NULL, NULL, NULL, NULL, NULL);
    if (!svc && GetLastError() == ERROR_SERVICE_EXISTS)
        svc = OpenServiceW(scm, sn, SERVICE_ALL_ACCESS);
    if (!svc) { fprintf(f, "FAIL: CreateService %lu\n", GetLastError()); return 1; }

    if (!StartServiceW(svc, 0, NULL) && GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) {
        fprintf(f, "FAIL: StartService %lu\n", GetLastError());
        DeleteService(svc); CloseServiceHandle(svc); CloseServiceHandle(scm);
        return 1;
    }
    fprintf(f, "Driver loaded (service=%ls)\n", sn);

    /* Open device */
    HANDLE h = CreateFileA("\\\\.\\__WDT__", GENERIC_READ|GENERIC_WRITE,
                           0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        fprintf(f, "FAIL: open device %lu\n", GetLastError());
        SERVICE_STATUS ss; ControlService(svc, SERVICE_CONTROL_STOP, &ss);
        DeleteService(svc); CloseServiceHandle(svc); CloseServiceHandle(scm);
        return 1;
    }
    fprintf(f, "Device opened\n");

    /* Read physical memory at 0x1000 */
    ULONG64 addr = 0x1000;
    ULONG val = 0;
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, WDT_READ, &addr, sizeof(addr), &val, sizeof(val), &ret, NULL);
    fprintf(f, "Read phys 0x1000: ok=%d val=0x%08X ret=%lu err=%lu\n", ok, val, ret, ok?0:GetLastError());

    /* Read 0xFE000 (BIOS data) */
    addr = 0xFE000;
    ok = DeviceIoControl(h, WDT_READ, &addr, sizeof(addr), &val, sizeof(val), &ret, NULL);
    fprintf(f, "Read phys 0xFE000: ok=%d val=0x%08X\n", ok, val);

    if (ok && val != 0) {
        fprintf(f, "\nPASS - WDTKernel physmem read works!\n");
    } else {
        fprintf(f, "\nFAIL - reads returned zero or failed\n");
    }

    /* Cleanup */
    CloseHandle(h);
    SERVICE_STATUS ss;
    ControlService(svc, SERVICE_CONTROL_STOP, &ss);
    DeleteService(svc);
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    fprintf(f, "Driver unloaded and cleaned\n");
    if (f != stdout) fclose(f);
    return 0;
}
