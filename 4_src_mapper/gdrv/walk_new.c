#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#pragma pack(push,1)
typedef struct{unsigned long pid,pad1;unsigned long long address,address2;void*process;unsigned long long size;int np,op;void*buffer;void*peb;unsigned char apc[0x50];}CD;
typedef struct{unsigned long type,pad;CD data;int completed;unsigned long pad2;unsigned long long timestamp;long status;unsigned long pad3;}CMD;
#pragma pack(pop)
static HANDLE D;static void*E;static unsigned long P;
static void io(CMD*c){DWORD r;DeviceIoControl(D,0,c,sizeof(*c),c,sizeof(*c),&r,NULL);}
static unsigned long long rd(unsigned long long va){unsigned long long v=0;CMD c={0};c.type=4;c.data.process=E;c.data.pid=P;c.data.address=va;c.data.buffer=&v;c.data.size=8;io(&c);return v;}
static void rds(unsigned long long va,char*b,int n){CMD c={0};c.type=4;c.data.process=E;c.data.pid=P;c.data.address=va;c.data.buffer=b;c.data.size=n;io(&c);}
int main(void){
    D=CreateFileW(L"\\\\.\\Steam64",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(D==INVALID_HANDLE_VALUE){printf("No device\n");return 1;}
    {HANDLE s=CreateToolhelp32Snapshot(2,0);PROCESSENTRY32W pe={sizeof(pe)};
    if(Process32FirstW(s,&pe))do{if(wcsstr(pe.szExeFile,L"ROB RUN")){P=pe.th32ProcessID;break;}}while(Process32NextW(s,&pe));CloseHandle(s);}
    if(!P){printf("Game not running\n");return 1;}
    CMD c={0};c.type=0;c.data.pid=P;io(&c);
    memset(&c,0,sizeof(c));c.type=6;c.data.pid=P;io(&c);E=c.data.process;
    memset(&c,0,sizeof(c));c.type=7;c.data.process=E;io(&c);unsigned long long base=c.data.address;
    memset(&c,0,sizeof(c));c.type=14;c.data.process=E;c.data.address=base;io(&c);
    memset(&c,0,sizeof(c));c.type=3;c.data.pid=P;c.data.process=E;io(&c);
    unsigned long long peb=(unsigned long long)c.data.peb;
    unsigned long long ldr=rd(peb+0x18),hd=ldr+0x10,cu=rd(hd);
    unsigned long long ub=0;
    for(int i=0;i<200&&cu&&cu!=hd;i++){
        unsigned short bl=(unsigned short)rd(cu+0x58);unsigned long long bb=rd(cu+0x60);
        if(bl>0&&bl<512&&bb){wchar_t nm[256]={0};unsigned long ch=(bl&0xFFFF)/2;if(ch>255)ch=255;
        CMD rc={0};rc.type=4;rc.data.process=E;rc.data.pid=P;rc.data.address=bb;rc.data.buffer=nm;rc.data.size=ch*2;io(&rc);nm[ch]=0;
        if(wcsstr(nm,L"UnityPlayer")){ub=rd(cu+0x30);break;}}cu=rd(cu);}
    printf("UnityPlayer: 0x%llX\n",ub);
    
    /* Check GOM at fallback RVA 0x218D0C0 */
    unsigned long long gom=rd(ub+0x218D0C0);
    printf("GOM (0x218D0C0): 0x%llX\n\n",gom);
    if(!gom||gom<0x10000){printf("GOM is NULL\n");return 1;}
    
    /* Try all possible list head offsets */
    int offsets[]={0,8,0x10,0x18,0x20,0x28,0x30,0x38};
    for(int o=0;o<8;o++){
        unsigned long long node=rd(gom+offsets[o]);
        if(!node||node<0x10000||node>0x800000000000ULL)continue;
        printf("List at gom+0x%02X: flink=0x%llX\n",offsets[o],node);
        /* Walk 3 nodes */
        for(int n=0;n<3&&node&&node>0x10000&&node<0x800000000000ULL;n++){
            /* Try object at node+0x10, +0x18, +0x20 */
            int obj_offs[]={0x10,0x18,0x20};
            for(int j=0;j<3;j++){
                unsigned long long obj=rd(node+obj_offs[j]);
                if(!obj||obj<0x10000)continue;
                /* Try name at obj+0x48, +0x50, +0x58, +0x60 */
                int name_offs[]={0x48,0x50,0x58,0x60};
                for(int k=0;k<4;k++){
                    unsigned long long np=rd(obj+name_offs[k]);
                    if(!np||np<0x10000)continue;
                    char name[64]={0};rds(np,name,63);
                    int ok=1;for(int x=0;x<4&&name[x];x++)if(name[x]<0x20||name[x]>0x7E)ok=0;
                    if(ok&&name[0])
                        printf("  node[%d] obj@+0x%02X name@+0x%02X: '%s'\n",n,obj_offs[j],name_offs[k],name);
                }
            }
            node=rd(node+8);
        }
    }
    CloseHandle(D);return 0;
}
