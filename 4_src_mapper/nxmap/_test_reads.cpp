#include <windows.h>
#include <winsvc.h>
#include <stdio.h>
#pragma comment(lib, "advapi32.lib")
#define RTCORE_IOCTL_READ 0x80002048u
#pragma pack(push, 1)
typedef struct { ULONG_PTR Pad0; ULONG_PTR Pad1; ULONG64 Address; ULONG Pad2; ULONG Size; ULONG Value; ULONG Pad3; ULONG_PTR Pad4; ULONG_PTR Pad5; } RTCORE_BUFFER;
#pragma pack(pop)
static HANDLE g_h;
static ULONG rd32(ULONG64 phys) {
    RTCORE_BUFFER b = {0}; b.Address = phys; b.Size = 4; DWORD r;
    DeviceIoControl(g_h, RTCORE_IOCTL_READ, &b, sizeof b, &b, sizeof b, &r, NULL);
    return b.Value;
}
int main() {
    freopen("C:\\Users\\om466\\reads_test.log","w",stdout);
    setvbuf(stdout,NULL,_IONBF,0);
    // Load RTCore64
    char path[MAX_PATH]; GetModuleFileNameA(NULL,path,MAX_PATH);
    char*s=strrchr(path,'\\'); if(s) strcpy(s+1,"RTCore64.sys"); 
    // Copy to 1_run if needed
    CopyFileA("C:\\podkladka\\podkladka\\1_run\\RTCore64.sys", path, FALSE);
    SC_HANDLE scm=OpenSCManagerA(NULL,NULL,SC_MANAGER_ALL_ACCESS);
    SC_HANDLE svc=OpenServiceA(scm,"RTCore64",SERVICE_ALL_ACCESS);
    if(!svc) svc=CreateServiceA(scm,"RTCore64","RTCore64",SERVICE_ALL_ACCESS,
        SERVICE_KERNEL_DRIVER,SERVICE_DEMAND_START,SERVICE_ERROR_NORMAL,
        "C:\\podkladka\\podkladka\\1_run\\RTCore64.sys",NULL,NULL,NULL,NULL,NULL);
    StartServiceA(svc,0,NULL);
    Sleep(500);
    g_h=CreateFileA("\\\\.\\RTCore64",GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
    if(g_h==INVALID_HANDLE_VALUE){printf("open fail %lu\n",GetLastError());return 1;}
    printf("RTCore64 open\n");
    // Test reads at various physical addresses
    ULONG64 tests[] = {0x1000, 0x10000, 0x100000, 0x1000000, 0x10000000,
                       0x40000000ULL, 0x80000000ULL, 0x100000000ULL, 0x200000000ULL};
    for(int i=0;i<9;i++){
        ULONG v=rd32(tests[i]);
        // Count how many DWORDs are non-zero in a 4KB page
        int nz=0; for(ULONG64 o=0;o<0x1000;o+=4){ ULONG x=rd32(tests[i]+o); if(x) nz++; }
        printf("phys 0x%llX: first=0x%08X nonzero=%d/1024\n", tests[i], v, nz);
    }
    // Specifically look for PID=4 at known EPROCESS offsets in a sample of pages
    printf("\nSearching for PID=4 in first 32MB...\n");
    int found=0;
    for(ULONG64 p=0x1000;p<0x2000000;p+=0x1000){
        ULONG v448=rd32(p+0x448);
        ULONG v440=rd32(p+0x440);
        if(v448==4||v440==4){
            ULONG64 dtb=0; RTCORE_BUFFER b={0}; b.Address=p+0x28; b.Size=4; DWORD r;
            DeviceIoControl(g_h,RTCORE_IOCTL_READ,&b,sizeof b,&b,sizeof b,&r,NULL);
            ULONG lo=b.Value; b.Address=p+0x2C; DeviceIoControl(g_h,RTCORE_IOCTL_READ,&b,sizeof b,&b,sizeof b,&r,NULL);
            dtb=(ULONG64)b.Value<<32|lo;
            printf("  PID=4 at 0x%llX (off=%s) DTB=0x%llX\n",p,v448==4?"0x448":"0x440",dtb);
            found++;
        }
    }
    printf("Found %d PID=4 hits in first 32MB\n", found);
    CloseHandle(g_h);
    // Don't unload - keep for follow-up tests
    ControlService(svc,SERVICE_CONTROL_STOP,NULL); DeleteService(svc);
    CloseServiceHandle(svc); CloseServiceHandle(scm);
    return 0;
}
