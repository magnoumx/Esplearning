/* nxmap_v3.cpp — Stealth kernel driver mapper via GDrv3 physmem R/W.
 *
 * Maps a driver into kernel pool WITHOUT using sc create/start.
 * The driver never appears in PsLoadedModuleList or SCM — invisible to EAC.
 *
 * Technique: Hijack a rarely-used syscall's code (same as CI patch approach),
 * write shellcode that allocates pool / calls DriverEntry, trigger from usermode.
 *
 * Usage: nxmap_v3.exe <driver.sys>
 *   Run as admin, BEFORE launching the game.
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winternl.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifndef min
#define min(a,b) ((a)<(b)?(a):(b))
#endif
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ntdll.lib")
#pragma comment(lib, "psapi.lib")

/* ---- GDrv3 IOCTL interface ---- */
#define IOCTL_GIO_MAP    ((ULONG)((0xC350 << 16) | (0 << 14) | (0x803 << 2) | 0))
#define IOCTL_GIO_UNMAP  ((ULONG)((0xC350 << 16) | (0 << 14) | (0x804 << 2) | 0))

static HANDLE g_gio = INVALID_HANDLE_VALUE;
static char g_svc_name[64] = {0};

static BYTE* gio_map_page(ULONG64 phys_page) {
    struct { ULONG64 offset; ULONG64 size; } mi = { phys_page & ~0xFFFULL, 0x1000 };
    struct { ULONG64 base; ULONG64 actual; } mo = { 0 };
    DWORD ret = 0;
    if (!DeviceIoControl(g_gio, IOCTL_GIO_MAP, &mi, 16, &mo, 16, &ret, NULL) || !mo.base)
        return NULL;
    return (BYTE*)(uintptr_t)mo.base;
}

static void gio_unmap_page(BYTE* ptr) {
    struct { ULONG64 addr; ULONG64 pad; } ui = { (ULONG64)(uintptr_t)ptr, 0 };
    DWORD ret = 0;
    DeviceIoControl(g_gio, IOCTL_GIO_UNMAP, &ui, 16, NULL, 0, &ret, NULL);
}

static int phys_read(ULONG64 pa, void* out, DWORD size) {
    BYTE* dst = (BYTE*)out;
    DWORD done = 0;
    while (done < size) {
        BYTE* mapped = gio_map_page(pa + done);
        if (!mapped) return 0;
        DWORD off = (DWORD)((pa + done) & 0xFFF);
        DWORD chunk = 0x1000 - off;
        if (chunk > size - done) chunk = size - done;
        memcpy(dst + done, mapped + off, chunk);
        gio_unmap_page(mapped);
        done += chunk;
    }
    return 1;
}

static int phys_write(ULONG64 pa, const void* data, DWORD size) {
    const BYTE* src = (const BYTE*)data;
    DWORD done = 0;
    while (done < size) {
        BYTE* mapped = gio_map_page(pa + done);
        if (!mapped) return 0;
        DWORD off = (DWORD)((pa + done) & 0xFFF);
        DWORD chunk = 0x1000 - off;
        if (chunk > size - done) chunk = size - done;
        memcpy(mapped + off, src + done, chunk);
        gio_unmap_page(mapped);
        done += chunk;
    }
    return 1;
}

static ULONG64 phys_u64(ULONG64 pa) { ULONG64 v = 0; phys_read(pa, &v, 8); return v; }

/* ---- Page table walk ---- */
static ULONG64 g_sys_cr3 = 0;

