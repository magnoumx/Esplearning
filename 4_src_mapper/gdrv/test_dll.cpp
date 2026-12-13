#include <windows.h>
#include <stdio.h>
typedef long (__stdcall *NxMapFn)(LPCWSTR, LPCWSTR);
int main(int argc, char** argv) {
    if (argc < 3) { printf("Usage: test_dll.exe <gdrv.sys> <driver.sys>\n"); return 1; }
    HMODULE dll = LoadLibraryA("nxmap.dll");
    if (!dll) { printf("LoadLibrary failed: %lu\n", GetLastError()); return 1; }
    NxMapFn fn = (NxMapFn)GetProcAddress(dll, "NxMapDriver");
    if (!fn) { printf("GetProcAddress failed\n"); return 1; }
    wchar_t w1[MAX_PATH], w2[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, w1, MAX_PATH);
    MultiByteToWideChar(CP_ACP, 0, argv[2], -1, w2, MAX_PATH);
    printf("Mapping driver...\n");
    long status = fn(w1, w2);
    printf("Result: 0x%08lX (%s)\n", status, status >= 0 ? "SUCCESS" : "FAILED");
    FreeLibrary(dll);
    return status >= 0 ? 0 : 1;
}
