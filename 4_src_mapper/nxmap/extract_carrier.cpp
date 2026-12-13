
#include <windows.h>
#include <stdio.h>
#include <string.h>
#pragma comment(lib, "advapi32.lib")

int main() {
    printf("Carrier Extractor - captures the decrypted driver from orelia-mapper\n\n");
    
    /* Get temp path */
    char temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    printf("[*] Monitoring: %s\n", temp);
    
    /* Snapshot existing .sys files in temp */
    WIN32_FIND_DATAA fd;
    char pat[MAX_PATH];
    sprintf_s(pat, "%s*.sys", temp);
    
    char existing[64][MAX_PATH];
    int nexist = 0;
    HANDLE fh = FindFirstFileA(pat, &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if (nexist < 64) {
                sprintf_s(existing[nexist], "%s%s", temp, fd.cFileName);
                nexist++;
            }
        } while (FindNextFileA(fh, &fd));
        FindClose(fh);
    }
    printf("[*] %d existing .sys files in temp\n", nexist);
    
    /* Start orelia-mapper with a dummy argument so it proceeds */
    char mapper[MAX_PATH];
    GetModuleFileNameA(NULL, mapper, MAX_PATH);
    char* slash = strrchr(mapper, '\\');
    if (slash) *(slash + 1) = 0;
    strcat_s(mapper, "orelia-mapper.exe");
    
    char cmdline[MAX_PATH * 2];
    sprintf_s(cmdline, "\"%s\" \"dummy.sys\"", mapper);
    
    STARTUPINFOA si = {sizeof si};
    PROCESS_INFORMATION pi = {};
    printf("[*] Starting orelia-mapper...\n");
    if (!CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi)) {
        printf("[-] Failed to start mapper: %lu\n", GetLastError());
        return 1;
    }
    
    /* Wait a bit for the mapper to write the carrier to temp */
    printf("[*] Waiting for carrier to appear...\n");
    char found_path[MAX_PATH] = {0};
    
    for (int attempt = 0; attempt < 30; attempt++) {
        Sleep(200);
        
        fh = FindFirstFileA(pat, &fd);
        if (fh == INVALID_HANDLE_VALUE) continue;
        do {
            char full[MAX_PATH];
            sprintf_s(full, "%s%s", temp, fd.cFileName);
            
            /* Check if this is new */
            int is_new = 1;
            for (int i = 0; i < nexist; i++) {
                if (_stricmp(existing[i], full) == 0) { is_new = 0; break; }
            }
            if (is_new && fd.nFileSizeLow > 4096) {
                printf("[+] NEW driver found: %s (%lu bytes)\n", full, fd.nFileSizeLow);
                strcpy_s(found_path, full);
            }
        } while (FindNextFileA(fh, &fd));
        FindClose(fh);
        
        if (found_path[0]) break;
    }
    
    /* Kill the mapper immediately to prevent the dangerous mapping step */
    printf("[*] Terminating mapper (before BSOD-causing step)...\n");
    TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    
    if (!found_path[0]) {
        printf("[-] No new .sys file appeared\n");
        return 1;
    }
    
    /* Copy the carrier to our directory */
    char out[MAX_PATH];
    GetModuleFileNameA(NULL, out, MAX_PATH);
    slash = strrchr(out, '\\');
    if (slash) *(slash + 1) = 0;
    strcat_s(out, "carrier.sys");
    
    if (CopyFileA(found_path, out, FALSE)) {
        printf("[+] Carrier saved to: %s\n", out);
        
        /* Check what it is */
        HANDLE hf = CreateFileA(out, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (hf != INVALID_HANDLE_VALUE) {
            BYTE hdr[0x200];
            DWORD read;
            ReadFile(hf, hdr, sizeof hdr, &read, NULL);
            if (hdr[0] == 'M' && hdr[1] == 'Z') {
                LONG pe = *(LONG*)(hdr + 0x3C);
                if (pe > 0 && pe < 0x200) {
                    WORD subsys = *(WORD*)(hdr + pe + 0x5C);
                    DWORD imgsize = *(DWORD*)(hdr + pe + 0x50);
                    printf("[+] PE: subsystem=%u imagesize=%u\n", subsys, imgsize);
                }
            }
            CloseHandle(hf);
        }
    } else {
        printf("[-] Failed to copy: %lu\n", GetLastError());
    }
    
    /* Clean up the temp file */
    DeleteFileA(found_path);
    
    /* Also clean up any service the mapper created */
    printf("[*] Cleaning mapper's service...\n");
    /* The service has a random name - scan for recent kernel services */
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_ENUMERATE_SERVICE);
    if (scm) {
        /* Just clean known patterns */
        CloseServiceHandle(scm);
    }
    
    printf("\n[+] Done. Use carrier.sys with nxmap for safe mapping.\n");
    return 0;
}
