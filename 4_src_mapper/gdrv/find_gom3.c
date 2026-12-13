#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#pragma pack(push,1)
typedef struct{unsigned long pid,pad1;unsigned long long address,address2;void*process;unsigned long long size;int np,op;void*buffer;void*peb;unsigned char apc[0x50];}CD;
typedef struct{unsigned long type,pad;CD data;int completed;unsigned long pad2;unsigned long long timestamp;long status;unsigned long pad3;}CMD;
#pragma pack(pop)
static HANDLE D;static void*E;static unsigned long P;
static void io(CMD*c){DWORD r;DeviceIoControl(D,0,c,sizeof(*c),c,sizeof(*c),&r,NULL);}
static unsigned long long rd(unsigned long long va){
    unsigned long long v=0;CMD c={0};c.type=4;c.data.process=E;c.data.pid=P;
    c.data.address=va;c.data.buffer=&v;c.data.size=8;io(&c);return v;}
int main(void){
    D=CreateFileW(L"\\\\.\\Steam64",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(D==INVALID_HANDLE_VALUE)return 1;
    {HANDLE s=CreateToolhelp32Snapshot(2,0);PROCESSENTRY32W pe={sizeof(pe)};
    if(Process32FirstW(s,&pe))do{if(wcsstr(pe.szExeFile,L"ROB RUN")){P=pe.th32ProcessID;break;}}while(Process32NextW(s,&pe));CloseHandle(s);}
    CMD c={0};c.type=0;c.data.pid=P;io(&c);
    memset(&c,0,sizeof(c));c.type=6;c.data.pid=P;io(&c);E=c.data.process;
    memset(&c,0,sizeof(c));c.type=7;c.data.process=E;io(&c);unsigned long long base=c.data.address;
    memset(&c,0,sizeof(c));c.type=14;c.data.process=E;c.data.address=base;io(&c);
    /* Find UnityPlayer */
    memset(&c,0,sizeof(c));c.type=3;c.data.pid=P;c.data.process=E;io(&c);
    unsigned long long peb=(unsigned long long)c.data.peb;
    unsigned long long ldr=rd(peb+0x18),head=ldr+0x10,cur=rd(head);
    unsigned long long ub=0;unsigned long us=0;
    for(int i=0;i<200&&cur&&cur!=head;i++){
        unsigned short bl=(unsigned short)rd(cur+0x58);unsigned long long bb=rd(cur+0x60);
        if(bl>0&&bl<512&&bb){wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
        CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;io(&rc);nm[ch]=0;
        if(wcsstr(nm,L"UnityPlayer")){ub=rd(cur+0x30);us=(unsigned long)rd(cur+0x40);break;}}
        cur=rd(cur);}
    printf("UnityPlayer: 0x%llX size=0x%X\n",ub,us);
    if(!ub)return 1;
    /* Scan wider range: 0x2200000 to 0x2250000 looking for SINGLE pointer to GOM */
    printf("Scanning for GOM s_Instance...\n");
    int found=0;
    for(unsigned long rva=0x2200000;rva<0x2250000&&rva<us;rva+=8){
        unsigned long long val=rd(ub+rva);
        if(!val||val<0x10000||val>0x800000000000ULL)continue;
        /* GOM has: +0x0 lastActiveNode, +0x8 lastTaggedNode (or similar) */
        /* Check: val->flink->blink should == val (circular linked list) */
        unsigned long long fl=rd(val);
        if(!fl||fl<0x10000||fl>0x800000000000ULL)continue;
        unsigned long long bl=rd(fl+8); /* blink of first node should point back */
        if(bl==val){
            /* Found a valid linked list head! Check the second list at val+0x10 */
            unsigned long long fl2=rd(val+0x10);
            unsigned long long bl2=fl2?rd(fl2+8):0;
            /* Count nodes in list 1 */
            int count=0;unsigned long long n=fl;
            while(n&&n!=val&&count<200){count++;n=rd(n);}
            if(count>=2){
                printf("GOM: RVA=0x%lX ptr=0x%llX nodes=%d list2=%s\n",
                    rva,val,count,(bl2==val+0x10)?"valid":"no");
                found++;
                if(found>=10)break;
            }
        }
    }
    if(!found)printf("No valid GOM found\n");
    CloseHandle(D);return 0;
}
