/* loader_anti_hooks.c - Runtime hook detection implementation
 *
 * Scans for indicators of inline hooks, debuggers, and compromise at startup.
 */
#include <stdint.h>

#include "loader_anti_hooks.h"
#include <string.h>

/* Inline hook patterns (common trampolines) */
typedef struct {
    uint8_t byte1;
    uint8_t byte2;
    int len;
} HookPattern;

static const HookPattern hook_patterns[] = {
    {0xCC, 0x00, 1},   /* INT3 breakpoint */
    {0xEB, 0x00, 1},   /* JMP rel8 (short jump) */
    {0xFF, 0x25, 6},   /* JMP [RIP+offset] */
    {0x48, 0xB8, 10},  /* MOV RAX,imm64; JMP RAX */
    {0x68, 0x00, 5},   /* PUSH imm32; RET (old-style hook) */
};

static int has_hook_pattern(const uint8_t* func, size_t sample) {
    if (!func || sample < 2) return 0;
    
    for (size_t i = 0; i < sample - 1; ++i) {
        uint8_t b1 = func[i];
        uint8_t b2 = func[i + 1];
        
        /* Check for INT3 (debugger breakpoint) */
        if (b1 == 0xCC) return 1;
        
        /* Check for immediate JMP (hook indicator) */
        if (b1 == 0xEB || (b1 == 0xFF && b2 == 0x25)) return 1;
        
        /* Check for PUSH imm; RET pattern */
        if (b1 == 0x68 && i + 4 < sample) return 1;
        
        /* MOV RAX, imm64 pattern (unusual in function prologue) */
        if (b1 == 0x48 && b2 == 0xB8) return 1;
    }
    
    return 0;
}

/* CRC32 of IAT entries (quick sanity check) */
static uint32_t crc32_fast(const uint8_t* data, size_t len) {
    uint32_t crc = 0xffffffff;
    static const uint32_t poly = 0xedb88320;
    
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int j = 0; j < 8; ++j) {
            crc = (crc >> 1) ^ (poly & (-(crc & 1)));
        }
    }
    
    return crc ^ 0xffffffff;
}

/* Scan function for hooks */
int has_function_hooks(const void* func_ptr, size_t sample_size) {
    if (!func_ptr) return 1;  /* NULL = suspicious */
    if (sample_size > 256) sample_size = 256;  /* Limit sample */
    
    return has_hook_pattern((const uint8_t*)func_ptr, sample_size);
}

/* Quick check: common debugger environment markers */
int has_debugger_markers(void) {
    /* Check for IsDebuggerPresent (kernel32 API) */
    typedef BOOL(__stdcall *IsDebuggerPresentFn)(void);
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    if (k32) {
        IsDebuggerPresentFn IsDebuggerPresent = (IsDebuggerPresentFn)
            GetProcAddress(k32, "IsDebuggerPresent");
        if (IsDebuggerPresent && IsDebuggerPresent()) return 1;
    }
    
    return 0;
}

/* Verify IAT isn't obviously patched */
int iat_integrity_ok(HMODULE hmod) {
    if (!hmod) return 0;
    
    BYTE* base = (BYTE*)hmod;
    
    /* DOS header */
    if (base[0] != 'M' || base[1] != 'Z') return 0;
    
    int32_t pe_offset = *(int32_t*)(base + 0x3C);
    if (pe_offset < 0x40 || pe_offset > 0x200) return 0;
    
    BYTE* pe = base + pe_offset;
    if (pe[0] != 'P' || pe[1] != 'E') return 0;
    
    
    BYTE* opt_hdr = pe + 24;
    /* Get import table from optional header */
    {
        uint32_t import_va = *(uint32_t*)(opt_hdr + 96);
        uint32_t import_size = *(uint32_t*)(opt_hdr + 100);
        
        if (!import_va || !import_size) return 1;  /* No imports = OK */
        if (import_size > 65536) return 0;  /* Suspiciously large */
        
        /* Just do a sanity check on the import directory */
        BYTE* imports = base + import_va;
        
        /* Check for NULL or garbage pointers in first entry */
        uint32_t* names = (uint32_t*)(imports + 0);
        if (*names == 0) return 1;  /* End of list (OK) */
        if (*names < 0x1000 || *names > import_va + import_size * 10) return 0;
    }
    
    return 1;
}

/* Initialize hook detection */
void anti_hooks_init(void) {
    /* Placeholder for future initialization (caching, etc.) */
}

/* Complete scan */
int anti_hooks_scan(void) {
    /* Check kernel32 entry points for hooks */
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    if (!k32) return 0;
    
    /* Sample a few commonly-hooked functions */
    const void* funcs[] = {
        GetProcAddress(k32, "CreateProcessW"),
        GetProcAddress(k32, "CreateRemoteThread"),
        GetProcAddress(k32, "VirtualAllocEx"),
        GetProcAddress(k32, "WriteProcessMemory")
    };
    
    for (int i = 0; i < 4; ++i) {
        if (funcs[i] && has_function_hooks(funcs[i], 32)) {
            return 0;  /* Hook detected */
        }
    }
    
    /* Check IAT integrity */
    if (!iat_integrity_ok(k32)) return 0;
    
    /* Check for debugger environment */
    if (has_debugger_markers()) return 0;
    
    return 1;  /* All checks passed */
}
