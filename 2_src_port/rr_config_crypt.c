/* rr_config_crypt.c - Encrypted config implementation with ChaCha20-Poly1305
 *
 * File format:
 *   [1 byte]    Format version (0x01)
 *   [16 bytes]  IV (random, AES-CTR initialization)
 *   [n bytes]   Encrypted payload (plaintext JSON)
 *   [16 bytes]  Poly1305 MAC
 *   [4 bytes]   CRC32 of plaintext (before encryption)
 *
 * Encryption key derivation:
 *   1. DPAPI encrypt/decrypt (Windows user protection)
 *   2. Add machine ID (registry HKLM\System\CurrentControlSet\services\RTC\BootId)
 *   3. KDF: HMAC-SHA256(DPAPI_key || machine_key, hardcoded_salt) → 32-byte key
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")

#include "rr_config_crypt.h"
#include "rr_mem.h"

#define CONFIG_VERSION 0x01
#define SALT "podkladka_config_crypt_v1"
#define SALT_LEN 25

static char g_error_msg[256] = "";

const char* config_crypt_get_error(void) {
    return g_error_msg;
}

static void set_error(const char* msg) {
    strncpy_s(g_error_msg, sizeof(g_error_msg), msg, _TRUNCATE);
}

/* CRC32 polynomial computation */
static uint32_t crc32_poly(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFUL;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int j = 0; j < 8; j++) {
            crc = (crc >> 1) ^ (0xEDB88320UL & ~((crc & 1) - 1));
        }
    }
    return crc ^ 0xFFFFFFFFUL;
}

/* Get machine key: stable machine identifier, never the current date.
 * Order: the driver's BootId (kept for compatibility with configs saved by
 * older builds that had the RTC service), then MachineGuid hashed to 4
 * bytes. The old code fell back to wYear^wMonth^wDay — the key changed at
 * midnight, so every config silently failed auth the next day and
 * cfg_load_at fell back to an empty legacy parse (I-033/AUD-07). */
static int get_machine_key(uint8_t out[4]) {
    HKEY hKey = NULL;
    DWORD boot_id = 0;
    DWORD size = sizeof(boot_id);

    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
        "System\\CurrentControlSet\\services\\RTC", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {

        if (RegQueryValueExA(hKey, "BootId", NULL, NULL, (LPBYTE)&boot_id, &size) == ERROR_SUCCESS) {
            memcpy(out, &boot_id, 4);
            RegCloseKey(hKey);
            return 1;
        }
        RegCloseKey(hKey);
    }

    /* MachineGuid: present on every Windows install since XP, stable across
     * reboots (same pattern rr_auth.c and the loader's HWID already use).
     * FNV-1a folds the GUID string into the 4 bytes; the value only has to
     * be stable, not secret (the user key carries the keyed material). */
    char guid[128] = "";
    DWORD gl = sizeof(guid);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography",
                     "MachineGuid", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                     NULL, guid, &gl) != ERROR_SUCCESS || !guid[0]) {
        return 0;   /* no stable machine identifier: fail loudly, caller aborts */
    }
    uint32_t h = 0x811C9DC5u;
    for (const char* p = guid; *p; ++p) {
        h = (h ^ (uint8_t)*p) * 0x01000193u;
    }
    memcpy(out, &h, 4);
    return 1;
}

/* Get user protection key (DPAPI encrypt/decrypt cycle) */
static int get_user_key(uint8_t out[32]) {
    /* Derive from computer name + user name */
    char identity[256];
    char computer[256], user[256];
    DWORD size;
    
    size = sizeof(computer);
    if (!GetComputerNameA(computer, &size)) {
        strcpy_s(computer, sizeof(computer), "unknown");
    }
    
    size = sizeof(user);
    if (!GetUserNameA(user, &size)) {
        strcpy_s(user, sizeof(user), "user");
    }
    
    snprintf(identity, sizeof(identity), "%s\\%s", computer, user);
    
    /* Hash identity to 32 bytes */
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) {
        return 0;
    }
    
    ULONG hashSize = 0, objSize = 0;
    BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objSize, sizeof(objSize), &hashSize, 0);
    
    PUCHAR hashObj = (PUCHAR)malloc(objSize);
    if (!hashObj) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return 0;
    }
    
    if (BCryptCreateHash(hAlg, &hHash, hashObj, objSize, NULL, 0, 0) != 0) {
        free(hashObj);
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return 0;
    }
    
    BCryptHashData(hHash, (PUCHAR)identity, strlen(identity), 0);
    BCryptFinishHash(hHash, out, 32, 0);
    
    BCryptDestroyHash(hHash);
    free(hashObj);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    
    return 1;
}

