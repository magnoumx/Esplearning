/* rr_hmac.h - HMAC-SHA256 response verification
 *
 * Verifies server responses are authentic using HMAC-SHA256.
 * The shared secret is derived from the user's key hash + a static salt.
 *
 * Protocol:
 *   1. Client sends: { key, hwid, nonce }
 *   2. Server responds: { success, data, signature }
 *   3. Client verifies: HMAC-SHA256(response_body, derived_secret) == signature
 *
 * This prevents:
 *   - MITM tampering with responses
 *   - Replay attacks (nonce is included in signed data)
 *   - Cracked clients faking server responses
 *
 * Usage:
 *   char sig[65];
 *   rr_hmac_sign(response_body, strlen(response_body), user_key, sig, sizeof(sig));
 *   if (rr_hmac_verify(response_body, len, expected_sig, user_key)) { ... }
 */
#ifndef RR_HMAC_H
#define RR_HMAC_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <string.h>
#include <stdio.h>

#pragma comment(lib, "bcrypt.lib")

#ifdef __cplusplus
extern "C" {
#endif

/* Static salt (must match server) */
static const unsigned char g_rr_hmac_salt[] = {
    0x4E, 0x58, 0x52, 0x2D, 0x48, 0x4D, 0x41, 0x43,  /* NXR-HMAC */
    0x2D, 0x53, 0x41, 0x4C, 0x54, 0x2D, 0x56, 0x31   /* -SALT-V1 */
};

/* Derive HMAC key from user key + salt
 * Returns 1 on success, 0 on error
 */
static __inline int rr_hmac_derive_key(const char* user_key, unsigned char derived[32]) {
    if (!user_key || !derived) return 0;
    
    /* Concatenate: salt + user_key */
    char material[256];
    size_t salt_len = sizeof(g_rr_hmac_salt);
    size_t key_len = strlen(user_key);
    if (salt_len + key_len >= sizeof(material)) return 0;
    
    memcpy(material, g_rr_hmac_salt, salt_len);
    memcpy(material + salt_len, user_key, key_len);
    
    /* SHA-256 hash the material */
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    int ok = 0;
    
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) goto done;
    if (BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0) != 0) goto done;
    if (BCryptHashData(hHash, (PUCHAR)material, (ULONG)(salt_len + key_len), 0) != 0) goto done;
    if (BCryptFinishHash(hHash, derived, 32, 0) != 0) goto done;
    ok = 1;
    
done:
    SecureZeroMemory(material, sizeof(material));
    if (hHash) BCryptDestroyHash(hHash);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

/* Compute HMAC-SHA256 of data
 * out_hex: receives 64-char hex string + null terminator (65 bytes total)
 * Returns 1 on success, 0 on error
 */
static __inline int rr_hmac_sign(const void* data, size_t data_len,
                                  const char* user_key, char* out_hex, size_t out_len) {
    if (!data || !user_key || !out_hex || out_len < 65) return 0;
    
    /* Derive the HMAC key */
    unsigned char hmac_key[32];
    if (!rr_hmac_derive_key(user_key, hmac_key)) return 0;
    
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    unsigned char digest[32];
    int ok = 0;
    
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) goto done;
    if (BCryptCreateHash(hAlg, &hHash, NULL, 0, hmac_key, 32, 0) != 0) goto done;
    if (BCryptHashData(hHash, (PUCHAR)data, (ULONG)data_len, 0) != 0) goto done;
    if (BCryptFinishHash(hHash, digest, 32, 0) != 0) goto done;
    
    /* Convert to hex */
    for (int i = 0; i < 32; i++) {
        _snprintf_s(out_hex + i * 2, 3, _TRUNCATE, "%02x", digest[i]);
    }
    out_hex[64] = '\0';
    ok = 1;
    
done:
    SecureZeroMemory(hmac_key, sizeof(hmac_key));
    SecureZeroMemory(digest, sizeof(digest));
    if (hHash) BCryptDestroyHash(hHash);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

/* Verify HMAC-SHA256 signature
 * expected_sig: 64-char hex string
 * Returns 1 if valid, 0 if invalid or error
 */
static __inline int rr_hmac_verify(const void* data, size_t data_len,
                                    const char* expected_sig, const char* user_key) {
    if (!expected_sig || strlen(expected_sig) != 64) return 0;
    
    char computed[65];
    if (!rr_hmac_sign(data, data_len, user_key, computed, sizeof(computed))) return 0;
    
    /* Constant-time comparison to prevent timing attacks */
    int diff = 0;
    for (int i = 0; i < 64; i++) {
        diff |= (computed[i] ^ expected_sig[i]);
    }
    
    SecureZeroMemory(computed, sizeof(computed));
    return diff == 0;
}

/* Generate a cryptographic nonce (24 hex chars = 12 bytes entropy)
 * out: must be at least 25 bytes
 */
static __inline void rr_hmac_nonce(char* out, size_t out_len) {
    if (!out || out_len < 25) return;
    
    unsigned char bytes[12];
    if (BCryptGenRandom(NULL, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        /* Fallback to pseudo-random if CNG fails */
        LARGE_INTEGER qpc;
        QueryPerformanceCounter(&qpc);
        unsigned __int64 seed = qpc.QuadPart ^ GetTickCount64() ^ 
                                ((unsigned __int64)GetCurrentProcessId() << 32);
        for (int i = 0; i < 12; i++) {
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            bytes[i] = (unsigned char)(seed >> 56);
        }
    }
    
    for (int i = 0; i < 12; i++) {
        _snprintf_s(out + i * 2, 3, _TRUNCATE, "%02x", bytes[i]);
    }
    out[24] = '\0';
}

/* Verify server timestamp is within acceptable range (prevent replay)
 * server_time: Unix timestamp from server
 * max_drift_seconds: Maximum allowed time difference
 * Returns 1 if valid, 0 if expired/future
 */
static __inline int rr_hmac_verify_timestamp(long long server_time, int max_drift_seconds) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    
    /* Convert to Unix timestamp */
    ULARGE_INTEGER uli;
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    long long now = (long long)((uli.QuadPart - 116444736000000000ULL) / 10000000ULL);
    
    long long diff = now - server_time;
    if (diff < 0) diff = -diff;
    
    return diff <= max_drift_seconds;
}

#ifdef __cplusplus
}
#endif
#endif /* RR_HMAC_H */
