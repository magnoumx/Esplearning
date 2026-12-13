#include <windows.h>
#include <stdio.h>
typedef long(__stdcall*NQSI)(unsigned long,void*,unsigned long,unsigned long*);
int main(void) {
    NQSI qsi=(NQSI)GetProcAddress(GetModuleHandleA("ntdll"),"NtQuerySystemInformation");
    printf("qsi=%p\n", qsi);
    unsigned long sz=0;
    long st = qsi(11,NULL,0,&sz);
    printf("st=0x%lX sz=%lu\n", st, sz);
    if (sz) {
        void* buf = malloc(sz*2);
        st = qsi(11,buf,sz*2,NULL);
        printf("st2=0x%lX\n", st);
        if (st == 0) {
            unsigned long nmod = *(unsigned long*)buf;
            printf("modules: %lu\n", nmod);
        }
        free(buf);
    }
    return 0;
}
