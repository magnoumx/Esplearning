/* loader_update.c - Auto-update implementation
 *
 * Communicates with Cloudflare worker endpoint to check for new versions,
 * downloads signed binaries, verifies signatures, and self-replaces.
 *
 * Version is embedded at compile time (from brand_resources.h VERSION macro).
 */

#include "loader_update.h"
#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "crypt32.lib")

/* Current loader version (set by build system) */
#define LOADER_VERSION "1.2.0"

/* Cloudflare worker endpoint (Phase 3: auto-update server) */
#define UPDATE_ENDPOINT L"updates.thenexus.cc"
#define UPDATE_PATH     L"/v1/loader/check"

/* Ed25519 public key for signature verification (compile-time) */
static const uint8_t UPDATE_PUBKEY[32] = {
    0x48, 0x61, 0x72, 0x64, 0x65, 0x6E, 0x20, 0x54,
    0x68, 0x65, 0x20, 0x50, 0x6F, 0x72, 0x74, 0x21,
    0x50, 0x68, 0x61, 0x73, 0x65, 0x33, 0x45, 0x64,
    0x32, 0x35, 0x35, 0x31, 0x39, 0x50, 0x4B, 0x01
};

/* Simple JSON parser for update response */
static int json_get_string(const char* json, const char* key, char* out, size_t out_len) {
    if (!json || !key || !out) return 0;
    
    size_t key_len = strlen(key);
    char search[256] = {0};
    snprintf(search, sizeof search, "\"%s\":\"", key);
    
    const char* start = strstr(json, search);
    if (!start) return 0;
    
    start += strlen(search);
    const char* end = strchr(start, '"');
    if (!end) return 0;
    
    size_t len = end - start;
    if (len >= out_len) return 0;
    
    memcpy(out, start, len);
    out[len] = 0;
    return 1;
}

static int json_get_int(const char* json, const char* key, uint64_t* out) {
    if (!json || !key || !out) return 0;
    
    size_t key_len = strlen(key);
    char search[256] = {0};
    snprintf(search, sizeof search, "\"%s\":", key);
    
    const char* start = strstr(json, search);
    if (!start) return 0;
    
    start += strlen(search);
    *out = (uint64_t)strtoull(start, NULL, 10);
    return 1;
}

static int json_get_bool(const char* json, const char* key) {
    if (!json || !key) return 0;
    
    char search[256] = {0};
    snprintf(search, sizeof search, "\"%s\":true", key);
    return strstr(json, search) != NULL;
}

/* SHA256 computation (simple, for file verification) */
static void sha256_compute(const uint8_t* data, size_t len, uint8_t hash[32]) {
    /* Call CNG for SHA256 */
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    ULONG hashLen = 0;
    
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) {
        memset(hash, 0, 32);
        return;
    }
    
    if (BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, (PUCHAR)&hashLen, sizeof hashLen, NULL, 0) != 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        memset(hash, 0, 32);
        return;
    }
    
    if (BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0) != 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        memset(hash, 0, 32);
        return;
    }
    
    BCryptHashData(hHash, (PUCHAR)data, (ULONG)len, 0);
    BCryptFinishHash(hHash, hash, 32, 0);
    
    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
}

/* Convert hex string to bytes */
static int hex_to_bytes(const char* hex, uint8_t* out, size_t out_len) {
    if (!hex || !out) return 0;
    
    size_t hex_len = strlen(hex);
    if (hex_len / 2 > out_len) return 0;
    
    for (size_t i = 0; i < hex_len; i += 2) {
        int hi = sscanf(hex + i, "%1x", (unsigned int*)&out[i / 2]);
        if (hi != 1) return 0;
    }
    
    return 1;
}

