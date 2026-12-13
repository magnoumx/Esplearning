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
int main(void){
    D=CreateFileW(L"\\\\.\\Steam64",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(D==INVALID_HANDLE_VALUE)return 1;
    {HANDLE s=CreateToolhelp32Snapshot(2,0);PROCESSENTRY32W pe={sizeof(pe)};
    if(Process32FirstW(s,&pe))do{if(wcsstr(pe.szExeFile,L"ROB RUN")){P=pe.th32ProcessID;break;}}while(Process32NextW(s,&pe));CloseHandle(s);}
    if(!P){printf("No game\n");return 1;}
    CMD c={0};c.type=0;c.data.pid=P;io(&c);
    memset(&c,0,sizeof(c));c.type=6;c.data.pid=P;io(&c);E=c.data.process;
    memset(&c,0,sizeof(c));c.type=7;c.data.process=E;io(&c);unsigned long long base=c.data.address;
    memset(&c,0,sizeof(c));c.type=14;c.data.process=E;c.data.address=base;io(&c);
    
    /* Search for the string "UnityEntry" in GameAssembly.dll's memory */
    /* First find GameAssembly */
    memset(&c,0,sizeof(c));c.type=3;c.data.pid=P;c.data.process=E;io(&c);
    unsigned long long peb=(unsigned long long)c.data.peb,ldr=rd(peb+0x18),hd=ldr+0x10,cu=rd(hd);
    unsigned long long ga=0;unsigned long ga_size=0;
    unsigned long long ub=0;
    for(int i=0;i<200&&cu&&cu!=hd;i++){
        unsigned short bl=(unsigned short)rd(cu+0x58);unsigned long long bb=rd(cu+0x60);
        if(bl>0&&bl<512&&bb){wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
        CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;io(&rc);nm[ch]=0;
        if(wcsstr(nm,L"GameAssembly")){ga=rd(cu+0x30);ga_size=(unsigned long)rd(cu+0x40);printf("GameAssembly: 0x%llX size=0x%lX\n",ga,ga_size);}
        if(wcsstr(nm,L"UnityPlayer")){ub=rd(cu+0x30);printf("UnityPlayer: 0x%llX\n",ub);}}
        cu=rd(cu);}
    
    /* The GOM nodes with game objects are HEAP allocated, not in UnityPlayer.
     * We need to search the GOM node list for entries with names like
     * "UnityEntry", "BattleUpdater", "MainCamera", etc.
     * 
     * Actually, let me try a different GOM approach:
     * Walk the GOM at 0x2208E28 but follow the SECOND list (at node+0x50)
     */
    unsigned long long gom=rd(ub+0x2208E28);
    printf("\nGOM: 0x%llX\n",gom);
    
    /* The GOM struct has multiple list heads. Let me try offset 0x38 */
    printf("\n=== Walking gom list from gom+0x38 ===\n");
    unsigned long long n=rd(gom+0x38);
    for(int i=0;i<20&&n&&n>0x10000&&n<0x800000000000ULL;i++){
        char nm[64]={0};
        unsigned long long np=rd(n+0x10);if(np>0x10000)rds(np,nm,63);
        char nm2[64]={0};
        unsigned long long np2=rd(n+0x60);if(np2>0x10000)rds(np2,nm2,63);
        if(nm[0]||nm2[0])printf("#%d name10='%s' name60='%s'\n",i,nm,nm2);
        unsigned long long nx=rd(n);
        if(!nx||nx==n||nx<0x10000)break;
        n=nx;
    }

    /* Also try: walk from gom+0x00 following node+0x50 for 2nd list */
    printf("\n=== Walking from gom+0x00, following node+0x50 ===\n");
    n=rd(gom);
    for(int i=0;i<20&&n&&n>0x10000&&n<0x800000000000ULL;i++){
        char nm[64]={0};
        unsigned long long np=rd(n+0x60);if(np>0x10000)rds(np,nm,63);
        if(nm[0])printf("#%d '%s'\n",i,nm);
        unsigned long long nx=rd(n+0x50);
        if(!nx||nx==n||nx<0x10000)break;
        n=nx;
    }
    
    CloseHandle(D);return 0;
}