static ULONG64 virt_to_phys(ULONG64 cr3, ULONG64 va) {
    ULONG64 e4 = phys_u64((cr3 & ~0xFFFULL) + ((va >> 39) & 0x1FF) * 8);
    if (!(e4 & 1)) return 0;
    ULONG64 e3 = phys_u64((e4 & 0xFFFFFFFFF000ULL) + ((va >> 30) & 0x1FF) * 8);
    if (!(e3 & 1)) return 0;
    if (e3 & 0x80) return (e3 & 0xFFFFC0000000ULL) + (va & 0x3FFFFFFFULL);
    ULONG64 e2 = phys_u64((e3 & 0xFFFFFFFFF000ULL) + ((va >> 21) & 0x1FF) * 8);
    if (!(e2 & 1)) return 0;
    if (e2 & 0x80) return (e2 & 0xFFFFFFE00000ULL) + (va & 0x1FFFFFULL);
    ULONG64 e1 = phys_u64((e2 & 0xFFFFFFFFF000ULL) + ((va >> 12) & 0x1FF) * 8);
    if (!(e1 & 1)) return 0;
    return (e1 & 0xFFFFFFFFF000ULL) + (va & 0xFFFULL);
}

/* ---- Kernel virtual memory R/W via physmem ---- */
static int kread(ULONG64 kva, void* out, DWORD size) {
    BYTE* dst = (BYTE*)out;
    DWORD done = 0;
    while (done < size) {
        ULONG64 pa = virt_to_phys(g_sys_cr3, kva + done);
        if (!pa) return 0;
        DWORD chunk = 0x1000 - (DWORD)((kva + done) & 0xFFF);
        if (chunk > size - done) chunk = size - done;
        if (!phys_read(pa, dst + done, chunk)) return 0;
        done += chunk;
    }
    return 1;
}

static int kwrite(ULONG64 kva, const void* data, DWORD size) {
    const BYTE* src = (const BYTE*)data;
    DWORD done = 0;
    while (done < size) {
        ULONG64 pa = virt_to_phys(g_sys_cr3, kva + done);
        if (!pa) return 0;
        DWORD chunk = 0x1000 - (DWORD)((kva + done) & 0xFFF);
        if (chunk > size - done) chunk = size - done;
        if (!phys_write(pa, src + done, chunk)) return 0;
        done += chunk;
    }
    return 1;
}

static ULONG64 ku64(ULONG64 a) { ULONG64 v = 0; kread(a, &v, 8); return v; }

/* ---- Find ntoskrnl base ---- */
static ULONG64 g_ntos = 0;

static ULONG64 find_ntos(void) {
    LPVOID drv[1024]; DWORD needed;
    if (!EnumDeviceDrivers(drv, sizeof drv, &needed)) return 0;
    for (DWORD i = 0; i < needed / sizeof(LPVOID); i++) {
        if (!drv[i]) continue;
        char nm[64]; GetDeviceDriverBaseNameA(drv[i], nm, 64);
        if (!_stricmp(nm, "ntoskrnl.exe") || !_stricmp(nm, "ntkrnlmp.exe"))
            return (ULONG64)(uintptr_t)drv[i];
    }
    printf("[*] Scanning physical memory for ntoskrnl...\n");
    for (ULONG64 p = 0x100000; p < 0x80000000ULL; p += 0x1000) {
        USHORT mz = 0; phys_read(p, &mz, 2);
        if (mz != 0x5A4D) continue;
        LONG pe_off = 0; phys_read(p + 0x3C, &pe_off, 4);
        if (pe_off < 0x40 || pe_off > 0x400) continue;
        ULONG pe_sig = 0; phys_read(p + pe_off, &pe_sig, 4);
        if (pe_sig != 0x4550) continue;
        USHORT subsys = 0; phys_read(p + pe_off + 0x5C, &subsys, 2);
        if (subsys != 1) continue;
        ULONG imgsize = 0; phys_read(p + pe_off + 0x50, &imgsize, 4);
        if (imgsize < 0x800000) continue;
        ULONG exp_rva = 0; phys_read(p + pe_off + 0x88, &exp_rva, 4);
        if (!exp_rva) continue;
        ULONG name_rva = 0; phys_read(p + exp_rva + 12, &name_rva, 4);
        char ename[16] = {0}; phys_read(p + name_rva, ename, 15);
        if (strstr(ename, "ntos") || strstr(ename, "NTOS")) {
            ULONG64 vbase = 0; phys_read(p + pe_off + 0x30, &vbase, 8);
            printf("[+] ntoskrnl phys=0x%llX virt=0x%llX\n", p, vbase);
            return vbase;
        }
    }
    return 0;
}

