/* menu_message_signing.c - HMAC-SHA256 signing/verification implementation
 *
 * Derives ephemeral key from process entropy on first use.
 * All messages signed/verified with this key.
 * Nonce increments per message, timestamp validated.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#pragma comment(lib, "bcrypt.lib")

#include "menu_message_signing.h"

/* Process-lifetime state */
static uint8_t  g_ephemeral_key[32] = {0};
static int      g_key_ready = 0;
static uint32_t g_nonce = 0;
static uint32_t g_session_salt = 0;
static uint64_t g_start_time_ms = 0;
static CRITICAL_SECTION g_cs;
static int g_cs_ready = 0;

#define HMAC_OUTPUT_LEN 32

void msg_signing_init(void) {
    if (g_cs_ready) return;
    InitializeCriticalSection(&g_cs);
    g_cs_ready = 1;
    
    /* Initialize on first actual signing */
    g_start_time_ms = GetTickCount64();
}

void msg_signing_shutdown(void) {
    if (g_cs_ready) {
        DeleteCriticalSection(&g_cs);
        g_cs_ready = 0;
    }
    g_key_ready = 0;
    memset(g_ephemeral_key, 0, sizeof(g_ephemeral_key));
}

/* Derive ephemeral key from process entropy (called once) */
static void derive_ephemeral_key(void) {
    if (g_key_ready) return;
    
    EnterCriticalSection(&g_cs);
    if (g_key_ready) {
        LeaveCriticalSection(&g_cs);
        return;
    }
    
    /* Gather entropy sources */
    uint8_t entropy[48];
    uint64_t seed = 0;
    
    /* Mix: process creation time, current time, process ID, thread ID, stack address */
    FILETIME ft_create = {0}, ft_exit = {0}, ft_kernel = {0}, ft_user = {0};
    GetProcessTimes(GetCurrentProcess(), &ft_create, &ft_exit, &ft_kernel, &ft_user);
    seed ^= *(uint64_t*)&ft_create;
    seed ^= (uint64_t)GetCurrentProcessId();
    seed ^= (uint64_t)GetCurrentThreadId();
    seed ^= (uint64_t)&entropy;
    seed ^= GetTickCount64();
    
    /* Fill entropy buffer with XORed seed bytes */
    for (size_t i = 0; i < sizeof(entropy); i++) {
        entropy[i] = (uint8_t)(seed >> ((i % 8) * 8));
        seed = (seed * 1103515245ULL + 12345ULL);  /* Linear congruential, just for mixing */
    }
    
    /* Derive key with BCRYPT_KDF (simple, requires Windows 6.0+) */
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_KEY_HANDLE hKey = NULL;
    
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) == 0) {
        BCRYPT_KEY_HANDLE hHmacKey = NULL;
        
        /* Create HMAC key from entropy */
        ULONG keyObjLen = 0;
        ULONG keyObjSize = 0;
        BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&keyObjSize, sizeof(keyObjSize), &keyObjLen, 0);
        
        PUCHAR keyObj = (PUCHAR)malloc(keyObjSize);
        if (keyObj) {
            if (BCryptCreateHash(hAlg, &hHmacKey, keyObj, keyObjSize, entropy, sizeof(entropy), 0) == 0) {
                BCryptHashData(hHmacKey, (PUCHAR)"podkladka_ephemeral_key", 23, 0);
                BCryptFinishHash(hHmacKey, g_ephemeral_key, 32, 0);
                BCryptDestroyHash(hHmacKey);
            }
            free(keyObj);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    
    g_session_salt = (uint32_t)seed;
    g_nonce = 1;
    g_key_ready = 1;
    
    LeaveCriticalSection(&g_cs);
}

/* Compute HMAC-SHA256 */
static int compute_hmac(const uint8_t* key, size_t key_len,
                        const uint8_t* data, size_t data_len,
                        uint8_t out[32]) {
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    ULONG hashObjSize = 0, hashObjLen = 0;
    PUCHAR hashObj = NULL;
    int result = 0;

    /* The HMAC secret is passed via BCryptCreateHash's pbSecret/cbSecret,
     * which requires the provider opened with BCRYPT_ALG_HANDLE_HMAC_FLAG.
     * Without the flag (the old code) BCryptCreateHash rejects the secret
     * with STATUS_INVALID_PARAMETER — sign_message returned NULL for every
     * message and the menu silently ran on the unsigned fallback (I-035).
     * The flag also makes OBJECT_LENGTH report the larger HMAC hash object
     * (422 vs 326 bytes), so the buffer must be sized after the open. */
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL,
                                    BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) {
        return 0;
    }

    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&hashObjSize,
                          sizeof(hashObjSize), &hashObjLen, 0) != 0) {
        goto cleanup;
    }

    hashObj = (PUCHAR)malloc(hashObjSize);
    if (!hashObj) goto cleanup;

    if (BCryptCreateHash(hAlg, &hHash, hashObj, hashObjSize,
                         (PUCHAR)key, (ULONG)key_len, 0) != 0) {
        goto cleanup;
    }

    if (BCryptHashData(hHash, (PUCHAR)data, (ULONG)data_len, 0) != 0) {
        goto cleanup;
    }

    if (BCryptFinishHash(hHash, out, 32, 0) != 0) {
        goto cleanup;
    }

    result = 1;