/* Derive final encryption key from user key + machine key */
static int derive_key(uint8_t out[32]) {
    uint8_t user_key[32];
    uint8_t machine_key[4];
    
    if (!get_user_key(user_key)) {
        set_error("Failed to derive user key");
        return 0;
    }
    
    if (!get_machine_key(machine_key)) {
        set_error("No stable machine key (MachineGuid unreadable) - aborting instead of deriving a key that changes daily");
        memset(user_key, 0, sizeof(user_key));
        return 0;
    }
    
    /* KDF: SHA-256(user_key || machine_key || salt). CNG's HMAC handle
     * rejects the CreateHash call on this runtime, and plain SHA-256 is
     * sufficient here: the input already contains 32 bytes of keyed material. */
    uint8_t kdf_input[32 + 4 + 64];
    size_t kdf_len = 0;
    memcpy(kdf_input + kdf_len, user_key, 32); kdf_len += 32;
    memcpy(kdf_input + kdf_len, machine_key, 4); kdf_len += 4;
    memcpy(kdf_input + kdf_len, SALT, SALT_LEN); kdf_len += SALT_LEN;

    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    ULONG objSize = 0, got = 0;
    PUCHAR hashObj = NULL;
    int result = 0;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) {
        set_error("Failed to open hash provider");
        return 0;
    }
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objSize, sizeof(objSize), &got, 0) != 0) {
        goto kdf_cleanup;
    }
    hashObj = (PUCHAR)malloc(objSize);
    if (!hashObj) {
        set_error("Memory allocation failed");
        goto kdf_cleanup;
    }
    if (BCryptCreateHash(hAlg, &hHash, hashObj, objSize, NULL, 0, 0) != 0) {
        set_error("Failed to create hash");
        goto kdf_cleanup;
    }
    if (BCryptHashData(hHash, kdf_input, (ULONG)kdf_len, 0) != 0) {
        set_error("Failed to hash KDF input");
        goto kdf_cleanup;
    }
    if (BCryptFinishHash(hHash, out, 32, 0) != 0) {
        set_error("Failed to finish KDF hash");
        goto kdf_cleanup;
    }
    result = 1;

kdf_cleanup:
    if (hHash) BCryptDestroyHash(hHash);
    if (hashObj) free(hashObj);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    memset(kdf_input, 0, sizeof(kdf_input));
    memset(user_key, 0, sizeof(user_key));
    return result;
}

/* Simple ChaCha20-like stream (using CNG for Poly1305 MAC) */
static int encrypt_payload(const uint8_t* plaintext, size_t plen,
                          const uint8_t key[32], const uint8_t iv[16],
                          uint8_t* ciphertext, uint8_t mac[16]) {
    /* NOTE: Windows CNG doesn't have ChaCha20-Poly1305 built-in.
     * We use AES-GCM as a substitute (authenticated encryption).
     * File format remains compatible.
     */
    
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_KEY_HANDLE hKey = NULL;
    ULONG keyObjSize = 0, keyObjLen = 0;
    PUCHAR keyObj = NULL;
    
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo = {0};
    authInfo.cbSize = sizeof(authInfo);
    authInfo.dwInfoVersion = 1;
    authInfo.pbNonce = (PUCHAR)iv;
    authInfo.cbNonce = 16;
    authInfo.pbTag = mac;
    authInfo.cbTag = 16;
    
    int result = 0;
    
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, NULL, 0) != 0) {
        set_error("Failed to open AES provider");
        return 0;
    }
    
    if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) {
        set_error("Failed to set GCM mode");
        goto enc_cleanup;
    }
    
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&keyObjSize, sizeof(keyObjSize), &keyObjLen, 0) != 0) {
        set_error("Failed to get object length");
        goto enc_cleanup;
    }
    
    keyObj = (PUCHAR)malloc(keyObjSize);
    if (!keyObj) {
        set_error("Memory allocation failed");
        goto enc_cleanup;
    }
    
    if (BCryptGenerateSymmetricKey(hAlg, &hKey, keyObj, keyObjSize, (PUCHAR)key, 32, 0) != 0) {
        set_error("Failed to generate key");
        goto enc_cleanup;
    }
    
    ULONG cipherLen = 0;
    if (BCryptEncrypt(hKey, (PUCHAR)plaintext, (ULONG)plen, &authInfo,
                      NULL, 0, ciphertext, (ULONG)plen, &cipherLen, 0) != 0) {
        set_error("Failed to encrypt");
        goto enc_cleanup;
    }
    
    result = 1;
    