/* ---- Find System CR3 ---- */
static int find_cr3(void) {
    int pml4_idx = (int)((g_ntos >> 39) & 0x1FF);
    printf("[*] Scanning for System CR3 (PML4 idx=%d)...\n", pml4_idx);
    for (ULONG64 pa = 0x1000; pa < 0x100000000ULL; pa += 0x1000) {
        ULONG64 pml4e = phys_u64(pa + pml4_idx * 8);
        if (!(pml4e & 1)) continue;
        ULONG64 test_pa = virt_to_phys(pa, g_ntos);
        if (!test_pa) continue;
        USHORT mz = 0; phys_read(test_pa, &mz, 2);
        if (mz == 0x5A4D) {
            g_sys_cr3 = pa;
            HMODULE uNt = LoadLibraryExA("ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
            if (uNt) {
                ULONG64 psis_off = (ULONG64)GetProcAddress(uNt, "PsInitialSystemProcess") - (ULONG64)uNt;
                FreeLibrary(uNt);
                ULONG64 eproc = ku64(g_ntos + psis_off);
                if (eproc) {
                    ULONG64 dtb = ku64(eproc + 0x28);
                    if (dtb && (dtb & 0xFFF) == 0) {
                        printf("[+] System EPROCESS=0x%llX DTB=0x%llX\n", eproc, dtb);
                        g_sys_cr3 = dtb;
                        return 1;
                    }
                }
            }
            printf("[+] CR3=0x%llX (PML4 scan)\n", pa);
            return 1;
        }
        if ((pa & 0xFFFFFFF) == 0) printf("[*]   0x%llX...\n", pa);
    }
    return 0;
}

/* ---- Resolve export from kernel module ---- */
static ULONG64 resolve_export(ULONG64 base, const char* name) {
    IMAGE_DOS_HEADER dos; if (!kread(base, &dos, sizeof dos) || dos.e_magic != 0x5A4D) return 0;
    IMAGE_NT_HEADERS64 nt; if (!kread(base + dos.e_lfanew, &nt, sizeof nt)) return 0;
    ULONG exp_rva = nt.OptionalHeader.DataDirectory[0].VirtualAddress;
    if (!exp_rva) return 0;
    IMAGE_EXPORT_DIRECTORY exp; if (!kread(base + exp_rva, &exp, sizeof exp)) return 0;
    ULONG* names = (ULONG*)malloc(exp.NumberOfNames * 4);
    USHORT* ords = (USHORT*)malloc(exp.NumberOfNames * 2);
    ULONG* funcs = (ULONG*)malloc(exp.NumberOfFunctions * 4);
    kread(base + exp.AddressOfNames, names, exp.NumberOfNames * 4);
    kread(base + exp.AddressOfNameOrdinals, ords, exp.NumberOfNames * 2);
    kread(base + exp.AddressOfFunctions, funcs, exp.NumberOfFunctions * 4);
    ULONG64 result = 0;
    for (ULONG i = 0; i < exp.NumberOfNames; i++) {
        char fn[128] = {0}; kread(base + names[i], fn, 127);
        if (strcmp(fn, name) == 0) { result = base + funcs[ords[i]]; break; }
    }
    free(names); free(ords); free(funcs);
    return result;
}

/* ---- Syscall code hijack primitive ---- */
/* Overwrites a kernel function's code with shellcode, calls it from usermode,
 * reads result, restores original bytes. Works because HVCI is OFF. */

#define HIJACK_SAVE_SIZE 256

static ULONG64 g_hijack_func = 0;      /* kernel VA of hijacked function */
static BYTE g_hijack_orig[HIJACK_SAVE_SIZE]; /* saved original bytes */

typedef NTSTATUS(NTAPI* fnNtABE)(PVOID);  /* NtAddBootEntry prototype */
static fnNtABE g_NtABE = NULL;

/* Extract syscall number from ntdll stub: mov eax, <num> = 4C 8B D1 B8 xx xx 00 00 */
static int get_syscall_number(const char* name) {
    FARPROC f = GetProcAddress(GetModuleHandleA("ntdll.dll"), name);
    if (!f) return -1;
    BYTE* p = (BYTE*)f;
    /* Pattern: 4C 8B D1 B8 xx xx 00 00 (mov r10,rcx; mov eax,NNN) */
    for (int i = 0; i < 20; i++) {
        if (p[i] == 0xB8 && p[i+3] == 0x00 && p[i+4] == 0x00) {
            return *(unsigned short*)(p + i + 1);
        }
    }
    return -1;
}

/* Find kernel address of an exported ntoskrnl function.
 * Load ntoskrnl.exe as data in usermode, get RVA, add kernel base. */
static ULONG64 resolve_ntos_func(const char* name) {
    /* First try ntoskrnl exports (works for many functions) */
    ULONG64 addr = resolve_export(g_ntos, name);
    if (addr) return addr;
    /* Fallback: load ntoskrnl as data, get offset */
    HMODULE uNt = LoadLibraryExA("ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!uNt) return 0;
    FARPROC f = GetProcAddress(uNt, name);
    ULONG64 result = 0;
    if (f) result = g_ntos + ((ULONG64)f - (ULONG64)uNt);
    FreeLibrary(uNt);
    return result;
}

static int hijack_init(void) {
    /* Use an exported ntoskrnl function we can call from usermode.
     * We proved CI code patching works, so we know kernel code pages
     * are writable via physmem. Use any Nt function callable via ntdll. */
    HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
    if (!hNtdll) { printf("[-] No ntdll\n"); return 0; }
    /* Candidates: exported by BOTH ntoskrnl and ntdll */
    const char* candidates[] = {
        "NtTraceControl",
        "NtSetDebugFilterState",
        "NtAddBootEntry",
        "NtModifyBootEntry",
        "NtQueryIntervalProfile",
        "NtConvertBetweenAuxiliaryCounterAndPerformanceCounter",
        NULL
    };
    for (int i = 0; candidates[i]; i++) {
        FARPROC uaddr = GetProcAddress(hNtdll, candidates[i]);
        if (!uaddr) continue;
        ULONG64 kaddr = resolve_ntos_func(candidates[i]);
        if (!kaddr) continue;
        BYTE probe[4]; kread(kaddr, probe, 4);
        if (probe[0] == 0 && probe[1] == 0) continue;
        g_hijack_func = kaddr;
        g_NtABE = (fnNtABE)uaddr;
        printf("[+] Hijack: %s kernel=0x%llX\n", candidates[i], kaddr);
        printf("[+] Prologue: %02X %02X %02X %02X\n", probe[0], probe[1], probe[2], probe[3]);
        return 1;
    }
    printf("[-] No suitable function found\n");
    return 0;
}

/* Execute shellcode in kernel context.
 * sc/sc_len: the shellcode bytes.
 * result_offset: offset in shellcode where ULONG64 result is stored.
 * Returns the ULONG64 result. */
static ULONG64 hijack_exec(BYTE* sc, int sc_len, int result_offset) {
    if (!g_hijack_func || !g_NtABE) return 0;
    if (sc_len > HIJACK_SAVE_SIZE) return 0;

    /* Save original function bytes */
    kread(g_hijack_func, g_hijack_orig, HIJACK_SAVE_SIZE);

    /* Write shellcode */
    kwrite(g_hijack_func, sc, sc_len);
    /* Zero the result slot */
    ULONG64 zero = 0;
    kwrite(g_hijack_func + result_offset, &zero, 8);

    /* Verify write */
    BYTE verify[8];
    kread(g_hijack_func, verify, 8);
    if (memcmp(verify, sc, 8) != 0) {
        printf("[-] Code patch failed (HVCI?)\n");
        kwrite(g_hijack_func, g_hijack_orig, HIJACK_SAVE_SIZE);
        return 0;
    }

    /* Call from usermode — triggers our shellcode in kernel */
    g_NtABE(NULL);
    Sleep(10);

    /* Read result */
    ULONG64 result = 0;
    kread(g_hijack_func + result_offset, &result, 8);

    /* Restore original bytes */
    kwrite(g_hijack_func, g_hijack_orig, HIJACK_SAVE_SIZE);

    return result;
}

/* ---- Kernel pool allocation via hijack ---- */
static ULONG64 alloc_pool(ULONG size) {
    ULONG64 pAlloc = resolve_export(g_ntos, "ExAllocatePool2");
    int is_pool2 = (pAlloc != 0);
    if (!pAlloc) pAlloc = resolve_export(g_ntos, "ExAllocatePoolWithTag");
    if (!pAlloc) { printf("[-] No allocator\n"); return 0; }

    /*  Shellcode layout (< 128 bytes):
     *    sub rsp, 28h       ; shadow space
     *    mov rcx, flag      ; pool flag
     *    mov edx, size      ; byte count
     *    mov r8d, tag       ; pool tag
     *    mov rax, <alloc>   ; allocator address
     *    call rax
     *    add rsp, 28h
     *    mov [rip+X], rax   ; store result at offset 120
     *    xor eax, eax       ; return STATUS_SUCCESS
     *    ret
     *    <pad to 120>
     *    dq 0               ; result at offset 120
     */
    BYTE sc[128] = {0};
    int p = 0;

    /* sub rsp, 0x28 */
    sc[p++] = 0x48; sc[p++] = 0x83; sc[p++] = 0xEC; sc[p++] = 0x28;

    if (is_pool2) {
        /* mov rcx, 0x40 (POOL_FLAG_NON_PAGED) */
        sc[p++] = 0x48; sc[p++] = 0xC7; sc[p++] = 0xC1;
        *(ULONG*)(sc + p) = 0x40; p += 4;
    } else {
        /* mov ecx, 0 (NonPagedPool) */
        sc[p++] = 0xB9; *(ULONG*)(sc + p) = 0; p += 4;
    }
    /* mov edx, size */
    sc[p++] = 0xBA; *(ULONG*)(sc + p) = size; p += 4;
    /* mov r8d, 'NxMp' */
    sc[p++] = 0x41; sc[p++] = 0xB8; *(ULONG*)(sc + p) = 'pMxN'; p += 4;
    /* mov rax, <allocator> */
    sc[p++] = 0x48; sc[p++] = 0xB8; *(ULONG64*)(sc + p) = pAlloc; p += 8;
    /* call rax */
    sc[p++] = 0xFF; sc[p++] = 0xD0;
    /* add rsp, 0x28 */
    sc[p++] = 0x48; sc[p++] = 0x83; sc[p++] = 0xC4; sc[p++] = 0x28;
    /* mov [rip+X], rax — store at offset 120 */
    int rip_off = 120 - (p + 7);
    sc[p++] = 0x48; sc[p++] = 0x89; sc[p++] = 0x05;
    *(LONG*)(sc + p) = rip_off; p += 4;
    /* xor eax, eax; ret */
    sc[p++] = 0x31; sc[p++] = 0xC0;
    sc[p++] = 0xC3;

    printf("[+] Alloc shellcode: %d bytes\n", p);
    ULONG64 result = hijack_exec(sc, 128, 120);
    if (!result || (result >> 48) != 0xFFFF) {
        printf("[-] Pool alloc failed: 0x%llX\n", result);
        return 0;
    }
    printf("[+] Pool: 0x%llX (%u bytes)\n", result, size);
    return result;
}

/* ---- Call a kernel function via hijack ---- */
static NTSTATUS call_kernel_func(ULONG64 func_addr, ULONG64 arg1, ULONG64 arg2) {
    /* Shellcode: call func(arg1, arg2), store NTSTATUS result */
    BYTE sc[128] = {0};
    int p = 0;

    /* sub rsp, 0x28 */
    sc[p++] = 0x48; sc[p++] = 0x83; sc[p++] = 0xEC; sc[p++] = 0x28;
    /* mov rcx, arg1 */
    sc[p++] = 0x48; sc[p++] = 0xB9; *(ULONG64*)(sc + p) = arg1; p += 8;
    /* mov rdx, arg2 */
    sc[p++] = 0x48; sc[p++] = 0xBA; *(ULONG64*)(sc + p) = arg2; p += 8;
    /* mov rax, func */
    sc[p++] = 0x48; sc[p++] = 0xB8; *(ULONG64*)(sc + p) = func_addr; p += 8;
    /* call rax */
    sc[p++] = 0xFF; sc[p++] = 0xD0;
    /* add rsp, 0x28 */
    sc[p++] = 0x48; sc[p++] = 0x83; sc[p++] = 0xC4; sc[p++] = 0x28;
    /* mov [rip+X], rax — store at offset 120 */
    int rip_off = 120 - (p + 7);
    sc[p++] = 0x48; sc[p++] = 0x89; sc[p++] = 0x05;
    *(LONG*)(sc + p) = rip_off; p += 4;
    /* xor eax, eax; ret */
    sc[p++] = 0x31; sc[p++] = 0xC0;
    sc[p++] = 0xC3;

    ULONG64 result = hijack_exec(sc, 128, 120);
    return (NTSTATUS)(LONG)result;
}

/* ---- PE manual mapper ---- */
static int map_driver(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) { printf("[-] Cannot open %s\n", path); return 0; }
    fseek(f, 0, SEEK_END); long fsize = ftell(f); fseek(f, 0, SEEK_SET);
    BYTE* raw = (BYTE*)malloc(fsize);
    fread(raw, 1, fsize, f); fclose(f);

    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)raw;
    IMAGE_NT_HEADERS64* nt = (IMAGE_NT_HEADERS64*)(raw + dos->e_lfanew);
    ULONG image_size = nt->OptionalHeader.SizeOfImage;
    ULONG entry_rva = nt->OptionalHeader.AddressOfEntryPoint;
    ULONG64 preferred = nt->OptionalHeader.ImageBase;

    printf("[+] PE: size=%uKB entry=RVA 0x%X sections=%u\n",
           image_size / 1024, entry_rva, nt->FileHeader.NumberOfSections);

    /* 1. Allocate kernel pool */
    ULONG64 pool = alloc_pool(image_size);
    if (!pool) { free(raw); return 0; }

    /* 2. Zero the pool */
    BYTE* zeros = (BYTE*)calloc(1, 0x1000);
    for (ULONG off = 0; off < image_size; off += 0x1000)
        kwrite(pool + off, zeros, min(0x1000, image_size - off));
    free(zeros);

    /* 3. Copy PE headers */
    printf("[+] Copying headers (%u bytes)\n", nt->OptionalHeader.SizeOfHeaders);
    kwrite(pool, raw, nt->OptionalHeader.SizeOfHeaders);

    /* 4. Copy sections */
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (USHORT i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (sec[i].SizeOfRawData == 0) continue;
        printf("[+] Section %.8s -> pool+0x%X (%u bytes)\n",
               sec[i].Name, sec[i].VirtualAddress, sec[i].SizeOfRawData);
        kwrite(pool + sec[i].VirtualAddress, raw + sec[i].PointerToRawData, sec[i].SizeOfRawData);
    }

    /* 5. Process relocations */
    ULONG64 delta = pool - preferred;
    if (delta) {
        ULONG reloc_rva = nt->OptionalHeader.DataDirectory[5].VirtualAddress;
        ULONG reloc_size = nt->OptionalHeader.DataDirectory[5].Size;
        if (reloc_rva && reloc_size) {
            BYTE* reloc_data = (BYTE*)malloc(reloc_size);
            kread(pool + reloc_rva, reloc_data, reloc_size);
            ULONG pos = 0;
            int reloc_count = 0;
            while (pos < reloc_size) {
                ULONG page_rva = *(ULONG*)(reloc_data + pos);
                ULONG block_size = *(ULONG*)(reloc_data + pos + 4);
                if (!block_size) break;
                ULONG count = (block_size - 8) / 2;
                USHORT* entries = (USHORT*)(reloc_data + pos + 8);
                for (ULONG j = 0; j < count; j++) {
                    USHORT type = entries[j] >> 12;
                    USHORT off = entries[j] & 0xFFF;
                    if (type == 10) { /* IMAGE_REL_BASED_DIR64 */
                        ULONG64 val = ku64(pool + page_rva + off);
                        val += delta;
                        kwrite(pool + page_rva + off, &val, 8);
                        reloc_count++;
                    }
                }
                pos += block_size;
            }
            free(reloc_data);
            printf("[+] Relocations: %d fixups (delta=0x%llX)\n", reloc_count, delta);
        }
    }

    /* 6. Resolve imports */
    ULONG imp_rva = nt->OptionalHeader.DataDirectory[1].VirtualAddress;
    if (imp_rva) {
        int imp_count = 0, imp_fail = 0;
        for (ULONG off = 0; ; off += 20) {
            BYTE desc[20]; kread(pool + imp_rva + off, desc, 20);
            ULONG name_rva = *(ULONG*)(desc + 12);
            ULONG ilt_rva = *(ULONG*)(desc + 0);
            ULONG iat_rva = *(ULONG*)(desc + 16);
            if (!name_rva) break;
            char dll[128] = {0}; kread(pool + name_rva, dll, 127);
            if (!ilt_rva) ilt_rva = iat_rva;
            for (ULONG idx = 0; ; idx++) {
                ULONG64 thunk = ku64(pool + ilt_rva + idx * 8);
                if (!thunk) break;
                if (thunk & (1ULL << 63)) continue; /* ordinal */
                char fname[128] = {0};
                kread(pool + (ULONG)(thunk & 0x7FFFFFFF) + 2, fname, 127);
                ULONG64 func = resolve_export(g_ntos, fname);
                if (func) {
                    kwrite(pool + iat_rva + idx * 8, &func, 8);
                    imp_count++;
                } else {
                    printf("[!] Unresolved: %s!%s\n", dll, fname);
                    imp_fail++;
                }
            }
        }
        printf("[+] Imports: %d resolved, %d failed\n", imp_count, imp_fail);
    }

    /* 7. Update ImageBase */
    kwrite(pool + dos->e_lfanew + 0x30, &pool, 8);

    /* 8. Erase PE header from mapped image (stealth) */
    BYTE hdr_zero[0x200] = {0};
    kwrite(pool, hdr_zero, sizeof hdr_zero);
    printf("[+] PE headers erased\n");

    /* 9. Call DriverEntry via hijack */
    ULONG64 entry = pool + entry_rva;
    printf("[+] Calling DriverEntry at 0x%llX...\n", entry);
    NTSTATUS st = call_kernel_func(entry, 0, 0);
    printf("[+] DriverEntry returned: 0x%X\n", (unsigned)st);

    free(raw);
    return (st == 0) ? 1 : 0;
}

