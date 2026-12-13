#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#pragma pack(push, 1)
typedef struct {
    unsigned long pid; unsigned long pad1;
    unsigned long long address, address2;
    void* process; unsigned long long size;
    int new_prot, old_prot;
    void* buffer; void* peb;
    unsigned char apc[0x50];
} CMD_DATA;
typedef struct {
    unsigned long type, pad; CMD_DATA data;
    int completed; unsigned long pad2;
    unsigned long long timestamp; long status; unsigned long pad3;
} CMD;
#pragma pack(pop)
static HANDLE g_dev; static void* g_eproc; static unsigned long g_pid;
static void ioc(CMD* c){DWORD r;DeviceIoControl(g_dev,0,c,sizeof(*c),c,sizeof(*c),&r,NULL);}
static unsigned long long rd(unsigned long long va){
    unsigned long long v=0;CMD c={0};c.type=4;c.data.process=g_eproc;c.data.pid=g_pid;
    c.data.address=va;c.data.buffer=&v;c.data.size=8;ioc(&c);return v;
}
int main(void){
    g_dev=CreateFileW(L"\\\\.\\Steam64",GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(g_dev==INVALID_HANDLE_VALUE)return 1;
    {HANDLE s=CreateToolhelp32Snapshot(2,0);PROCESSENTRY32W pe={sizeof(pe)};
    if(Process32FirstW(s,&pe))do{if(wcsstr(pe.szExeFile,L"ROB RUN")){g_pid=pe.th32ProcessID;break;}}while(Process32NextW(s,&pe));CloseHandle(s);}
    CMD c={0};DWORD ret;
    c.type=0;c.data.pid=g_pid;ioc(&c);
    memset(&c,0,sizeof(c));c.type=6;c.data.pid=g_pid;ioc(&c);g_eproc=c.data.process;
    memset(&c,0,sizeof(c));c.type=7;c.data.process=g_eproc;ioc(&c);unsigned long long base=c.data.address;
    memset(&c,0,sizeof(c));c.type=14;c.data.process=g_eproc;c.data.address=base;ioc(&c);
    memset(&c,0,sizeof(c));c.type=12;c.data.process=g_eproc;c.data.address=base;ioc(&c);
    /* Find UnityPlayer */
    memset(&c,0,sizeof(c));c.type=3;c.data.pid=g_pid;c.data.process=g_eproc;ioc(&c);
    unsigned long long peb=(unsigned long long)c.data.peb;
    memset(&c,0,sizeof(c));c.type=12;c.data.process=g_eproc;c.data.address=peb;ioc(&c);
    unsigned long long ldr=rd(peb+0x18),head=ldr+0x10,cur=rd(head);
    unsigned long long ub=0; unsigned long us=0;
    for(int i=0;i<200&&cur&&cur!=head;i++){
        memset(&c,0,sizeof(c));c.type=12;c.data.process=g_eproc;c.data.address=cur;ioc(&c);
        unsigned short bl=(unsigned short)rd(cur+0x58);unsigned long long bb=rd(cur+0x60);
        if(bl>0&&bl<512&&bb){
            memset(&c,0,sizeof(c));c.type=12;c.data.process=g_eproc;c.data.address=bb;ioc(&c);
            wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
            CMD rc={0};rc.type=4;rc.data.process=g_eproc;rc.data.pid=g_pid;
            rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;ioc(&rc);nm[ch]=0;
            if(wcsstr(nm,L"UnityPlayer")){ub=rd(cur+0x30);us=(unsigned long)rd(cur+0x40);break;}
        }
        cur=rd(cur);
    }
    printf("UnityPlayer: 0x%llX size=0x%X\n",ub,us);
    if(!ub)return 1;
    /* Scan .data section (typically starts at ~0x2200000 offset in UnityPlayer) */
    /* The GOM is a pointer to a struct with two list heads (active + tagged) */
    /* Each list head has flink/blink pointers */
    printf("Scanning for GOM pattern in .data section...\n");
    int found=0;
    for(unsigned long rva=0x2200000;rva<0x2400000&&rva<us;rva+=8){
        if(rva%0x100000==0) printf("  scanning 0x%lX...\n",rva);
        unsigned long long val=rd(ub+rva);
        if(!val||val<0x10000||val>0x800000000000ULL)continue;
        /* Check if val is a GOM: should have two linked lists at +0x0 and +0x8 */
        unsigned long long fl1=rd(val);unsigned long long bl1=rd(val+8);
        unsigned long long fl2=rd(val+0x10);unsigned long long bl2=rd(val+0x18);
        /* Both flink/blink should be valid pointers or point back to val */
        if(fl1>0x10000&&fl1<0x800000000000ULL&&bl1>0x10000&&bl1<0x800000000000ULL&&
           fl2>0x10000&&fl2<0x800000000000ULL&&bl2>0x10000&&bl2<0x800000000000ULL){
            /* Likely GOM: two valid linked list heads */
            printf("GOM CANDIDATE: RVA=0x%lX ptr=0x%llX\n",rva,val);
            printf("  list1: flink=0x%llX blink=0x%llX\n",fl1,bl1);
            printf("  list2: flink=0x%llX blink=0x%llX\n",fl2,bl2);
            found++;
            if(found>=5)break;
        }
    }
    if(!found)printf("No GOM candidates found\n");
    CloseHandle(g_dev);return 0;
}
