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
static void rds(unsigned long long va, char*buf, int n){
    CMD c={0};c.type=4;c.data.process=E;c.data.pid=P;
    c.data.address=va;c.data.buffer=buf;c.data.size=n;io(&c);}
int main(void){
    D=CreateFileW(L"\\\\.\\Steam64",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(D==INVALID_HANDLE_VALUE)return 1;
    {HANDLE s=CreateToolhelp32Snapshot(2,0);PROCESSENTRY32W pe={sizeof(pe)};
    if(Process32FirstW(s,&pe))do{if(wcsstr(pe.szExeFile,L"ROB RUN")){P=pe.th32ProcessID;break;}}while(Process32NextW(s,&pe));CloseHandle(s);}
    CMD c={0};c.type=0;c.data.pid=P;io(&c);
    memset(&c,0,sizeof(c));c.type=6;c.data.pid=P;io(&c);E=c.data.process;
    memset(&c,0,sizeof(c));c.type=7;c.data.process=E;io(&c);unsigned long long base=c.data.address;
    memset(&c,0,sizeof(c));c.type=14;c.data.process=E;c.data.address=base;io(&c);
    
    /* GOM at our candidate */
    unsigned long long ub=0;
    {memset(&c,0,sizeof(c));c.type=3;c.data.pid=P;c.data.process=E;io(&c);
    unsigned long long peb=(unsigned long long)c.data.peb,ldr=rd(peb+0x18),hd=ldr+0x10,cu=rd(hd);
    for(int i=0;i<200&&cu&&cu!=hd;i++){unsigned short bl=(unsigned short)rd(cu+0x58);unsigned long long bb=rd(cu+0x60);
    if(bl>0&&bl<512&&bb){wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
    CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;io(&rc);nm[ch]=0;
    if(wcsstr(nm,L"UnityPlayer")){ub=rd(cu+0x30);break;}}cu=rd(cu);}}
    
    unsigned long rvas[]={0x2208E28,0x2208E30,0x2208E38,0x2208E40,0x2208E48,0}; for(int r=0;rvas[r];r++){ unsigned long long gom=rd(ub+rvas[r]);
    printf("GOM ptr: 0x%llX\n\n", gom);
    
    /* Walk list 1 (flink at gom+0x00) */
    unsigned long long node = rd(gom);
    printf("List1 flink: 0x%llX\n", node);
    for(int i=0;i<5&&node&&node>0x10000&&node<0x800000000000ULL;i++){
        printf("\nNode #%d at 0x%llX:\n", i, node);
        for(int off=0;off<0x20;off+=8){
            unsigned long long v=rd(node+off);
            printf("  +%02X: 0x%016llX", off, v);
            /* Check if it's a string pointer */
            if(v>0x10000&&v<0x800000000000ULL){
                char s[32]={0};rds(v,s,31);
                int printable=1;for(int j=0;j<4&&s[j];j++)if(s[j]<0x20||s[j]>0x7E)printable=0;
                if(printable&&s[0])printf(" \"%s\"",s);
            }
            printf("\n");
        }
        /* Check object at node+0x10 → name at object+0x50 */
        unsigned long long obj=rd(node+0x10);
        if(obj>0x10000){
            unsigned long long nameptr=rd(obj+0x50);
            char name[64]={0};if(nameptr>0x10000)rds(nameptr,name,63);
            printf("  obj=0x%llX nameptr=0x%llX name='%s'\n",obj,nameptr,name);
        }
        node=rd(node+8); /* next = node+0x08 */
    }
    CloseHandle(D);return 0;
}
