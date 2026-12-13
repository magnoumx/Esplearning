/* _test_ksld.cpp — Test KslD_working.sys IOCTL interface.
 * Run as admin after loading KslD via sc create + sc start.
 *
 * Build: cl /nologo /O2 _test_ksld.cpp /Fe:_test_ksld.exe advapi32.lib
 */
#include <windows.h>
#include <stdio.h>
#pragma comment(lib, "advapi32.lib")

#define IOCTL_KSLD 0x00222044u

static HANDLE g_dev = INVALID_HANDLE_VALUE;

static int ksld_open(void) {
    g_dev = CreateFileW(L"\\\\.\\MpKslDrv",
        GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, NULL);
    return g_dev != INVALID_HANDLE_VALUE;
}

/* Subcmd 0: get version */
static WORD ksld_version(void) {
    DWORD subcmd = 0;
    WORD ver = 0;
    DWORD ret = 0;
    DeviceIoControl(g_dev, IOCTL_KSLD, &subcmd, 4, &ver, 2, &ret, NULL);
    return ver;
}

/* Subcmd 0x11: read physical memory via MmMapIoSpace */
#pragma pack(push, 1)
typedef struct {
    DWORD subcmd;    /* 0x11 */
    DWORD phys_hi;
    DWORD phys_lo;
    DWORD offset;
    DWORD length;
} KSLD_PHYSREAD;
#pragma pack(pop)

static int ksld_read_phys(ULONG64 phys, void* out, DWORD size) {
    KSLD_PHYSREAD inp;
    DWORD ret = 0;
    inp.subcmd  = 0x11;
    inp.phys_hi = (DWORD)(phys >> 32);
    inp.phys_lo = (DWORD)(phys & 0xFFFFFFFF);
    inp.offset  = (DWORD)(phys & 0xFFF);
    inp.length  = size;
    return DeviceIoControl(g_dev, IOCTL_KSLD, &inp, sizeof(inp), out, size, &ret, NULL);
}

/* Subcmd 0x03: read virtual memory by process name */
static int ksld_read_vmem(const WCHAR* proc_name, ULONG64 addr, void* out, DWORD size) {
    DWORD name_bytes = (DWORD)(wcslen(proc_name) + 1) * sizeof(WCHAR);
    DWORD total = 0x18 + name_bytes;
    BYTE* buf = (BYTE*)calloc(1, total);
    if (!buf) return 0;

    *(DWORD*)(buf + 0x00) = 3;              /* subcmd */
    *(DWORD*)(buf + 0x04) = name_bytes;     /* name_len */
    *(ULONG64*)(buf + 0x08) = addr;         /* address */
    *(ULONG64*)(buf + 0x10) = size;         /* length */
    *(DWORD*)(buf + 0x14) = 0x18;           /* header_size - FIXED: should be at offset 0x14 */
    memcpy(buf + 0x18, proc_name, name_bytes);

    DWORD ret = 0;
    int ok = DeviceIoControl(g_dev, IOCTL_KSLD, buf, total, out, size, &ret, NULL);
    free(buf);
    return ok;
}

/* Subcmd 0x07: get module base by name */
static ULONG64 ksld_module_base(const WCHAR* proc_name) {
    DWORD name_bytes = (DWORD)(wcslen(proc_name) + 1) * sizeof(WCHAR);
    DWORD total = 0x0C + name_bytes;
    BYTE* buf = (BYTE*)calloc(1, total);
    if (!buf) return 0;

    *(DWORD*)(buf + 0x00) = 7;              /* subcmd */
    *(DWORD*)(buf + 0x04) = name_bytes;     /* name_len */
    *(DWORD*)(buf + 0x08) = 0x0C;           /* header_size */
    memcpy(buf + 0x0C, proc_name, name_bytes);

    ULONG64 base = 0;
    DWORD ret = 0;
    DeviceIoControl(g_dev, IOCTL_KSLD, buf, total, &base, 8, &ret, NULL);
    free(buf);
    return base;
}

int main(void) {
    freopen("C:\\Users\\om466\\ksld_test.log", "w", stdout);
    setvbuf(stdout, NULL, _IONBF, 0);

    printf("=== KslD Test ===\n");

    /* Step 1: Load the driver */
    printf("[1] Loading KslD_working.sys...\n");
    {
        SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
        if (!scm) { printf("[-] OpenSCManager failed: %lu\n", GetLastError()); return 1; }

        WCHAR path[MAX_PATH];
        GetCurrentDirectoryW(MAX_PATH, path);
        wcscat(path, L"\\KslD_working.sys");

        SC_HANDLE svc = CreateServiceW(scm, L"KslDTest", L"KslDTest",
            SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START,
            SERVICE_ERROR_IGNORE, path, NULL, NULL, NULL, NULL, NULL);
        if (!svc && GetLastError() == ERROR_SERVICE_EXISTS)
            svc = OpenServiceW(scm, L"KslDTest", SERVICE_ALL_ACCESS);
        if (!svc) { printf("[-] CreateService failed: %lu\n", GetLastError()); return 1; }

        if (!StartServiceW(svc, 0, NULL) && GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) {
            printf("[-] StartService failed: %lu\n", GetLastError());
            DeleteService(svc);
            CloseServiceHandle(svc); CloseServiceHandle(scm);
            return 1;
        }
        printf("[+] Driver loaded\n");
        CloseServiceHandle(svc); CloseServiceHandle(scm);
    }

    /* Step 2: Open device */
    printf("[2] Opening device...\n");
    if (!ksld_open()) {
        printf("[-] Failed to open \\\\.\\ MpKslDrv: %lu\n", GetLastError());
        return 1;
    }
    printf("[+] Device opened\n");

    /* Step 3: Get version */
    WORD ver = ksld_version();
    printf("[3] Version: 0x%04X\n", ver);

    /* Step 4: Read physical memory at 0x1000 */
    printf("[4] Reading physical memory at 0x1000...\n");
    BYTE phys_buf[16] = {0};
    if (ksld_read_phys(0x1000, phys_buf, 16)) {
        printf("[+] Phys 0x1000: ");
        for (int i = 0; i < 16; i++) printf("%02X ", phys_buf[i]);
        printf("\n");
    } else {
        printf("[-] Phys read failed: %lu\n", GetLastError());
    }

    /* Step 5: Try reading ROB RUN process memory */
    printf("[5] Looking for ROB RUN...\n");
    ULONG64 ga_base = ksld_module_base(L"ROB RUN.exe");
    printf("    Module base of ROB RUN.exe: 0x%llX\n", ga_base);

    if (ga_base) {
        BYTE header[64] = {0};
        if (ksld_read_vmem(L"ROB RUN.exe", ga_base, header, 64)) {
            printf("[+] ROB RUN header: ");
            for (int i = 0; i < 16; i++) printf("%02X ", header[i]);
            printf("\n");
        } else {
            printf("[-] VMem read failed: %lu\n", GetLastError());
        }
    }

    CloseHandle(g_dev);

    /* Step 6: Cleanup driver */
    printf("[6] Cleaning up...\n");
    {
        SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
        SC_HANDLE svc = OpenServiceW(scm, L"KslDTest", SERVICE_STOP | DELETE);
        if (svc) {
            SERVICE_STATUS ss;
            ControlService(svc, SERVICE_CONTROL_STOP, &ss);
            DeleteService(svc);
            CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
    }
    printf("[+] Done\n");
    return 0;
}