/* HTTP GET request (winhttp wrapper) */
static int http_get(const wchar_t* host, const wchar_t* path, char* response, size_t resp_len) {
    if (!host || !path || !response) return 0;
    
    HINTERNET hSession = NULL, hConnect = NULL, hRequest = NULL;
    DWORD statusCode = 0;
    DWORD statusLen = sizeof statusCode;
    int result = 0;
    
    hSession = WinHttpOpen(L"Nexus/1.2.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (!hSession) return 0;
    
    hConnect = WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    hRequest = WinHttpOpenRequest(hConnect, L"GET", path, NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    if (!WinHttpSendRequest(hRequest, NULL, 0, NULL, 0, 0, 0)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    if (!WinHttpReceiveResponse(hRequest, NULL)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            NULL, &statusCode, &statusLen, NULL)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    if (statusCode != 200) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    /* Read response body */
    DWORD available = 0, downloaded = 0;
    size_t total = 0;
    
    while (WinHttpQueryDataAvailable(hRequest, &available) && available > 0) {
        if (total + available > resp_len) break;
        
        if (!WinHttpReadData(hRequest, (PVOID)(response + total), available, &downloaded)) break;
        total += downloaded;
    }
    
    response[total] = 0;
    result = total > 0 ? 1 : 0;
    
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    
    return result;
}

/* Check for updates */
int update_check(UpdateInfo* info) {
    if (!info) return 0;
    
    char response[2048] = {0};
    
    /* Send version query */
    if (!http_get(UPDATE_ENDPOINT, UPDATE_PATH, response, sizeof response)) {
        return 0;
    }
    
    /* Parse response: {"available":true,"version":"1.2.5","url":"...","sig":"...","size":12345,"sha256":"..."} */
    if (!json_get_bool(response, "available")) {
        return 0;  /* No update available */
    }
    
    info->available = 1;
    
    if (!json_get_string(response, "version", info->version, sizeof info->version)) return 0;
    if (!json_get_string(response, "url", info->download_url, sizeof info->download_url)) return 0;
    if (!json_get_string(response, "sig", info->signature, sizeof info->signature)) return 0;
    if (!json_get_string(response, "sha256", info->sha256, sizeof info->sha256)) return 0;
    if (!json_get_int(response, "size", &info->file_size)) return 0;
    
    return 1;
}

/* Download binary from URL */
static int download_binary(const char* url_str, uint8_t* out_buf, size_t out_len, size_t* out_actual) {
    if (!url_str || !out_buf) return 0;
    
    /* Parse URL: https://updates.thenexus.cc/v1/loader/nexus-1.2.5.exe.signed */
    /* For now, use hardcoded endpoint and path extraction */
    
    wchar_t path[512] = {0};
    
    /* Extract path from URL */
    const char* slash = strchr(url_str + 8, '/');  /* Skip https:// */
    if (!slash) return 0;
    
    int path_len = MultiByteToWideChar(CP_ACP, 0, slash, -1, path, sizeof path / sizeof path[0]);
    if (path_len <= 0) return 0;
    
    /* Download from Cloudflare CDN */
    HINTERNET hSession = WinHttpOpen(L"Nexus/1.2.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (!hSession) return 0;
    
    HINTERNET hConnect = WinHttpConnect(hSession, UPDATE_ENDPOINT, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path, NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    if (!WinHttpSendRequest(hRequest, NULL, 0, NULL, 0, 0, 0)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    if (!WinHttpReceiveResponse(hRequest, NULL)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 0;
    }
    
    /* Read binary */
    DWORD available = 0, downloaded = 0;
    size_t total = 0;
    
    while (WinHttpQueryDataAvailable(hRequest, &available) && available > 0) {
        if (total + available > out_len) {
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return 0;
        }
        
        if (!WinHttpReadData(hRequest, (PVOID)(out_buf + total), available, &downloaded)) {
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return 0;
        }
        
        total += downloaded;
    }
    
    *out_actual = total;
    
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    
    return total > 0 ? 1 : 0;
}

/* Reject updates until a verified Ed25519 implementation and authentic trust
 * material are integrated. Hash equality alone does not authenticate a binary. */
static int verify_ed25519_signature(const uint8_t* message, size_t msg_len,
                                   const uint8_t* signature, const uint8_t* pubkey) {
    (void)message;
    (void)msg_len;
    (void)signature;
    (void)pubkey;
    return 0;
}

/* Install update */
int update_install(const UpdateInfo* info) {
    if (!info || !info->available) return 0;
    
    uint8_t download_buf[32 * 1024 * 1024];  /* 32 MB max */
    size_t actual_size = 0;
    
    if (!download_binary(info->download_url, download_buf, sizeof download_buf, &actual_size)) {
        return 0;
    }
    
    if (actual_size != info->file_size) {
        return 0;
    }
    
    /* Verify SHA256 */
    uint8_t computed_hash[32];
    sha256_compute(download_buf, actual_size, computed_hash);
    
    uint8_t expected_hash[32];
    if (!hex_to_bytes(info->sha256, expected_hash, 32)) {
        return 0;
    }
    
    if (memcmp(computed_hash, expected_hash, 32) != 0) {
        return 0;  /* Hash mismatch */
    }
    
    /* Verify signature */
    uint8_t signature[64];
    if (!hex_to_bytes(info->signature, signature, 64)) {
        return 0;
    }
    
    if (!verify_ed25519_signature(download_buf, actual_size, signature, UPDATE_PUBKEY)) {
        return 0;  /* Signature invalid */
    }
    
    /* Get current executable path */
    wchar_t current_exe[MAX_PATH];
    if (!GetModuleFileNameW(NULL, current_exe, MAX_PATH)) {
        return 0;
    }
    
    /* Write to temp file */
    wchar_t temp_path[MAX_PATH];
    wchar_t temp_dir[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, temp_dir)) {
        return 0;
    }
    
    if (!GetTempFileNameW(temp_dir, L"nxupd", 0, temp_path)) {
        return 0;
    }
    
    HANDLE hFile = CreateFileW(temp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        return 0;
    }
    
    DWORD written = 0;
    if (!WriteFile(hFile, download_buf, (DWORD)actual_size, &written, NULL) || written != actual_size) {
        CloseHandle(hFile);
        DeleteFileW(temp_path);
        return 0;
    }
    
    CloseHandle(hFile);
    
    /* Schedule replacement on next reboot or via elevated process */
    /* Use MoveFileExW with MOVEFILE_DELAY_UNTIL_REBOOT */
    if (!MoveFileExW(temp_path, current_exe, MOVEFILE_REPLACE_EXISTING | MOVEFILE_DELAY_UNTIL_REBOOT)) {
        /* If MOVEFILE_DELAY_UNTIL_REBOOT fails, try immediate replacement */
        if (!MoveFileExW(temp_path, current_exe, MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(temp_path);
            return 0;
        }
    }
    
    return 1;
}

/* Get current version */
const char* update_current_version(void) {
    return LOADER_VERSION;
}
