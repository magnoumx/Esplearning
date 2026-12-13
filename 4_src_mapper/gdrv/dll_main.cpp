#include "global.h"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    (void)hModule; (void)reserved;
    return TRUE;
}

extern "C" __declspec(dllexport) 
NTSTATUS NxMapDriver(PWCHAR gdrvPath, PWCHAR driverPath) {
    return WindLoadDriver(gdrvPath, driverPath, FALSE);
}

extern "C" __declspec(dllexport)
NTSTATUS NxUnmapDriver(PWCHAR driverPath) {
    return WindUnloadDriver(driverPath, 0);
}
