#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#pragma pack(push,1)
typedef struct{unsigned long pid,pad1;unsigned long long address,address2;void*process;unsigned long long size;int np,op;void*buffer;void*peb;unsigned char apc[0x50];}CD;
typedef struct{unsigned long type,pad;CD data;int completed;unsigned long pad2;unsigned long long timestamp;long status;unsigned long pad3;}CMD;
#pragma pack(pop)
static HANDLE D;static void*E;static unsigned long P;
static void io(CMD*c){DWORD r;DeviceIoControl(D,0,c,sizeof(*c),c,sizeof(*c),&r,NULL);}
static unsigned long long r8(unsigned long long a){unsigned long long v=0;CMD c={0};c.type=4;c.data.process=E;c.data.pid=P;c.data.address=a;c.data.buffer=&v;c.data.size=8;io(&c);return v;}
int main(void){
    D=CreateFileW(L"\\\\.\\Steam64",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(D==INVALID_HANDLE_VALUE)return 1;
    {HANDLE s=CreateToolhelp32Snapshot(2,0);PROCESSENTRY32W pe={sizeof(pe)};
    if(Process32FirstW(s,&pe))do{if(wcsstr(pe.szExeFile,L"ROB RUN")){P=pe.th32ProcessID;break;}}while(Process32NextW(s,&pe));CloseHandle(s);}
    CMD c={0};c.type=0;c.data.pid=P;io(&c);
    memset(&c,0,sizeof(c));c.type=6;c.data.pid=P;io(&c);E=c.data.process;
    memset(&c,0,sizeof(c));c.type=7;c.data.process=E;io(&c);unsigned long long base=c.data.address;
    memset(&c,0,sizeof(c));c.type=14;c.data.process=E;c.data.address=base;io(&c);
    /* Map base PTE */
    memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=base;io(&c);
    printf("PID=%lu base=0x%llX\n",P,base);
    /* Read MZ at base */
    unsigned short mz=0;
    {CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=base;rc.data.buffer=&mz;rc.data.size=2;io(&rc);}
    printf("MZ at base: 0x%04X (%s)\n",mz,mz==0x5A4D?"OK":"FAIL");
    /* Get PEB */
    memset(&c,0,sizeof(c));c.type=3;c.data.pid=P;c.data.process=E;io(&c);
    unsigned long long peb=(unsigned long long)c.data.peb;
    printf("PEB=0x%llX\n",peb);
    /* Map PEB PTE */
    memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=peb;io(&c);
    unsigned long long ldr=r8(peb+0x18);
    printf("Ldr=0x%llX (%s)\n",ldr,ldr?"OK":"ZERO");
    /* Map Ldr PTE */
    memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=ldr;io(&c);
    unsigned long long head=ldr+0x10,cur=r8(head);
    printf("First module entry=0x%llX\n",cur);
    /* Walk 60 modules to find GameAssembly */
    for(int i=0;i<60&&cur&&cur!=head;i++){
        memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=cur;io(&c);
        unsigned short bl=(unsigned short)r8(cur+0x58);
        unsigned long long bb=r8(cur+0x60);
        if(bl>0&&bl<512&&bb){
            memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=bb;io(&c);
            wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
            CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;io(&rc);
            nm[ch]=0;
            unsigned long long mb=r8(cur+0x30);
            if(i<5||wcsstr(nm,L"GameAssembly")||wcsstr(nm,L"UnityPlayer"))
                printf("#%d '%ls' base=0x%llX\n",i,nm,mb);
        }
        cur=r8(cur);
    }
    CloseHandle(D);return 0;
}
