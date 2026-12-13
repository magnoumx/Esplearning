#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#pragma pack(push,1)
typedef struct{unsigned long pid,pad1;unsigned long long address,address2;void*process;unsigned long long size;int np,op;void*buffer;void*peb;unsigned char apc[0x50];}CD;
typedef struct{unsigned long type,pad;CD data;int completed;unsigned long pad2;unsigned long long timestamp;long status;unsigned long pad3;}CMD;
#pragma pack(pop)
static HANDLE D;static void*E;static unsigned long P;
static void io(CMD*c){DWORD r;DeviceIoControl(D,0,c,sizeof(*c),c,sizeof(*c),&r,NULL);}
int main(int argc, char**argv){
    P = argc>1 ? atoi(argv[1]) : 0;
    if(!P){printf("Usage: test_np <pid>\n");return 1;}
    D=CreateFileW(L"\\\\.\\Steam64",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(D==INVALID_HANDLE_VALUE){printf("No Steam64\n");return 1;}
    printf("Target PID: %lu\n",P);

    CMD c={0};
    c.type=0;c.data.pid=P;io(&c);printf("open: st=0x%lX\n",(long)c.status);
    memset(&c,0,sizeof(c));c.type=6;c.data.pid=P;io(&c);E=c.data.process;
    printf("eproc: %p\n",E);
    memset(&c,0,sizeof(c));c.type=7;c.data.process=E;io(&c);
    unsigned long long base=c.data.address;printf("base: 0x%llX\n",base);
    memset(&c,0,sizeof(c));c.type=14;c.data.process=E;c.data.address=base;io(&c);
    printf("dtb: 0x%llX\n",c.data.address2);

    /* Map PTE for base */
    memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=base;io(&c);
    printf("map_pte(base): ok\n");

    /* Read MZ WITHOUT map_pte for the specific page */
    unsigned short mz=0;
    memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
    c.data.address=base;c.data.buffer=&mz;c.data.size=2;io(&c);
    printf("read1 MZ: 0x%04X (%s)\n",mz,mz==0x5A4D?"OK":"FAIL");

    /* Get PEB */
    memset(&c,0,sizeof(c));c.type=3;c.data.pid=P;c.data.process=E;io(&c);
    unsigned long long peb=(unsigned long long)c.data.peb;printf("PEB: 0x%llX\n",peb);

    /* Read PEB+0x18 WITHOUT map_pte */
    unsigned long long ldr=0;
    memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
    c.data.address=peb+0x18;c.data.buffer=&ldr;c.data.size=8;io(&c);
    printf("read2 Ldr (no map): 0x%llX (%s)\n",ldr,ldr?"OK":"ZERO-needs map_pte");

    /* Now map PEB PTE and retry */
    memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=peb;io(&c);
    ldr=0;
    memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
    c.data.address=peb+0x18;c.data.buffer=&ldr;c.data.size=8;io(&c);
    printf("read3 Ldr (with map): 0x%llX (%s)\n",ldr,ldr?"OK":"STILL ZERO");

    /* Walk 10 modules */
    if(ldr){
        unsigned long long head=ldr+0x10;
        unsigned long long cur;
        memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=head;io(&c);
        cur=0;memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
        c.data.address=head;c.data.buffer=&cur;c.data.size=8;io(&c);
        printf("First entry: 0x%llX\n",cur);
        for(int i=0;i<10&&cur&&cur!=head;i++){
            memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=cur;io(&c);
            unsigned long long bb=0,mb=0;unsigned short bl=0;
            memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
            c.data.address=cur+0x58;c.data.buffer=&bl;c.data.size=2;io(&c);
            memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
            c.data.address=cur+0x60;c.data.buffer=&bb;c.data.size=8;io(&c);
            memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
            c.data.address=cur+0x30;c.data.buffer=&mb;c.data.size=8;io(&c);
            wchar_t nm[256]={0};
            if(bl>0&&bl<512&&bb){
                memset(&c,0,sizeof(c));c.type=12;c.data.process=E;c.data.address=bb;io(&c);
                memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
                c.data.address=bb;c.data.buffer=nm;c.data.size=bl<510?bl:510;io(&c);
            }
            printf("#%d base=0x%llX '%ls'\n",i,mb,nm);
            unsigned long long next=0;
            memset(&c,0,sizeof(c));c.type=4;c.data.process=E;c.data.pid=P;
            c.data.address=cur;c.data.buffer=&next;c.data.size=8;io(&c);
            cur=next;
        }
    }
    CloseHandle(D);return 0;
}
