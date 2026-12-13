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
static void rblock(unsigned long long a,void*b,int n){CMD c={0};c.type=4;c.data.process=E;c.data.pid=P;c.data.address=a;c.data.buffer=b;c.data.size=n;io(&c);}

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
    memset(&c,0,sizeof(c));c.type=3;c.data.pid=P;c.data.process=E;io(&c);
    unsigned long long peb=(unsigned long long)c.data.peb,ldr=rd(peb+0x18),hd=ldr+0x10,cu=rd(hd);
    unsigned long long ub=0;
    for(int i=0;i<200&&cu&&cu!=hd;i++){
        unsigned short bl=(unsigned short)rd(cu+0x58);unsigned long long bb=rd(cu+0x60);
        if(bl>0&&bl<512&&bb){wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
        CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;io(&rc);nm[ch]=0;
        if(wcsstr(nm,L"UnityPlayer")){ub=rd(cu+0x30);break;}}cu=rd(cu);}
    printf("UnityPlayer: 0x%llX\n",ub);

    /* Read GOM at 0x2208E28 (the "GlobalGameManager" one) */
    unsigned long long gom=rd(ub+0x2208E28);
    printf("GOM: 0x%llX\n",gom);
    unsigned long long first_node=rd(gom);
    printf("First node: 0x%llX\n\n",first_node);
    
    /* Dump 0x80 bytes of the first node */
    printf("=== RAW NODE DUMP (0x80 bytes) ===\n");
    unsigned char raw[0x80];
    rblock(first_node,raw,0x80);
    for(int r=0;r<0x80;r+=16){
        printf("+%02X:",r);
        for(int c2=0;c2<16;c2++) printf(" %02X",raw[r+c2]);
        printf("  ");
        for(int c2=0;c2<16;c2++){unsigned char ch=raw[r+c2];printf("%c",(ch>=0x20&&ch<0x7F)?ch:'.');}
        printf("\n");
    }
    
    /* Now try every 8-byte pointer in the node and check if it leads to a readable string */
    printf("\n=== STRING SEARCH IN NODE ===\n");
    for(int off=0;off<0x80;off+=8){
        unsigned long long ptr=*(unsigned long long*)(raw+off);
        if(!ptr||ptr<0x10000||ptr>0x800000000000ULL)continue;
        /* Try reading as direct string */
        char s[64]={0};rblock(ptr,s,63);
        int ok=1;for(int x=0;x<4&&s[x];x++)if(s[x]<0x20||s[x]>0x7E)ok=0;
        if(ok&&s[0]&&s[0]!=' ')
            printf("  +0x%02X -> 0x%llX: '%s'\n",off,ptr,s);
        /* Try as pointer to pointer to string (double deref) */
        unsigned long long pp=rd(ptr);
        if(pp>0x10000&&pp<0x800000000000ULL){
            char s2[64]={0};rblock(pp,s2,63);
            int ok2=1;for(int x=0;x<4&&s2[x];x++)if(s2[x]<0x20||s2[x]>0x7E)ok2=0;
            if(ok2&&s2[0]&&s2[0]!=' ')
                printf("  +0x%02X -> -> 0x%llX: '%s'\n",off,pp,s2);
        }
    }
    
    /* Also dump the GOM struct itself */
    printf("\n=== GOM STRUCT (0x40 bytes) ===\n");
    unsigned char graw[0x40];
    rblock(gom,graw,0x40);
    for(int r=0;r<0x40;r+=16){
        printf("+%02X:",r);
        for(int c2=0;c2<16;c2++) printf(" %02X",graw[r+c2]);
        printf("\n");
    }
    
    CloseHandle(D);return 0;
}