/* ---- GDrv3 service loader/cleaner ---- */
static int load_gdrv(void) {
    char src[MAX_PATH], dst[MAX_PATH];
    GetModuleFileNameA(NULL, src, MAX_PATH);
    char* sl = strrchr(src, '\\');
    if (sl) strcpy(sl + 1, "GDrv3.sys");
    GetTempPathA(MAX_PATH, dst);
    strcat(dst, "gdrv3.sys");
    CopyFileA(src, dst, FALSE);

    LARGE_INTEGER pc; QueryPerformanceCounter(&pc);
    sprintf(g_svc_name, "Gio%08X", (unsigned)(pc.QuadPart & 0xFFFFFFFF));

    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    if (!scm) return 0;
    wchar_t wpath[MAX_PATH]; MultiByteToWideChar(CP_ACP, 0, dst, -1, wpath, MAX_PATH);
    wchar_t wsvc[64]; MultiByteToWideChar(CP_ACP, 0, g_svc_name, -1, wsvc, 64);
    SC_HANDLE svc = CreateServiceW(scm, wsvc, wsvc, SERVICE_ALL_ACCESS,
        SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START, SERVICE_ERROR_IGNORE,
        wpath, NULL, NULL, NULL, NULL, NULL);
    if (!svc) svc = OpenServiceW(scm, wsvc, SERVICE_ALL_ACCESS);
    if (!svc) { CloseServiceHandle(scm); return 0; }
    if (!StartServiceW(svc, 0, NULL)) {
        DWORD err = GetLastError();
        if (err != ERROR_SERVICE_ALREADY_RUNNING && err != 183) {
            printf("    StartService failed: %lu\n", err);
            DeleteService(svc); CloseServiceHandle(svc); CloseServiceHandle(scm);
            g_gio = CreateFileW(L"\\\\.\\GIOV3", GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            return g_gio != INVALID_HANDLE_VALUE;
        }
    }
    CloseServiceHandle(svc); CloseServiceHandle(scm);
    Sleep(1000);
    g_gio = CreateFileW(L"\\\\.\\GIOV3", GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    return g_gio != INVALID_HANDLE_VALUE;
}

static void unload_gdrv(void) {
    if (g_gio != INVALID_HANDLE_VALUE) { CloseHandle(g_gio); g_gio = INVALID_HANDLE_VALUE; }
    wchar_t wsvc[64]; MultiByteToWideChar(CP_ACP, 0, g_svc_name, -1, wsvc, 64);
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (scm) {
        SC_HANDLE svc = OpenServiceW(scm, wsvc, SERVICE_STOP | DELETE);
        if (svc) {
            SERVICE_STATUS ss; ControlService(svc, SERVICE_CONTROL_STOP, &ss);
            DeleteService(svc); CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
    }
    char tmp[MAX_PATH]; GetTempPathA(MAX_PATH, tmp); strcat(tmp, "gdrv3.sys");
    DeleteFileA(tmp);
    char kp[256]; sprintf(kp, "SYSTEM\\CurrentControlSet\\Services\\%s", g_svc_name);
    RegDeleteTreeA(HKEY_LOCAL_MACHINE, kp);
}

/* ---- Main ---- */
int main(int argc, char* argv[]) {
    printf("NxMap v3 - Stealth Manual Mapper\n\n");
    if (argc < 2) { printf("Usage: nxmap_v3.exe <driver.sys>\n"); return 1; }

    printf("[1] Loading GDrv3...\n");
    if (!load_gdrv()) {
        printf("[-] GDrv3 failed — trying existing device...\n");
        g_gio = CreateFileW(L"\\\\.\\GIOV3", GENERIC_READ | GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (g_gio == INVALID_HANDLE_VALUE) {
            printf("[-] No GDrv3 device\n"); return 1;
        }
    }

    printf("[2] Finding ntoskrnl...\n");
    g_ntos = find_ntos();
    if (!g_ntos) { printf("[-] FAIL\n"); unload_gdrv(); return 1; }
    printf("[+] ntoskrnl: 0x%llX\n", g_ntos);

    printf("[3] Finding System CR3...\n");
    if (!find_cr3()) { printf("[-] FAIL\n"); unload_gdrv(); return 1; }

    printf("[4] Setting up syscall hijack...\n");
    if (!hijack_init()) { unload_gdrv(); return 1; }

    printf("[5] Mapping %s...\n", argv[1]);
    int ok = map_driver(argv[1]);

    printf("[6] Cleaning up GDrv3...\n");
    unload_gdrv();

    if (ok) {
        /* Wait for keeper thread to create device */
        printf("\n=== SUCCESS === Driver mapped invisibly!\n");
        printf("[*] Waiting for NxPort device (up to 20s)...\n");
        for (int i = 0; i < 20; i++) {
            HANDLE h = CreateFileW(L"\\\\.\\NxPort", GENERIC_READ | GENERIC_WRITE,
                                   0, NULL, OPEN_EXISTING, 0, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                printf("[+] NxPort device ready!\n");
                CloseHandle(h);
                return 0;
            }
            Sleep(1000);
        }
        printf("[*] Symlink not yet created — overlay will retry on its own.\n");
    } else {
        printf("\n=== FAILED ===\n");
    }
    return ok ? 0 : 1;
}