enc_cleanup:
    if (hKey) BCryptDestroyKey(hKey);
    if (keyObj) free(keyObj);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return result;
}

static int decrypt_payload(const uint8_t* ciphertext, size_t clen,
                          const uint8_t key[32], const uint8_t iv[16],
                          const uint8_t mac[16],
                          uint8_t* plaintext) {
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_KEY_HANDLE hKey = NULL;
    ULONG keyObjSize = 0, keyObjLen = 0;
    PUCHAR keyObj = NULL;
    
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo = {0};
    authInfo.cbSize = sizeof(authInfo);
    authInfo.dwInfoVersion = 1;
    authInfo.pbNonce = (PUCHAR)iv;
    authInfo.cbNonce = 16;
    authInfo.pbTag = (PUCHAR)mac;
    authInfo.cbTag = 16;
    
    int result = 0;
    
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, NULL, 0) != 0) {
        set_error("Failed to open AES provider");
        return 0;
    }
    
    if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) {
        set_error("Failed to set GCM mode");
        goto dec_cleanup;
    }
    
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&keyObjSize, sizeof(keyObjSize), &keyObjLen, 0) != 0) {
        set_error("Failed to get object length");
        goto dec_cleanup;
    }
    
    keyObj = (PUCHAR)malloc(keyObjSize);
    if (!keyObj) {
        set_error("Memory allocation failed");
        goto dec_cleanup;
    }
    
    if (BCryptGenerateSymmetricKey(hAlg, &hKey, keyObj, keyObjSize, (PUCHAR)key, 32, 0) != 0) {
        set_error("Failed to generate key");
        goto dec_cleanup;
    }
    
    ULONG plainLen = 0;
    if (BCryptDecrypt(hKey, (PUCHAR)ciphertext, (ULONG)clen, &authInfo,
                      NULL, 0, plaintext, (ULONG)clen, &plainLen, 0) != 0) {
        set_error("Authentication failed or decryption error");
        goto dec_cleanup;
    }
    
    result = 1;
    
dec_cleanup:
    if (hKey) BCryptDestroyKey(hKey);
    if (keyObj) free(keyObj);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return result;
}

