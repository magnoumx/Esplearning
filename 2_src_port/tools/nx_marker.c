#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p){ (void)h;(void)p;
 if(r==DLL_PROCESS_ATTACH){ FILE* f=fopen("C:\\Users\\hgjk\\Downloads\\podkladka\\podkladka\\marker.txt","w"); if(f){fprintf(f,"loaded\n");fclose(f);} }
 return TRUE; }