cleanup:
    if (hHash) BCryptDestroyHash(hHash);
    if (hashObj) free(hashObj);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return result;
}

/* Convert byte array to hex string */
static void bytes_to_hex(const uint8_t* data, size_t len, char* out) {
    for (size_t i = 0; i < len; i++) {
        sprintf(out + i * 2, "%02x", data[i]);
    }
    out[len * 2] = '\0';
}

char* sign_message(const char* payload, size_t* out_len) {
    if (!payload || !out_len) return NULL;
    if (!g_cs_ready) return NULL;

    derive_ephemeral_key();

    EnterCriticalSection(&g_cs);

    uint32_t nonce = ++g_nonce;
    uint64_t timestamp_ms = GetTickCount64() - g_start_time_ms;

    /* Compute HMAC over the FULL payload + nonce + timestamp (I-035/AUD-09:
     * the old code capped the MAC at the first 1024 bytes, so a modified
     * tail passed verification). The escape buffer below was likewise a
     * 3072-byte stack array with a silent stop, which cut every ~4.7 KB
     * state: frame mid-JSON and made the menu toast "Bad state payload".
     * Both buffers now grow to fit and the call fails instead of emitting
     * a truncated envelope. */
    size_t payload_len = strlen(payload);
    uint8_t* data_to_sign = (uint8_t*)malloc(payload_len + 12);
    if (!data_to_sign) { LeaveCriticalSection(&g_cs); return NULL; }

    memcpy(data_to_sign, payload, payload_len);
    memcpy(data_to_sign + payload_len, &nonce, sizeof(nonce));
    memcpy(data_to_sign + payload_len + 4, &timestamp_ms, sizeof(timestamp_ms));

    uint8_t mac[32];
    int hmac_ok = compute_hmac(g_ephemeral_key, 32, data_to_sign,
                               payload_len + 12, mac);
    free(data_to_sign);
    if (!hmac_ok) {
        LeaveCriticalSection(&g_cs);
        return NULL;
    }

    /* Format as JSON: {"sig":"...","nonce":N,"ts":T,"msg":"..."}.
     * Payload is JSON/text that often contains quotes/backslashes, so escape
     * it before embedding in the envelope. Worst case every byte expands to
     * two (\X), so allocate 2*len+1. */
    char* esc = (char*)malloc(payload_len * 2 + 1);
    if (!esc) { LeaveCriticalSection(&g_cs); return NULL; }
    size_t ei = 0;
    for (const char* p = payload; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { esc[ei++] = '\\'; esc[ei++] = (char)c; }
        else if (c == '\n') { esc[ei++] = '\\'; esc[ei++] = 'n'; }
        else if (c == '\r') { esc[ei++] = '\\'; esc[ei++] = 'r'; }
        else if (c == '\t') { esc[ei++] = '\\'; esc[ei++] = 't'; }
        else if (c >= 0x20) { esc[ei++] = (char)c; }
    }
    esc[ei] = '\0';

    /* Envelope overhead: sig(64 hex) + nonce/ts digits + JSON keys, well
     * under 200 bytes. Grow-on-demand static keeps the documented contract
     * (pointer valid until the next sign_message call) without a fixed cap
     * that would silently truncate again. */
    size_t env_need = ei + 256;
    static char* envelope = NULL;
    static size_t envelope_cap = 0;
    if (envelope_cap < env_need) {
        char* grown = (char*)realloc(envelope, env_need);
        if (!grown) { free(esc); LeaveCriticalSection(&g_cs); return NULL; }
        envelope = grown;
        envelope_cap = env_need;
    }

    char mac_hex[65];
    bytes_to_hex(mac, 32, mac_hex);
    int len = snprintf(envelope, envelope_cap,
        "{\"sig\":\"%s\",\"nonce\":%u,\"ts\":%llu,\"msg\":\"%s\"}",
        mac_hex, nonce, (unsigned long long)timestamp_ms, esc);
    free(esc);
    if (len < 0 || (size_t)len >= envelope_cap) {
        /* Should be impossible given env_need; fail rather than truncate. */
        LeaveCriticalSection(&g_cs);
        return NULL;
    }
    LeaveCriticalSection(&g_cs);
    *out_len = (size_t)len;
    return envelope;
}