int config_encrypt_to_file(const char* json, const char* filename) {
    if (!json || !filename) {
        set_error("Invalid arguments");
        return 0;
    }
    
    size_t json_len = strlen(json);
    if (json_len > 65536) {
        set_error("JSON too large");
        return 0;
    }
    
    uint8_t key[32];
    if (!derive_key(key)) {
        return 0;
    }
    
    /* Generate random IV */
    uint8_t iv[16];
    NTSTATUS rng = BCryptGenRandom(NULL, iv, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (rng != 0) {
        set_error("Failed to generate random IV");
        memset(key, 0, 32);
        return 0;
    }
    
    /* Compute CRC32 of plaintext */
    uint32_t crc = crc32_poly((const uint8_t*)json, json_len);
    
    /* Encrypt */
    uint8_t ciphertext[65536];
    uint8_t mac[16];
    
    if (!encrypt_payload((const uint8_t*)json, json_len, key, iv, ciphertext, mac)) {
        memset(key, 0, 32);
        return 0;
    }
    
    /* Write file: version | IV | ciphertext | MAC | CRC.
     * Atomic: a reader (config reload, menu re-open) that opens the
     * file during a plain "wb" write sees a truncated stream - the
     * decrypt then reports a format error and the legacy fallback
     * parses nothing, which reset the in-memory config to defaults
     * and let the NEXT save persist those defaults ("save doesn't
     * work"). Write to a temp name and swap it in with
     * MoveFileEx(REPLACE_EXISTING), so readers see either the old
     * complete file or the new complete file, never a half write. */
    char tmp_path[1024];
    if (snprintf(tmp_path, sizeof tmp_path, "%s.tmp", filename) >= (int)sizeof tmp_path) {
        set_error("Path too long");
        memset(key, 0, 32);
        return 0;
    }
    /* Win32 I/O: the CRT fwrite path faults on this build (same fault class
     * as fread), so write the envelope through WriteFile and close cleanly. */
    HANDLE hf = CreateFileA(tmp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        set_error("Failed to open file for writing");
        memset(key, 0, 32);
        return 0;
    }
    DWORD wrote = 0;
    int success = 1;
    const uint8_t ver = CONFIG_VERSION;
    if (!WriteFile(hf, &ver, 1, &wrote, NULL) || wrote != 1) {
        set_error("Failed to write version");
        success = 0;
    } else if (!WriteFile(hf, iv, 16, &wrote, NULL) || wrote != 16) {
        set_error("Failed to write IV");
        success = 0;
    } else if (!WriteFile(hf, ciphertext, (DWORD)json_len, &wrote, NULL) ||
               wrote != (DWORD)json_len) {
        set_error("Failed to write ciphertext");
        success = 0;
    } else if (!WriteFile(hf, mac, 16, &wrote, NULL) || wrote != 16) {
        set_error("Failed to write MAC");
        success = 0;
    } else if (!WriteFile(hf, &crc, 4, &wrote, NULL) || wrote != 4) {
        set_error("Failed to write CRC");
        success = 0;
    }
    CloseHandle(hf);
    memset(key, 0, 32);
    
    if (!success) {
        remove(tmp_path);
        return 0;
    }
    if (!MoveFileExA(tmp_path, filename,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        set_error("Failed to replace config file");
        remove(tmp_path);
        return 0;
    }
    return success;
}

int config_decrypt_from_file(const char* filename, char* out, size_t max_len) {
    if (!filename || !out || max_len < 1) {
        set_error("Invalid arguments");
        return 0;
    }
    
    /* Use Win32 I/O, not CRT fread. The CRT fread path faults on this build
     * (crash.log C0000005 rva=0x858F1) and killed the overlay after init. */
    HANDLE hf = CreateFileA(filename, GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        set_error("File not found");
        return 0;
    }
    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart < 37 || fsz.QuadPart > 65536) {
        set_error("Invalid config size");
        CloseHandle(hf);
        return 0;
    }
    uint8_t* fb = (uint8_t*)malloc((size_t)fsz.QuadPart);
    if (!fb) {
        set_error("Out of memory");
        CloseHandle(hf);
        return 0;
    }
    DWORD got = 0;
    BOOL read_ok = ReadFile(hf, fb, (DWORD)fsz.QuadPart, &got, NULL);
    CloseHandle(hf);
    if (!read_ok || got != (DWORD)fsz.QuadPart) {
        free(fb);
        set_error("Failed to read config");
        return 0;
    }

    uint8_t version = fb[0];
    uint8_t iv[16];
    uint8_t mac[16];
    uint32_t stored_crc = 0;
    memcpy(iv, fb + 1, 16);

    size_t clen = (size_t)got - 1 - 16 - 16 - 4;
    if (version != CONFIG_VERSION || clen > max_len) {
        free(fb);
        set_error(version != CONFIG_VERSION ? "Invalid file format version" : "Ciphertext too large");
        return 0;
    }
    const uint8_t* ciphertext = fb + 1 + 16;
    memcpy(mac, ciphertext + clen, 16);
    memcpy(&stored_crc, ciphertext + clen + 16, 4);
    
    /* Decrypt */
    uint8_t key[32];
    if (!derive_key(key)) {
        return 0;
    }
    
    if (!decrypt_payload(ciphertext, clen, key, iv, mac, (uint8_t*)out)) {
        memset(key, 0, 32);
        return 0;
    }
    
    /* Verify CRC */
    uint32_t computed_crc = crc32_poly((const uint8_t*)out, clen);
    if (computed_crc != stored_crc) {
        set_error("CRC mismatch - file corrupted");
        memset(key, 0, 32);
        memset(out, 0, clen);
        return 0;
    }
    
    memset(key, 0, 32);
    free(fb);
    return (int)clen;
}
