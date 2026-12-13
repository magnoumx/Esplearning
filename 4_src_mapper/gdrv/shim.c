#include <windows.h>
#include <stdio.h>
// The GDRVMapper code imports _vsnwprintf from ntdll.
// When linking with CRT, we provide it from the CRT instead.
// This shim resolves the __imp__vsnwprintf symbol.
#pragma comment(linker, "/alternatename:__imp__vsnwprintf=_vsnwprintf")