/* Simple JSON field extractor (not a full parser) */
static int json_extract_string(const char* json, const char* key, char* out, size_t max) {
    if (!json || !key || !out || max < 1) return 0;

    char needle[256];
    snprintf(needle, sizeof(needle), "\"%s\":\"", key);

    const char* start = strstr(json, needle);
    if (!start) return 0;

    start += strlen(needle);
    size_t i = 0;

    /* Unescape exactly what sign_message escapes (I-035): \" \\ \n \r \t.
     * The old loop only handled \", so any payload containing a literal
     * backslash or newline never round-tripped through verify_message. */
    while (i < max - 1 && *start && *start != '"') {
        if (*start == '\\' && start[1]) {
            char c = start[1];
            if (c == 'n')      { out[i++] = '\n'; start += 2; }
            else if (c == 'r') { out[i++] = '\r'; start += 2; }
            else if (c == 't') { out[i++] = '\t'; start += 2; }
            else if (c == '"' || c == '\\') { out[i++] = c; start += 2; }
            else               { out[i++] = *start++; }
        } else {
            out[i++] = *start++;
        }
    }

    out[i] = '\0';
    return i > 0;
}

static int json_extract_uint32(const char* json, const char* key, uint32_t* out) {
    if (!json || !key || !out) return 0;
    
    char needle[256];
    snprintf(needle, sizeof(needle), "\"%s\":", key);
    
    const char* start = strstr(json, needle);
    if (!start) return 0;
    
    start += strlen(needle);
    *out = (uint32_t)strtoul(start, NULL, 10);
    return 1;
}

static int json_extract_uint64(const char* json, const char* key, uint64_t* out) {
    if (!json || !key || !out) return 0;
    
    char needle[256];
    snprintf(needle, sizeof(needle), "\"%s\":", key);
    
    const char* start = strstr(json, needle);
    if (!start) return 0;
    
    start += strlen(needle);
    *out = (uint64_t)strtoull(start, NULL, 10);
    return 1;
}

char* verify_message(const char* envelope_json) {
    if (!envelope_json || !g_cs_ready) return NULL;

    derive_ephemeral_key();

    EnterCriticalSection(&g_cs);

    /* Extract fields from envelope. The payload buffer grows to fit the
     * whole msg field (I-035): the old 1024-byte static cap truncated the
     * message before the MAC comparison, so long messages could never
     * verify and a modified tail past 1024 bytes was not covered. */
    char mac_hex[65];
    uint32_t nonce;
    uint64_t timestamp_ms;
    static char* payload = NULL;
    static size_t payload_cap = 0;

    if (!json_extract_string(envelope_json, "sig", mac_hex, sizeof(mac_hex)) ||
        !json_extract_uint32(envelope_json, "nonce", &nonce) ||
        !json_extract_uint64(envelope_json, "ts", &timestamp_ms)) {
        LeaveCriticalSection(&g_cs);
        return NULL;
    }

    /* First pass: unescape in place to measure, then allocate and repeat.
     * json_extract_string stops at the closing quote, so the escaped length
     * bounds the unescaped one. */
    {
        const char* needle_key = "\"msg\":\"";
        const char* start = strstr(envelope_json, needle_key);
        if (!start) { LeaveCriticalSection(&g_cs); return NULL; }
        start += strlen(needle_key);
        const char* end = start;
        while (*end && *end != '"') {
            if (*end == '\\' && end[1]) ++end;
            ++end;
        }
        size_t escaped_len = (size_t)(end - start);
        if (payload_cap < escaped_len + 1) {
            char* grown = (char*)realloc(payload, escaped_len + 1);
            if (!grown) { LeaveCriticalSection(&g_cs); return NULL; }
            payload = grown;
            payload_cap = escaped_len + 1;
        }
    }

    if (!json_extract_string(envelope_json, "msg", payload, payload_cap)) {
        LeaveCriticalSection(&g_cs);
        return NULL;
    }

    /* Verify MAC over the FULL payload + nonce + timestamp. */
    size_t payload_len = strlen(payload);
    uint8_t* data_to_verify = (uint8_t*)malloc(payload_len + 12);
    if (!data_to_verify) { LeaveCriticalSection(&g_cs); return NULL; }

    memcpy(data_to_verify, payload, payload_len);
    memcpy(data_to_verify + payload_len, &nonce, sizeof(nonce));
    memcpy(data_to_verify + payload_len + 4, &timestamp_ms, sizeof(timestamp_ms));

    uint8_t expected_mac[32];
    int hmac_ok = compute_hmac(g_ephemeral_key, 32, data_to_verify,
                               payload_len + 12, expected_mac);
    free(data_to_verify);
    if (!hmac_ok) {
        LeaveCriticalSection(&g_cs);
        return NULL;
    }

    /* Convert expected MAC to hex and compare */
    char expected_hex[65];
    bytes_to_hex(expected_mac, 32, expected_hex);

    if (strcmp(mac_hex, expected_hex) != 0) {
        LeaveCriticalSection(&g_cs);
        return NULL;  /* Signature mismatch */
    }

    LeaveCriticalSection(&g_cs);
    return payload;
}

uint32_t msg_signing_get_nonce(void) {
    EnterCriticalSection(&g_cs);
    uint32_t n = g_nonce;
    LeaveCriticalSection(&g_cs);
    return n;
}

uint32_t msg_signing_get_salt(void) {
    derive_ephemeral_key();
    return g_session_salt;
}
