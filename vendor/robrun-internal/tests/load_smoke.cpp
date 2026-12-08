#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 1;
    // Exercise normal CRT/DllMain initialization, never graphics hooks or injection.
    if (!SetEnvironmentVariableW(L"RR_NO_HOOK", L"1")) return 2;
    HMODULE dll = LoadLibraryW(argv[1]);
    if (!dll) {
        std::printf("LOAD_FAILED Win32=%lu\n", GetLastError());
        return 3;
    }
    if (!GetProcAddress(dll, "DllMain") || !GetProcAddress(dll, "rr_mapped_entry")) {
        std::puts("EXPORT_MISSING");
        return 4;
    }
    std::puts("LOAD_SMOKE_OK (normal loader; hooks disabled; driver not exercised)");
    // The existing DLL has no unload implementation. Keep it resident until exit.
    return 0;
}
