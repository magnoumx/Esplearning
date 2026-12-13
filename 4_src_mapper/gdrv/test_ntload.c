#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#pragma comment(lib, "ntdll.lib")
#pragma comment(lib, "advapi32.lib")
extern NTSTATUS NTAPI NtLoadDriver(PUNICODE_STRING);
extern NTSTATUS NTAPI NtUnloadDriver(PUNICODE_STRING);
extern NTSTATUS NTAPI RtlAdjustPrivilege(ULONG,BOOLEAN,BOOLEAN,PBOOLEAN);

int main(void) {
    BOOLEAN was; RtlAdjustPrivilege(10, TRUE, FALSE, &was);
    
    /* Create registry key */
    char svc[] = "GvTest99";
    char keyPath[256]; sprintf_s(keyPath, sizeof(keyPath), "SYSTEM\\CurrentControlSet\\Services\\%s", svc);
    HKEY hk;
    LONG rc = RegCreateKeyExA(HKEY_LOCAL_MACHINE, keyPath, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &hk, NULL);
    printf("RegCreateKey: %ld\n", rc);
    if (rc != 0) return 1;
    
    /* Set ImagePath */
    char dir[MAX_PATH]; GetModuleFileNameA(NULL, dir, MAX_PATH);
    char* s = strrchr(dir, '\\'); if(s) *(s+1)=0;
    char fullpath[MAX_PATH]; sprintf_s(fullpath, sizeof(fullpath), "%sGDrv3.sys", dir);
    wchar_t imgPath[MAX_PATH+10]; swprintf_s(imgPath, MAX_PATH+10, L"\\??\\%hs", fullpath);
    DWORD svcType = 1;
    RegSetValueExW(hk, L"ImagePath", 0, REG_EXPAND_SZ, (BYTE*)imgPath, (DWORD)(wcslen(imgPath)+1)*2);
    RegSetValueExW(hk, L"Type", 0, REG_DWORD, (BYTE*)&svcType, 4);
    RegCloseKey(hk);
    printf("Registry key created: %s\n", keyPath);
    printf("ImagePath: %ls\n", imgPath);
    
    /* NtLoadDriver */
    wchar_t regPath[512];
    swprintf_s(regPath, 512, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\%hs", svc);
    UNICODE_STRING us; us.Buffer = regPath; us.Length = (USHORT)(wcslen(regPath)*2); us.MaximumLength = us.Length+2;
    printf("Loading: %ls\n", regPath);
    NTSTATUS st = NtLoadDriver(&us);
    printf("NtLoadDriver: 0x%08X\n", (unsigned)st);
    
    /* Check device */
    HANDLE h = CreateFileW(L"\\\\.\\GIOV3", GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    printf("Device: %s\n", h != INVALID_HANDLE_VALUE ? "OPEN" : "FAIL");
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    
    /* Cleanup */
    NtUnloadDriver(&us);
    RegDeleteTreeA(HKEY_LOCAL_MACHINE, keyPath);
    printf("Cleaned\n");
    return 0;
}
