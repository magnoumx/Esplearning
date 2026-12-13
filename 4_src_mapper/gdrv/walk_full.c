#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#pragma pack(push,1)
typedef struct{unsigned long pid,pad1;unsigned long long address,address2;void*process;unsigned long long size;int np,op;void*buffer;void*peb;unsigned char apc[0x50];}CD;
typedef struct{unsigned long type,pad;CD data;int completed;unsigned long pad2;unsigned long long timestamp;long status;unsigned long pad3;}CMD;
#pragma pack(pop)
static HANDLE D;static void*E;static unsigned long P;
static void io(CMD*c){DWORD r;DeviceIoControl(D,0,c,sizeof(*c),c,sizeof(*c),&r,NULL);}
static unsigned long long rd(unsigned long long a){unsigned long long v=0;CMD c={0};c.type=4;c.data.process=E;c.data.pid=P;c.data.address=a;c.data.buffer=&v;c.data.size=8;io(&c);return v;}
static void rds(unsigned long long a,char*b,int n){CMD c={0};c.type=4;c.data.process=E;c.data.pid=P;c.data.address=a;c.data.buffer=b;c.data.size=n;io(&c);}
static char* tryname(unsigned long long node, int off){
    static char nm[64];nm[0]=0;
    unsigned long long p=rd(node+off);
    if(p>0x10000&&p<0x800000000000ULL){rds(p,nm,63);
    int ok=1;for(int x=0;x<2&&nm[x];x++)if(nm[x]<0x20||nm[x]>0x7E)ok=0;
    if(!ok)nm[0]=0;}return nm;
}
int main(void){
    D=CreateFileW(L"\\\\.\\Steam64",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(D==INVALID_HANDLE_VALUE)return 1;
    {HANDLE s=CreateToolhelp32Snapshot(2,0);PROCESSENTRY32W pe={sizeof(pe)};
    if(Process32FirstW(s,&pe))do{if(wcsstr(pe.szExeFile,L"ROB RUN")){P=pe.th32ProcessID;break;}}while(Process32NextW(s,&pe));CloseHandle(s);}
    if(!P)return 1;
    CMD c={0};c.type=0;c.data.pid=P;io(&c);
    memset(&c,0,sizeof(c));c.type=6;c.data.pid=P;io(&c);E=c.data.process;
    memset(&c,0,sizeof(c));c.type=7;c.data.process=E;io(&c);unsigned long long base=c.data.address;
    memset(&c,0,sizeof(c));c.type=14;c.data.process=E;c.data.address=base;io(&c);
    memset(&c,0,sizeof(c));c.type=3;c.data.pid=P;c.data.process=E;io(&c);
    unsigned long long peb=(unsigned long long)c.data.peb,ldr=rd(peb+0x18),hd=ldr+0x10,cu=rd(hd);
    unsigned long long ub=0;
    for(int i=0;i<200&&cu&&cu!=hd;i++){unsigned short bl=(unsigned short)rd(cu+0x58);unsigned long long bb=rd(cu+0x60);
    if(bl>0&&bl<512&&bb){wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
    CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;io(&rc);nm[ch]=0;
    if(wcsstr(nm,L"UnityPlayer")){ub=rd(cu+0x30);break;}}cu=rd(cu);}
    
    unsigned long long gom=rd(ub+0x215AD20);
    printf("GOM: 0x%llX\n\n",gom);
    
    /* Walk list starting at gom+0x00 (flink), names at node+0x60 */
    printf("=== Active Objects (flink@+0x50, name@+0x60) ===\n");
    unsigned long long node=rd(gom);
    for(int i=0;i<30&&node&&node>0x10000&&node<0x800000000000ULL;i++){
        char*n1=tryname(node,0x60);
        char*n2=tryname(node,0x10);
        if(n1[0]||n2[0])
            printf("#%2d name60='%-30s' name10='%s'\n",i,n1,n2);
        unsigned long long next=rd(node+0x50);
        if(!next||next==node||next<0x10000)break;
        node=next;
    }
    CloseHandle(D);return 0;
}
