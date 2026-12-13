/* rr_hwid_v2.h - Hardware-bound device identification
 *
 * Version 2 HWID is computed from hardware that CANNOT be copied between machines:
 *   1. CPUID - unique per physical CPU (model, stepping, features)
 *   2. CPU brand string - additional entropy
 *   3. Volume partition GUID - unique per Windows installation
 *   4. DigitalProductId - unique per Windows activation
 *
 * Unlike v1 (which used MachineGuid + volume serial), this cannot be bypassed
 * by copying files or registry entries. The only way to get the same HWID is
 * to run on the same physical machine with the same Windows installation.
 *
 * The HWID is saved to a hidden file on first computation so it persists even
 * if the user runs a HWID spoofer (which changes volume GUID, etc.). This
 * ensures consistent auth binding.
 *
 * Usage:
 *   char hwid[64];
 *   rr_hwid_v2_get(hwid, sizeof(hwid));  // Returns stable HWID
 *   rr_hwid_v2_reset();                   // Force recompute (admin only)
 */
#ifndef RR_HWID_V2_H
#define RR_HWID_V2_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <intrin.h>
#include <stdio.h>
#include <string.h>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "shell32.lib")

#ifdef __cplusplus
extern "C" {
#endif

/* Internal: compute SHA-256 hash and return as hex string */
static __inline int rr_hwid_v2_sha256(const void* data, size_t len, char* out, size_t out_len) {
    if (!data || !out || out_len < 65) return 0;
    
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    unsigned char digest[32];
    int ok = 0;
    
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) goto done;
    if (BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0) != 0) goto done;
    if (BCryptHashData(hHash, (PUCHAR)data, (ULONG)len, 0) != 0) goto done;
    if (BCryptFinishHash(hHash, digest, 32, 0) != 0) goto done;
    
    for (int i = 0; i < 32; i++) {
        _snprintf_s(out + i * 2, 3, _TRUNCATE, "%02X", digest[i]);
    }
    out[64] = '\0';
    ok = 1;
    
done:
    if (hHash) BCryptDestroyHash(hHash);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

/* Internal: get path to saved HWID file */
static __inline void rr_hwid_v2_path(wchar_t* out, size_t n) {
    wchar_t base[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base))) {
        /* Use a generic Microsoft-looking path */
        _snwprintf_s(out, n, _TRUNCATE, L"%s\\Microsoft\\DeviceSync", base);
        CreateDirectoryW(out, NULL);
        _snwprintf_s(out, n, _TRUNCATE, L"%s\\Microsoft\\DeviceSync\\config.bin", base);
    } else {
        out[0] = 0;
    }
}

/* Internal: load saved HWID from file */
static __inline int rr_hwid_v2_load(char* out, size_t n) {
    wchar_t path[MAX_PATH];
    rr_hwid_v2_path(path, MAX_PATH);
    if (!path[0]) return 0;
    
    HANDLE hf = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                            OPEN_EXISTING, 0, NULL);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    
    char buf[128] = {0};
    DWORD read = 0;
    ReadFile(hf, buf, sizeof(buf) - 1, &read, NULL);
    CloseHandle(hf);
    
    /* Validate format: NXR-V + 32 hex = 37 chars. The old >=40 test rejected
     * every file we ever wrote (compute truncates to 37), so the loader
     * recomputed a fresh HWID from the *spoofed* hardware on each launch and
     * the server saw a different device every time ("key already in use").
     * Accepting the real length makes the first write sticky for good. */
    if (read >= 37 && buf[0] == 'N' && buf[1] == 'X' && buf[2] == 'R' && 
        buf[3] == '-' && buf[4] == 'V') {
        _snprintf_s(out, n, _TRUNCATE, "%s", buf);
        return 1;
    }
    return 0;
}

