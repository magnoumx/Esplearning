#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

typedef void* (*fn_domain_get)(void);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_domain_assembly_open)(void*, const char*);
typedef void* (*fn_assembly_get_image)(void*);
typedef void** (*fn_domain_get_assemblies)(void*, size_t*);
typedef size_t (*fn_image_get_class_count)(void*);
typedef void* (*fn_image_get_class)(void*, size_t);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef int (*fn_class_instance_size)(void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(void*);
typedef size_t (*fn_field_get_offset)(void*);
typedef void* (*fn_field_get_type)(void*);
typedef char* (*fn_type_get_name)(void*, const void*);

static const char* OUT_PATH = "C:\\Users\\hgjk\\Downloads\\podkladka\\podkladka\\field_offsets.txt";

static DWORD WINAPI dump_thread(LPVOID p) {
    (void)p;
    HMODULE ga = GetModuleHandleA("GameAssembly.dll");
    if (!ga) { ga = LoadLibraryA("GameAssembly.dll"); }
    FILE* f = fopen(OUT_PATH, "w");
    if (!f) return 1;
    if (!ga) { fprintf(f, "no GameAssembly\n"); fclose(f); return 2; }
    fn_domain_get dg = (fn_domain_get)GetProcAddress(ga, "il2cpp_domain_get");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(ga, "il2cpp_thread_attach");
    fn_domain_assembly_open ao = (fn_domain_assembly_open)GetProcAddress(ga, "il2cpp_domain_assembly_open");
    fn_assembly_get_image ag = (fn_assembly_get_image)GetProcAddress(ga, "il2cpp_assembly_get_image");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(ga, "il2cpp_domain_get_assemblies");
    fn_image_get_class_count cc = (fn_image_get_class_count)GetProcAddress(ga, "il2cpp_image_get_class_count");
    fn_image_get_class cg = (fn_image_get_class)GetProcAddress(ga, "il2cpp_image_get_class");
    fn_class_get_name cn = (fn_class_get_name)GetProcAddress(ga, "il2cpp_class_get_name");
    fn_class_get_namespace cns = (fn_class_get_namespace)GetProcAddress(ga, "il2cpp_class_get_namespace");
    fn_class_instance_size cis = (fn_class_instance_size)GetProcAddress(ga, "il2cpp_class_instance_size");
    fn_class_get_fields cf = (fn_class_get_fields)GetProcAddress(ga, "il2cpp_class_get_fields");
    fn_field_get_name fn = (fn_field_get_name)GetProcAddress(ga, "il2cpp_field_get_name");
    fn_field_get_offset fo = (fn_field_get_offset)GetProcAddress(ga, "il2cpp_field_get_offset");
    fn_field_get_type ft = (fn_field_get_type)GetProcAddress(ga, "il2cpp_field_get_type");
    fn_type_get_name tn = (fn_type_get_name)GetProcAddress(ga, "il2cpp_type_get_name");
    if (!dg || !ta || !ao || !ag || !cc || !cg || !cn || !cf || !fn || !fo) {
        fprintf(f, "missing exports\n"); fclose(f); return 3;
    }
    void* domain = dg();
    ta(domain);
    size_t asmCount = 0;
    void** asms = dga ? dga(domain, &asmCount) : NULL;
    void* imgs[256]; size_t nimg = 0;
    if (asms) {
        for (size_t a = 0; a < asmCount && nimg < 256; ++a) {
            void* img = ag(asms[a]);
            if (img) imgs[nimg++] = img;
        }
    } else {
        void* asm_ = ao(domain, "Assembly-CSharp");
        if (!asm_) { fprintf(f, "no assemblies\n"); fclose(f); return 4; }
        imgs[nimg++] = ag(asm_);
    }
    fprintf(f, "images=%zu\n", nimg);
    for (size_t ii = 0; ii < nimg; ++ii) {
        void* img = imgs[ii];
        size_t count = cc(img);
        fprintf(f, "image %zu classes=%zu\n", ii, count);
        for (size_t i = 0; i < count; ++i) {
            void* k = cg(img, i);
            if (!k) continue;
            const char* name = cn(k); const char* ns = cns ? cns(k) : "";
            fprintf(f, "CLASS %s.%s inst=%d\n", ns ? ns : "", name ? name : "?",
                    cis ? cis(k) : 0);
            void* it = NULL; void* fld;
            while ((fld = cf(k, &it)) != NULL) {
                const char* fname = fn(fld);
                size_t off = fo(fld);
                char tname[256] = "";
                if (ft && tn) { void* tt = ft(fld); if (tt) { char* s = tn(tt, NULL); if (s) { strncpy(tname, s, sizeof(tname)-1); } } }
                fprintf(f, "  %s off=0x%zX type=%s\n", fname ? fname : "?", off, tname);
            }
        }
    }
    typedef void* (*fn_class_from_name)(void*, const char*, const char*);
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(ga, "il2cpp_class_from_name");
    if (cfn) {
        static const char* targets[][2] = {
            {"Models.Models.WorldEntities", "WorldEntitiesModel"},
            {"Start", "UnityEntry"},
            {"Models.Models.BattleCharacter", "BattleCharacterModel"},
            {"Models.Models.Car", "CarModel"},
            {"Game", "Game"},
            {"Game", "GameModel"},
            {"Game.Battle", "BattleModel"},
            {"Game.Battle", "BattleEntitiesModel"},
        };
        for (size_t ii = 0; ii < nimg; ++ii) {
            for (size_t z = 0; z < sizeof(targets)/sizeof(targets[0]); ++z) {
                void* k = cfn(imgs[ii], targets[z][0], targets[z][1]);
                if (k) fprintf(f, "CLASSPTR %s.%s 0x%llX\n", targets[z][0], targets[z][1],
                               (unsigned long long)(uintptr_t)k);
            }
        }
    }
    fclose(f);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved) {
    (void)h; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        CreateThread(NULL, 0, dump_thread, NULL, 0, NULL);
    }
    return TRUE;
}
