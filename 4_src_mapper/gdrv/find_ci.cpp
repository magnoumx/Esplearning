#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#pragma comment(lib, "psapi.lib")

int main() {
    HMODULE uNt = LoadLibraryExW(L"ntoskrnl.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!uNt) { printf("Cannot load ntoskrnl\n"); return 1; }
    
    MODULEINFO mi = {};
    GetModuleInformation(GetCurrentProcess(), uNt, &mi, sizeof(mi));
    printf("ntoskrnl loaded at %p, size %lu\n", uNt, mi.SizeOfImage);
    
    BYTE* base = (BYTE*)uNt;
    
    // Search for various known SeCiCallbacks patterns
    // Pattern 1: original GDRVMapper pattern
    unsigned char p1[] = { 0xFF, 0x48, 0x8B, 0xD3, 0x4C, 0x8D, 0x05 };
    // Pattern 2: common variant (call; mov rdx,rbx; lea r8,[rip+...])
    unsigned char p2[] = { 0x48, 0x8B, 0xD3, 0x4C, 0x8D, 0x05 };
    // Pattern 3: another variant with lea r8
    unsigned char p3[] = { 0x4C, 0x8D, 0x05 };  // lea r8, [rip+...]
    
    printf("\n=== Searching for pattern 1 (ff 48 8b d3 4c 8d 05) ===\n");
    int found1 = 0;
    for (DWORD i = 0; i < mi.SizeOfImage - sizeof(p1); i++) {
        if (memcmp(base + i, p1, sizeof(p1)) == 0) {
            printf("  Found at offset 0x%X\n", i);
            found1++;
        }
    }
    if (!found1) printf("  NOT FOUND\n");
    
    printf("\n=== Searching for pattern 2 (48 8b d3 4c 8d 05) ===\n");
    int found2 = 0;
    for (DWORD i = 0; i < mi.SizeOfImage - sizeof(p2); i++) {
        if (memcmp(base + i, p2, sizeof(p2)) == 0) {
            printf("  Found at offset 0x%X\n", i);
            found2++;
            if (found2 > 10) { printf("  ... (too many)\n"); break; }
        }
    }
    if (!found2) printf("  NOT FOUND\n");
    
    // Look for CiValidateImageHeader import
    printf("\n=== Looking for CiValidateImageHeader export ===\n");
    // Check if ci.dll has the export
    HMODULE uCi = LoadLibraryExW(L"ci.dll", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (uCi) {
        FARPROC p = GetProcAddress(uCi, "CiValidateImageHeader");
        printf("  ci.dll CiValidateImageHeader: %p (offset 0x%llX)\n", p, 
            p ? (unsigned long long)((BYTE*)p - (BYTE*)uCi) : 0ULL);
        FreeLibrary(uCi);
    }
    
    // Look for ZwFlushInstructionCache
    FARPROC pFlush = GetProcAddress(uNt, "ZwFlushInstructionCache");
    printf("  ZwFlushInstructionCache: %p (offset 0x%llX)\n", pFlush,
        pFlush ? (unsigned long long)((BYTE*)pFlush - (BYTE*)uNt) : 0ULL);
    
    // Alternative approach: scan for "SeCi" string reference
    printf("\n=== Scanning for SeCiCallbacks-referencing lea r8/rcx ===\n");
    // Pattern: 4c 8d 05 XX XX XX XX  (lea r8, [rip+...])  followed by e8 (call)
    int found3 = 0;
    for (DWORD i = 0; i < mi.SizeOfImage - 20; i++) {
        if (base[i] == 0x4C && base[i+1] == 0x8D && base[i+2] == 0x05) {
            // Decode RIP-relative offset
            LONG roff = *(LONG*)(base + i + 3);
            DWORD target = i + 7 + roff;
            // Check if followed by call and if the target looks reasonable
            if (base[i+7] == 0xE8 && target < mi.SizeOfImage) {
                // Check if 5 bytes before has mov rdx, rbx (48 8b d3)
                if (i >= 3 && base[i-3] == 0x48 && base[i-2] == 0x8B && base[i-1] == 0xD3) {
                    printf("  Candidate at 0x%X -> target 0x%X (followed by call)\n", i, target);
                    found3++;
                }
            }
        }
    }
    if (!found3) {
        printf("  None with mov rdx,rbx prefix\n");
        // Try without the prefix
        for (DWORD i = 0; i < mi.SizeOfImage - 20; i++) {
            if (base[i] == 0x4C && base[i+1] == 0x8D && base[i+2] == 0x05) {
                LONG roff = *(LONG*)(base + i + 3);
                DWORD target = i + 7 + roff;
                if (base[i+7] == 0xE8 && target < mi.SizeOfImage && target > 0x100000) {
                    printf("  At 0x%X -> target 0x%X\n", i, target);
                    found3++;
                    if (found3 > 20) break;
                }
            }
        }
    }
    
    FreeLibrary(uNt);
    return 0;
}