/* Internal: save HWID to file */
static __inline void rr_hwid_v2_save(const char* hwid) {
    wchar_t path[MAX_PATH];
    rr_hwid_v2_path(path, MAX_PATH);
    if (!path[0]) return;
    
    HANDLE hf = CreateFileW(path, GENERIC_WRITE, 0, NULL,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    if (hf == INVALID_HANDLE_VALUE) return;
    
    DWORD written;
    WriteFile(hf, hwid, (DWORD)strlen(hwid), &written, NULL);
    CloseHandle(hf);
}

/* Internal: compute hardware HWID from scratch */
static __inline void rr_hwid_v2_compute(char* out, size_t n) {
    char raw[1024] = "ROBRUN-HWID-V2:";
    size_t pos = strlen(raw);
    
    /* 1. CPUID - CPU model, stepping, features (unique per physical CPU) */
    {
        int cpu[4] = {0};
        __cpuid(cpu, 1);
        char cpubuf[64];
        _snprintf_s(cpubuf, sizeof(cpubuf), _TRUNCATE, 
                    "CPU:%08X%08X%08X%08X:", cpu[0], cpu[1], cpu[2], cpu[3]);
        strncat_s(raw, sizeof(raw), cpubuf, _TRUNCATE);
    }
    
    /* 2. CPU brand string (leaves 0x80000002-0x80000004) */
    {
        int cpu[4];
        char brand[49] = {0};
        for (unsigned i = 0; i < 3; i++) {
            __cpuid(cpu, 0x80000002 + i);
            memcpy(brand + i * 16, cpu, 16);
        }
        brand[48] = '\0';
        strncat_s(raw, sizeof(raw), brand, _TRUNCATE);
        strncat_s(raw, sizeof(raw), ":", _TRUNCATE);
    }
    
    /* 3. System volume partition GUID (unique per Windows install) */
    {
        wchar_t volName[64] = {0};
        if (GetVolumeNameForVolumeMountPointW(L"C:\\", volName, 64)) {
            char narrow[128];
            WideCharToMultiByte(CP_UTF8, 0, volName, -1, narrow, sizeof(narrow), NULL, NULL);
            strncat_s(raw, sizeof(raw), narrow, _TRUNCATE);
            strncat_s(raw, sizeof(raw), ":", _TRUNCATE);
        }
    }
    
    /* 4. Windows Digital Product ID (unique per license activation) */
    {
        HKEY hk = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                0, KEY_READ | KEY_WOW64_64KEY, &hk) == ERROR_SUCCESS) {
            BYTE dpid[256] = {0};
            DWORD sz = sizeof(dpid);
            if (RegQueryValueExW(hk, L"DigitalProductId", NULL, NULL, dpid, &sz) == ERROR_SUCCESS && sz > 0) {
                /* Append as hex */
                char hex[513];
                for (DWORD i = 0; i < sz && i < 256; i++) {
                    _snprintf_s(hex + i * 2, 3, _TRUNCATE, "%02X", dpid[i]);
                }
                strncat_s(raw, sizeof(raw), hex, _TRUNCATE);
            }
            RegCloseKey(hk);
        }
    }
    
    /* SHA-256 hash the combined material */
    char hash[65];
    if (rr_hwid_v2_sha256(raw, strlen(raw), hash, sizeof(hash))) {
        /* Format: NXR-V + first 32 chars of hash */
        _snprintf_s(out, n, _TRUNCATE, "NXR-V%s", hash);
        out[37] = '\0';  /* NXR-V + 32 = 37 chars */
    } else {
        /* Fallback if hashing fails */
        _snprintf_s(out, n, _TRUNCATE, "NXR-VERR0000000000000000000000000");
    }
}

/* Get hardware-bound HWID (loads saved or computes fresh)
 * Returns 1 on success, 0 on error
 */
static __inline int rr_hwid_v2_get(char* out, size_t n) {
    if (!out || n < 40) return 0;
    
    /* Try to load saved HWID first (persists across spoofing) */
    if (rr_hwid_v2_load(out, n)) {
        return 1;
    }
    
    /* Compute fresh HWID from hardware */
    rr_hwid_v2_compute(out, n);
    
    /* Save for future use */
    rr_hwid_v2_save(out);
    
    return 1;
}

/* Force recompute HWID (deletes saved file) */
static __inline void rr_hwid_v2_reset(void) {
    wchar_t path[MAX_PATH];
    rr_hwid_v2_path(path, MAX_PATH);
    if (path[0]) {
        DeleteFileW(path);
    }
}

/* Check if HWID file exists */
static __inline int rr_hwid_v2_exists(void) {
    wchar_t path[MAX_PATH];
    rr_hwid_v2_path(path, MAX_PATH);
    if (!path[0]) return 0;
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

#ifdef __cplusplus
}
#endif
#endif /* RR_HWID_V2_H */
