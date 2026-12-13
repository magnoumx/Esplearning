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

static int try_gom_node(unsigned long long node, char* out, int outsz) {
    int obj_offs[]={0x10,0x18,0x20,0x08};
    int name_offs[]={0x48,0x50,0x58,0x60};
    for(int j=0;j<4;j++){
        unsigned long long obj=rd(node+obj_offs[j]);
        if(!obj||obj<0x10000||obj>0x800000000000ULL)continue;
        for(int k=0;k<4;k++){
            unsigned long long np=rd(obj+name_offs[k]);
            if(!np||np<0x10000||np>0x800000000000ULL)continue;
            char name[64]={0};rds(np,name,63);
            int ok=1;for(int x=0;x<4&&name[x];x++)if(name[x]<0x20||name[x]>0x7E)ok=0;
            if(ok&&name[0]&&name[0]!=' '){
                strncpy(out,name,outsz-1);
                return 1;
            }
        }
    }
    return 0;
}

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
    unsigned long long ub=0;unsigned long us=0;
    for(int i=0;i<200&&cu&&cu!=hd;i++){
        unsigned short bl=(unsigned short)rd(cu+0x58);unsigned long long bb=rd(cu+0x60);
        if(bl>0&&bl<512&&bb){wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
        CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;io(&rc);nm[ch]=0;
        if(wcsstr(nm,L"UnityPlayer")){ub=rd(cu+0x30);us=(unsigned long)rd(cu+0x40);break;}}cu=rd(cu);}
    printf("UnityPlayer: 0x%llX size=0x%X\n",ub,us);

    /* Scan ENTIRE .data section for GOM with named game objects */
    printf("Scanning for GOM with named objects...\n");
    static unsigned char buf[0x10000];
    /* Parse PE to find .data section */
    unsigned char dos[64]; 
    CMD rc2={0};rc2.type=4;rc2.data.process=E;rc2.data.pid=P;
    rc2.data.address=ub;rc2.data.buffer=dos;rc2.data.size=64;io(&rc2);
    int pe_off=*(int*)(dos+0x3C);
    unsigned short nsec=0,optsz=0;
    rc2.data.address=ub+pe_off+6;rc2.data.buffer=&nsec;rc2.data.size=2;io(&rc2);
    rc2.data.address=ub+pe_off+0x14;rc2.data.buffer=&optsz;rc2.data.size=2;io(&rc2);
    
    int found=0;
    for(int s=0;s<nsec&&s<96;s++){
        unsigned char sh[40];
        rc2.data.address=ub+pe_off+24+optsz+(unsigned long long)s*40;
        rc2.data.buffer=sh;rc2.data.size=40;io(&rc2);
        unsigned long vsize=*(unsigned long*)(sh+8);
        unsigned long vaddr=*(unsigned long*)(sh+12);
        unsigned long chars=*(unsigned long*)(sh+36);
        if(!(chars&0x80000000u))continue; /* writable */
        if(vsize==0||vsize>0x3000000u)continue;
        printf("Section %.8s VA=0x%lX size=0x%lX\n",sh,vaddr,vsize);
        
        for(unsigned long off=0;off+8<=vsize;off+=0x10000){
            unsigned long chunk=vsize-off;if(chunk>0x10000)chunk=0x10000;
            rc2.data.address=ub+vaddr+off;rc2.data.buffer=buf;rc2.data.size=chunk;io(&rc2);
            for(unsigned long k=0;k+8<=chunk;k+=8){
                unsigned long long v=*(unsigned long long*)(buf+k);
                if(!v||v<0x10000||v>0x800000000000ULL||(v&7))continue;
                /* Check first node */
                unsigned long long fl=rd(v);
                if(!fl||fl<0x10000||fl>0x800000000000ULL)continue;
                /* Try to get a name from the first node */
                char name[64]={0};
                if(try_gom_node(fl,name,sizeof(name))){
                    printf("  RVA=0x%lX ptr=0x%llX node_name='%s'\n",
                        vaddr+off+k,v,name);
                    found++;
                    if(found>=10)goto done;
                }
            }
        }
    }
done:
    if(!found)printf("No GOM with named objects found\n");
    CloseHandle(D);return 0;
}
