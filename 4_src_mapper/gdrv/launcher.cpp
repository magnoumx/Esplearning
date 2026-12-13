#include <windows.h>
#include <stdio.h>
int main(int argc, char** argv) {
    if (argc < 3) {
        printf("Usage: gdrv-mapper.exe <gdrv.sys> <driver.sys>\n");
        return 1;
    }
    char dir[MAX_PATH];
    GetModuleFileNameA(NULL, dir, MAX_PATH);
    char* s = strrchr(dir, '\\');
    if (s) *(s+1) = 0;
    char native[MAX_PATH];
    snprintf(native, sizeof native, "%sgdrv-native.exe", dir);
    char cmdline[MAX_PATH * 3];
    snprintf(cmdline, sizeof cmdline, "\"%s\" \"%s\" \"%s\"", native, argv[1], argv[2]);
    STARTUPINFOA si = {sizeof si};
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        printf("Failed to start native mapper: %lu\n", GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    printf("Mapper exit: 0x%lX\n", code);
    return (int)code;
}
