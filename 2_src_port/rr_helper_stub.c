/* rr_helper_stub.c - Minimal helper mapped into the game process.
 *
 * This is manually mapped (NOT LoadLibrary) into ROB RUN.exe by the overlay.
 * It runs inside the game's address space where il2cpp API calls work.
 * It resolves the class pointers the overlay needs and writes them to a
 * shared memory section so the external overlay can read them.
 *
 * Build: cl /nologo /O2 /LD /MT rr_helper_stub.c /Fe:rr_helper.dll
 *        (or manual-map the .dll bytes directly without touching disk)
 *
 * Protocol:
 *   1. Overlay creates a named section "Local\\NxClassMap"
 *   2. Overlay manual-maps this DLL into the game process
 *   3. DLL entry calls il2cpp APIs and writes results to the section
 *   4. Overlay reads the section and uses the class pointers
 *   5. DLL erases itself (zeroes its PE header, frees its pages)
 */
#include <windows.h>
#include <stdint.h>
#include <string.h>

#pragma comment(lib, "kernel32.lib")

/* Shared layout: a fixed-size struct written to the named section. */
#define NX_MAP_NAME  "Local\\NxClassMap"
#define NX_MAP_SIZE  4096
#define NX_MAP_MAGIC 0x4E584D50u  /* "NXMP" */

typedef struct {
    uint32_t magic;
    uint32_t version;       /* bump when layout changes */
    uint32_t status;        /* 0 = not started, 1 = ok, 2 = failed */
    uint32_t class_count;
    uint64_t ga_base;       /* GameAssembly.dll base address */
    /* Resolved class pointers: */
    uint64_t k_world;       /* WorldEntitiesModel */
    uint64_t k_char;        /* BattleCharacterModel */
    uint64_t k_cam;         /* BattleCameraModel */
    uint64_t k_entity;      /* BattleCharacterEntityModel */
    uint64_t k_game;        /* Game */
    uint64_t k_gamemodel;   /* GameModel */
    uint64_t k_battle;      /* BattleModel */
    uint64_t k_bentities;   /* BattleEntitiesModel */
    /* Domain pointer for thread attach */
    uint64_t domain;
    /* Padding to NX_MAP_SIZE */
    uint8_t  _pad[NX_MAP_SIZE - 112];
} NX_CLASS_MAP;

/* il2cpp API typedefs */
typedef void*        (*FN_domain_get)(void);
typedef void*        (*FN_thread_attach)(void*);
typedef const void* const* (*FN_domain_get_assemblies)(void*, size_t*);
typedef const void*  (*FN_assembly_get_image)(const void*);
typedef size_t       (*FN_image_get_class_count)(const void*);
typedef const void*  (*FN_image_get_class)(const void*, size_t);

/* Read the class name at klass+0x10 -> name pointer -> ASCII string. */
static int class_named(uint64_t klass, const char* want) {
    if (!klass) return 0;
    const char* name = *(const char**)(klass + 0x10);
    if (!name) return 0;
    __try { return strcmp(name, want) == 0; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static uint64_t find_class(void* domain, const char* want,
                           FN_domain_get_assemblies get_asms,
                           FN_assembly_get_image asm_image,
                           FN_image_get_class_count img_count,
                           FN_image_get_class img_class) {
    size_t count = 0;
    const void* const* asms = get_asms(domain, &count);
    if (!asms || count < 1 || count > 4096) return 0;
    for (size_t a = 0; a < count; a++) {
        if (!asms[a]) continue;
        const void* image = asm_image(asms[a]);
        if (!image) continue;
        size_t nc = img_count(image);
        if (nc > 200000) continue;
        for (size_t c = 0; c < nc; c++) {
            uint64_t k = (uint64_t)(uintptr_t)img_class(image, c);
            if (class_named(k, want)) return k;
        }
    }
    return 0;
}

static DWORD WINAPI resolve_classes(LPVOID param) {
    (void)param;

    /* Open the shared section created by the overlay. */
    HANDLE map = OpenFileMappingA(FILE_MAP_WRITE, FALSE, NX_MAP_NAME);
    if (!map) return 1;
    NX_CLASS_MAP* m = (NX_CLASS_MAP*)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, NX_MAP_SIZE);
    if (!m) { CloseHandle(map); return 1; }

    m->magic = NX_MAP_MAGIC;
    m->version = 1;
    m->status = 0;

    HMODULE ga = GetModuleHandleA("GameAssembly.dll");
    if (!ga) { m->status = 2; UnmapViewOfFile(m); CloseHandle(map); return 1; }
    m->ga_base = (uint64_t)(uintptr_t)ga;

    FN_domain_get domain_get = (FN_domain_get)(void*)GetProcAddress(ga, "il2cpp_domain_get");
    FN_thread_attach thread_attach = (FN_thread_attach)(void*)GetProcAddress(ga, "il2cpp_thread_attach");
    FN_domain_get_assemblies get_asms = (FN_domain_get_assemblies)(void*)GetProcAddress(ga, "il2cpp_domain_get_assemblies");
    FN_assembly_get_image asm_image = (FN_assembly_get_image)(void*)GetProcAddress(ga, "il2cpp_assembly_get_image");
    FN_image_get_class_count img_count = (FN_image_get_class_count)(void*)GetProcAddress(ga, "il2cpp_image_get_class_count");
    FN_image_get_class img_class = (FN_image_get_class)(void*)GetProcAddress(ga, "il2cpp_image_get_class");

    if (!domain_get || !get_asms || !asm_image || !img_count || !img_class) {
        m->status = 2;
        UnmapViewOfFile(m);
        CloseHandle(map);
        return 1;
    }

    void* domain = domain_get();
    if (!domain) { m->status = 2; UnmapViewOfFile(m); CloseHandle(map); return 1; }
    m->domain = (uint64_t)(uintptr_t)domain;

    if (thread_attach) thread_attach(domain);

    /* Resolve the classes the overlay needs. */
    static const struct { const char* name; size_t offset; } classes[] = {
        { "WorldEntitiesModel",         offsetof(NX_CLASS_MAP, k_world) },
        { "BattleCharacterModel",       offsetof(NX_CLASS_MAP, k_char) },
        { "BattleCameraModel",          offsetof(NX_CLASS_MAP, k_cam) },
        { "BattleCharacterEntityModel", offsetof(NX_CLASS_MAP, k_entity) },
        { "Game",                       offsetof(NX_CLASS_MAP, k_game) },
        { "GameModel",                  offsetof(NX_CLASS_MAP, k_gamemodel) },
        { "BattleModel",               offsetof(NX_CLASS_MAP, k_battle) },
        { "BattleEntitiesModel",        offsetof(NX_CLASS_MAP, k_bentities) },
    };

    uint32_t found = 0;
    __try {
        for (int i = 0; i < (int)(sizeof classes / sizeof classes[0]); i++) {
            uint64_t k = find_class(domain, classes[i].name, get_asms, asm_image, img_count, img_class);
            *(uint64_t*)((uint8_t*)m + classes[i].offset) = k;
            if (k) found++;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        m->status = 2;
        UnmapViewOfFile(m);
        CloseHandle(map);
        return 1;
    }

    m->class_count = found;
    m->status = 1;
    UnmapViewOfFile(m);
    CloseHandle(map);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        /* Run class resolution on a new thread to avoid loader-lock issues. */
        HANDLE t = CreateThread(NULL, 0, resolve_classes, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
