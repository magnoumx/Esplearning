#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char** argv) {
    if (argc < 3) { printf("usage: inject <pid> <dll>\n"); return 2; }
    DWORD pid = (DWORD)strtoul(argv[1], NULL, 0);
    const char* dll = argv[2];
    HANDLE p = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                           PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                           FALSE, pid);
    if (!p) { printf("OpenProcess failed %lu\n", GetLastError()); return 3; }
    SIZE_T len = strlen(dll) + 1;
    void* remote = VirtualAllocEx(p, NULL, len, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) { printf("VirtualAllocEx failed %lu\n", GetLastError()); CloseHandle(p); return 4; }
    SIZE_T written = 0;
    if (!WriteProcessMemory(p, remote, dll, len, &written) || written != len) {
        printf("WriteProcessMemory failed %lu\n", GetLastError()); return 5;
    }
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    FARPROC load = GetProcAddress(k32, "LoadLibraryA");
    HANDLE th = CreateRemoteThread(p, NULL, 0, (LPTHREAD_START_ROUTINE)load, remote, 0, NULL);
    if (!th) { printf("CreateRemoteThread failed %lu\n", GetLastError()); return 6; }
    DWORD wait = WaitForSingleObject(th, 30000);
    DWORD code = 0;
    GetExitCodeThread(th, &code);
    printf("wait=%lu module=0x%lX\n", wait, (unsigned long)code);
    CloseHandle(th); CloseHandle(p);
    return 0;
}
