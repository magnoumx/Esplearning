#include <windows.h>
#include <stdio.h>
#pragma comment(lib, "ntdll.lib")
typedef struct {
    HANDLE Section; PVOID MappedBase; PVOID ImageBase;
    ULONG ImageSize; ULONG Flags; USHORT LoadOrderIndex;
    USHORT InitOrderIndex; USHORT LoadCount; USHORT OffsetToFileName;
    UCHAR FullPathName[256];
} RTL_MOD_INFO;
typedef struct { ULONG NumberOfModules; RTL_MOD_INFO Modules[1]; } RTL_MODS;
extern "C" NTSTATUS NTAPI NtQuerySystemInformation(ULONG cls, PVOID buf, ULONG sz, PULONG ret);
int main() {
    ULONG sz = 0;
    NtQuerySystemInformation(11, NULL, 0, &sz);
    printf("Required size: %lu\n", sz);
    if (sz == 0) { printf("NtQSI returned 0 size\n"); return 1; }
    void* buf = VirtualAlloc(NULL, sz * 2, MEM_COMMIT|MEM_RESERVE, PAGE_READWRITE);
    NTSTATUS st = NtQuerySystemInformation(11, buf, sz * 2, NULL);
    printf("Status: 0x%08X\n", (unsigned)st);
    if (st >= 0) {
        RTL_MODS* m = (RTL_MODS*)buf;
        printf("Modules: %lu\n", m->NumberOfModules);
        for (ULONG i = 0; i < m->NumberOfModules && i < 5; i++) {
            printf("  [%lu] %s @ %p\n", i,
                (char*)(m->Modules[i].FullPathName + m->Modules[i].OffsetToFileName),
                m->Modules[i].ImageBase);
        }
    }
    VirtualFree(buf, 0, MEM_RELEASE);
    return 0;
}
