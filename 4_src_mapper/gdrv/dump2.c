#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"psapi.lib")
#define KSLD_IOCTL 0x222044
static HANDLE g_dev;
static int mc(unsigned long long a,void*b,unsigned long s,int p){
    struct{unsigned long c,r;unsigned long long a,s;unsigned long d,p;}in={0x0C,0,a,s,p?1u:2u,0};
    unsigned long os=s<4096?4096:s+256;unsigned char*o=(unsigned char*)malloc(os);
    if(!o)return 0;memset(o,0,os);unsigned long ret=0;
    int ok=DeviceIoControl(g_dev,KSLD_IOCTL,&in,32,o,os,&ret,NULL);
    if(ok&&ret>=s)memcpy(b,o,s);else ok=0;free(o);return ok;
}
static unsigned long long kr64(unsigned long long a){unsigned long long v=0;mc(a,&v,8,0);return v;}
static unsigned long kr32(unsigned long long a){unsigned long v=0;mc(a,&v,4,0);return v;}
int main(int argc, char** argv){
    unsigned long game_pid = argc>1?atoi(argv[1]):0;
    g_dev=CreateFileW(L"\\\\.\\KslD",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(g_dev==INVALID_HANDLE_VALUE){printf("No KslD\n");return 1;}
    unsigned long long kb=0;
    {LPVOID d[1024];DWORD n;EnumDeviceDrivers(d,sizeof(d),&n);
    for(DWORD i=0;i<n/sizeof(LPVOID);i++){char nm[256];GetDeviceDriverBaseNameA(d[i],nm,256);
    if(!_stricmp(nm,"ntoskrnl.exe")){kb=(unsigned long long)d[i];break;}}}
    HMODULE u=LoadLibraryExA("ntoskrnl.exe",NULL,DONT_RESOLVE_DLL_REFERENCES);
    FARPROC p=GetProcAddress(u,"PsInitialSystemProcess");
    unsigned long long se=0;mc(kb+((unsigned long long)p-(unsigned long long)u),&se,8,0);
    FreeLibrary(u);
    unsigned long long head=se+0x1D8,flink=kr64(head);
    unsigned long long game_ep=0;
    for(int i=0;i<1000&&flink&&flink!=head;i++){
        unsigned long long ep=flink-0x1D8;
        if(kr32(ep+0x1D0)==game_pid){game_ep=ep;break;}
        flink=kr64(flink);
    }
    if(!game_ep){printf("Not found\n");return 1;}
    printf("EPROCESS=0x%llX\n",game_ep);
    /* Dump 0x800 bytes scanning for PEB-like pointers */
    unsigned char buf[0x800];
    if(mc(game_ep,buf,0x800,0)){
        printf("User-mode pointers (PEB candidates):\n");
        for(int r=0;r+8<=0x800;r+=8){
            unsigned long long val=*(unsigned long long*)(buf+r);
            /* PEB is typically 0x0000xxxxxxxxxxxx user-space, below 0x800000000000 */
            if(val>0x10000ULL && val<0x800000000000ULL && (val&0xFFF)==0){
                printf("  +0x%03X: 0x%016llX\n",r,val);
            }
        }
        /* Raw dump at +0x550 area */
        printf("\nRaw +0x540-0x570:\n");
        for(int r=0x540;r<0x570;r+=16){
            printf("+%03X:",r);
            for(int c=0;c<16;c++) printf(" %02X",buf[r+c]);
            printf("\n");
        }
    }
    CloseHandle(g_dev);return 0;
}
