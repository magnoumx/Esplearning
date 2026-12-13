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
/* Page table walk using game CR3 to read user-mode addresses */
static unsigned long long phys_u64(unsigned long long a){unsigned long long v=0;mc(a,&v,8,1);return v;}
static unsigned long long v2p(unsigned long long cr3,unsigned long long va){
    unsigned long long e=phys_u64((cr3&~0xFFFULL)+((va>>39)&0x1FF)*8);if(!(e&1))return 0;
    unsigned long long p3=phys_u64((e&0xFFFFFFFFF000ULL)+((va>>30)&0x1FF)*8);if(!(p3&1))return 0;
    if(p3&0x80)return(p3&0xFFFFC0000000ULL)+(va&0x3FFFFFFFULL);
    unsigned long long p2=phys_u64((p3&0xFFFFFFFFF000ULL)+((va>>21)&0x1FF)*8);if(!(p2&1))return 0;
    if(p2&0x80)return(p2&0xFFFFFFE00000ULL)+(va&0x1FFFFFULL);
    unsigned long long p1=phys_u64((p2&0xFFFFFFFFF000ULL)+((va>>12)&0x1FF)*8);if(!(p1&1))return 0;
    return(p1&0xFFFFFFFFF000ULL)+(va&0xFFFULL);
}
static int uread(unsigned long long cr3,unsigned long long va,void*buf,unsigned long n){
    unsigned char*dst=(unsigned char*)buf;unsigned long done=0;
    while(done<n){unsigned long rem=0x1000-(unsigned long)(va&0xFFF);
    unsigned long chunk=(n-done<rem)?n-done:rem;
    unsigned long long pa=v2p(cr3,va);if(!pa||!mc(pa,dst+done,chunk,1))return 0;
    va+=chunk;done+=chunk;}return 1;
}
int main(int argc,char**argv){
    unsigned long game_pid=argc>1?atoi(argv[1]):0;
    unsigned long long game_cr3=argc>2?strtoull(argv[2],NULL,16):0;
    g_dev=CreateFileW(L"\\\\.\\KslD",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(g_dev==INVALID_HANDLE_VALUE){printf("No KslD\n");return 1;}
    printf("Testing PEB candidates with CR3=0x%llX:\n",game_cr3);
    
    unsigned long long candidates[]={0x7FFFFFFF0000ULL,0x000054088A000ULL,0x53E856000ULL,0x2FE761A000ULL,0};
    for(int c=0;candidates[c];c++){
        unsigned long long peb=candidates[c];
        unsigned char buf[0x20]={};
        if(uread(game_cr3,peb,buf,0x20)){
            unsigned long long imgbase=*(unsigned long long*)(buf+0x10);
            unsigned long long ldr=*(unsigned long long*)(buf+0x18);
            printf("  PEB=0x%llX: ImageBase=0x%llX Ldr=0x%llX %s\n",
                peb,imgbase,ldr,
                (imgbase>0x10000&&imgbase<0x800000000000ULL&&ldr>0x10000&&ldr<0x800000000000ULL)?"VALID!":"invalid");
        } else {
            printf("  PEB=0x%llX: cannot read\n",peb);
        }
    }
    CloseHandle(g_dev);return 0;
}
