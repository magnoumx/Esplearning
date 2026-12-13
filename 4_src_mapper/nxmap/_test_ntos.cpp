#include <windows.h>
#include <stdio.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
typedef NTSTATUS (NTAPI *pNtQSI)(ULONG, PVOID, ULONG, PULONG);
int main() {
    // Method 1: NtQuerySystemInformation(SystemModuleInformation=11)
    pNtQSI NtQSI = (pNtQSI)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQuerySystemInformation");
    ULONG size = 0;
    NTSTATUS st = NtQSI(11, NULL, 0, &size);
    printf("NtQSI(11) status=0x%08X size=%u\n", (unsigned)st, size);
    if (size > 0) {
        void* buf = malloc(size);
        st = NtQSI(11, buf, size, &size);
        printf("NtQSI(11) fill status=0x%08X\n", (unsigned)st);
        if (st == 0) {
            struct { ULONG Count; struct { PVOID Pad[2]; PVOID Base; ULONG Size; ULONG Flags;
                     USHORT Index; USHORT Unknown; USHORT LoadCount; USHORT NameOffset;
                     char Name[256]; } Modules[1]; } *info = decltype(info)(buf);
            printf("Module count: %u\n", info->Count);
            if (info->Count > 0) {
                printf("First: base=%p size=%u name=%s\n", info->Modules[0].Base, info->Modules[0].Size, info->Modules[0].Name + info->Modules[0].NameOffset);
            }
        }
        free(buf);
    }
    // Method 2: EnumDeviceDrivers
    LPVOID drivers[16]; DWORD needed = 0;
    if (EnumDeviceDrivers(drivers, sizeof drivers, &needed)) {
        DWORD count = needed / sizeof(LPVOID);
        printf("EnumDeviceDrivers: count=%u\n", count);
        for (DWORD i = 0; i < count && i < 5; i++) {
            char name[64] = {0};
            GetDeviceDriverBaseNameA(drivers[i], name, sizeof name);
            printf("  [%u] base=%p name=%s\n", i, drivers[i], name);
        }
    }
    return 0;
}
