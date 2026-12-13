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
static unsigned long long pr64(unsigned long long a){unsigned long long v=0;mc(a,&v,8,1);return v;}
static unsigned long long v2p(unsigned long long cr3,unsigned long long va){
    unsigned long long e=pr64((cr3&~0xFFFULL)+((va>>39)&0x1FF)*8);if(!(e&1))return 0;
    unsigned long long p3=pr64((e&0xFFFFFFFFF000ULL)+((va>>30)&0x1FF)*8);if(!(p3&1))return 0;
    if(p3&0x80)return(p3&0xFFFFC0000000ULL)+(va&0x3FFFFFFFULL);
    unsigned long long p2=pr64((p3&0xFFFFFFFFF000ULL)+((va>>21)&0x1FF)*8);if(!(p2&1))return 0;
    if(p2&0x80)return(p2&0xFFFFFFE00000ULL)+(va&0x1FFFFFULL);
    unsigned long long p1=pr64((p2&0xFFFFFFFFF000ULL)+((va>>12)&0x1FF)*8);if(!(p1&1))return 0;
    return(p1&0xFFFFFFFFF000ULL)+(va&0xFFFULL);
}
static int uread(unsigned long long cr3,unsigned long long va,void*buf,unsigned long n){
    unsigned char*dst=(unsigned char*)buf;unsigned long done=0;
    while(done<n){unsigned long rem=0x1000-(unsigned long)(va&0xFFF);
    unsigned long chunk=(n-done<rem)?n-done:rem;
    unsigned long long pa=v2p(cr3,va);if(!pa||!mc(pa,dst+done,chunk,1))return 0;
    va+=chunk;done+=chunk;}return 1;
}
static unsigned long long ur64(unsigned long long cr3,unsigned long long a){unsigned long long v=0;uread(cr3,a,&v,8);return v;}
static unsigned long ur32(unsigned long long cr3,unsigned long long a){unsigned long v=0;uread(cr3,a,&v,4);return v;}
int main(int argc,char**argv){
    unsigned long pid=argc>1?atoi(argv[1]):0;
    unsigned long long peb_addr=argc>2?strtoull(argv[2],NULL,16):0;
    unsigned long long cr3=argc>3?strtoull(argv[3],NULL,16):0;
    g_dev=CreateFileW(L"\\\\.\\KslD",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(g_dev==INVALID_HANDLE_VALUE){printf("No KslD\n");return 1;}
    printf("PEB=0x%llX CR3=0x%llX\n",peb_addr,cr3);
    unsigned long long ldr=ur64(cr3,peb_addr+0x18);
    printf("Ldr=0x%llX\n",ldr);
    if(!ldr){printf("No Ldr\n");return 1;}
    unsigned long long head=ldr+0x10, cur=ur64(cr3,head);
    printf("InLoadOrder head=0x%llX first=0x%llX\n",head,cur);
    for(int i=0;i<300&&cur&&cur!=head;i++){
        unsigned short blen=(unsigned short)ur32(cr3,cur+0x58);
        unsigned long long bbuf=ur64(cr3,cur+0x60);
        unsigned long long base=ur64(cr3,cur+0x30);
        wchar_t name[256]={};
        if(blen>0&&blen<512&&bbuf){
            unsigned long chars=blen/2;if(chars>255)chars=255;
            uread(cr3,bbuf,name,chars*2);name[chars]=0;
        }
        printf("#%3d base=0x%012llX '%ls'\n",i,base,name);
        if(wcsstr(name,L"GameAssembly")||wcsstr(name,L"gameassembly"))
            printf("  *** FOUND GameAssembly! ***\n");
        unsigned long long next=ur64(cr3,cur);
        if(!next||next==cur)break;
        cur=next;
    }
    CloseHandle(g_dev);return 0;
}
