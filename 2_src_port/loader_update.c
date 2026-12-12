/*
 * loader_update.c - Binary update loader with Ed25519 signature verification
 * 
 * This module handles fetching, verifying, and executing signed loader binaries
 * from the Nexus CDN (updates.thenexus.cc and cdn.updates.thenexus.cc).
 * 
 * Public Key: Embedded below (32 bytes, Ed25519)
 * Private Key: Stored securely in CI/CD as NEXUS_PRIVATE_KEY environment variable
 * 
 * To generate your Ed25519 keypair:
 * 1. Follow 01_ED25519_KEY_GENERATION.md
 * 2. Extract the public key using the provided script
 * 3. Replace NEXUS_PUBLIC_KEY_HEX below with your actual key
 * 4. Keep the private key secure in your CI/CD secrets
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <windows.h>

/* ============================================================================
 * PUBLIC KEY - EDIT THIS WITH YOUR ACTUAL KEY
 * ============================================================================
 * 
 * This is a placeholder. Extract your 32-byte Ed25519 public key in hex.
 * 
 * To extract from your PEM file:
 *   openssl pkey -in nexus_public.pem -pubin -text -noout | grep -A 31 "pub:"
 * 
 * Or use the provided sign_binary.sh/ps1 script which outputs the key.
 * 
 * Example (DO NOT USE - generate your own):
 *   11 a7 83 62 f8 7a 44 4a 95 4e 6b 93 1e b1 2e 36
 *   a1 b2 c3 d4 e5 f6 07 18 29 3a 4b 5c 6d 7e 8f 90
 */

#define NEXUS_PUBLIC_KEY_HEX \
    0x11, 0xa7, 0x83, 0x62, 0xf8, 0x7a, 0x44, 0x4a, \
    0x95, 0x4e, 0x6b, 0x93, 0x1e, 0xb1, 0x2e, 0x36, \
    0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6, 0x07, 0x18, \
    0x29, 0x3a, 0x4b, 0x5c, 0x6d, 0x7e, 0x8f, 0x90

static const uint8_t g_nexus_public_key[32] = { NEXUS_PUBLIC_KEY_HEX };

/* Ed25519 constants */
#define ED25519_PUBLIC_KEY_SIZE  32
#define ED25519_SIGNATURE_SIZE   64
#define ED25519_SECRET_KEY_SIZE  32

/* ============================================================================
 * Platform-specific crypto
 * ============================================================================
 * 
 * This is a wrapper around native Windows crypto APIs (CNG) for Ed25519
 * verification. For other platforms, use libsodium or OpenSSL.
 */

#ifdef _WIN32
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ntdll.lib")

typedef NTSTATUS (__stdcall *BCryptOpenAlgorithmProvider_t)(
    BCRYPT_ALG_HANDLE *phAlgorithm,
    LPCWSTR pszAlgId,
    LPCWSTR pszImplementation,
    ULONG dwFlags
);

typedef NTSTATUS (__stdcall *BCryptVerifySignature_t)(
    BCRYPT_KEY_HANDLE hKey,
    VOID *pPaddingInfo,
    PUCHAR pbHash,
    ULONG cbHash,
    PUCHAR pbSignature,
    ULONG cbSignature,
    ULONG dwFlags
);

typedef NTSTATUS (__stdcall *BCryptImportKeyPair_t)(
    BCRYPT_ALG_HANDLE hAlgorithm,
    BCRYPT_KEY_HANDLE hImportKey,
    LPCWSTR pszBlobType,
    BCRYPT_KEY_HANDLE *phKey,
    PUCHAR pbInput,
    ULONG cbInput,
    ULONG dwFlags
);

typedef NTSTATUS (__stdcall *BCryptDestroyKey_t)(
    BCRYPT_KEY_HANDLE hKey
);

typedef NTSTATUS (__stdcall *BCryptCloseAlgorithmProvider_t)(
    BCRYPT_ALG_HANDLE hAlgorithm,
    ULONG dwFlags
);

#endif

/* ============================================================================
 * Portable verification using libsodium (optional)
 * ============================================================================
 * 
 * If using libsodium (recommended for portability):
 * 
 *   int crypto_sign_open(unsigned char *m, unsigned long long *mlen_p,
 *       const unsigned char *sm, unsigned long long smlen,
 *       const unsigned char *pk);
 * 
 * Or verify-only:
 * 
 *   int crypto_sign_verify_detached(const unsigned char *sig,
 *       const unsigned char *m, unsigned long long mlen,
 *       const unsigned char *pk);
 */

#ifdef USING_LIBSODIUM
#include <sodium.h>

static int loader_verify_signature(
    const uint8_t *message,
    size_t message_size,
    const uint8_t *signature,
    const uint8_t *public_key)
{
    if (sodium_init() < 0) {
        return 0;  // Libsodium initialization failed
    }
    
    return crypto_sign_verify_detached(signature, message, message_size, public_key) == 0;
}
#endif

/* ============================================================================
 * Basic verification placeholder (for Windows CNG or external verification)
 * ============================================================================
 * 
 * This is a template. For production, integrate:
 * 1. libsodium (recommended): Link against libsodium
 * 2. Windows CNG: Use BCrypt* APIs (shown below as example)
 * 3. OpenSSL: Use EVP_* functions
 * 4. External verification: Call your verification service
 */

/**
 * loader_verify_signature
 * 
 * Verifies an Ed25519 signature over a binary.
 * 
 * @param message: Pointer to the binary data
 * @param message_size: Size of the binary in bytes
 * @param signature: 64-byte Ed25519 signature
 * @param public_key: 32-byte Ed25519 public key (use g_nexus_public_key)
 * 
 * @return: 1 if signature is valid, 0 if invalid or error
 * 
 * Notes:
 * - This is a stub implementation. Replace with actual verification.
 * - See 02_BINARY_SIGNING_SCRIPT.md for how signatures are generated.
 * - Use libsodium for portable, constant-time verification.
 */
static int loader_verify_signature(
    const uint8_t *message,
    size_t message_size,
    const uint8_t *signature,
    const uint8_t *public_key)
{
    if (!message || !signature || !public_key || message_size == 0) {
        fprintf(stderr, "[LOADER] Invalid arguments to verify_signature\n");
        return 0;
    }
    
    if (message_size > 0x7FFFFFFF) {
        fprintf(stderr, "[LOADER] Message size exceeds limit\n");
        return 0;
    }
    
    /*
     * IMPLEMENTATION OPTIONS:
     * 
     * Option 1: Use libsodium (recommended)
     * -------
     * #include <sodium.h>
     * 
     * if (sodium_init() < 0) return 0;
     * return crypto_sign_verify_detached(signature, message, message_size, public_key);
     * 
     * 
     * Option 2: Use Windows CNG (native, no dependencies)
     * -------
     * See loader_verify_signature_cng() below.
     * 
     * 
     * Option 3: Use OpenSSL (if available in your environment)
     * -------
     * See loader_verify_signature_openssl() below.
     * 
     * 
     * Option 4: Remote verification (external service)
     * -------
     * POST the binary and signature to your verification endpoint.
     * return remote_verify(message, message_size, signature);
     */
    
    /*
     * PLACEHOLDER: This always returns 0 (invalid).
     * Replace with one of the implementations above.
     */
    fprintf(stderr, "[LOADER] WARNING: Using placeholder verification (always fails)\n");
    fprintf(stderr, "[LOADER] Replace loader_verify_signature() with actual verification\n");
    fprintf(stderr, "[LOADER] See comments above for implementation options\n");
    return 0;
}

/* ============================================================================
 * Example: Windows CNG Implementation
 * ============================================================================
 * Uncomment and use if targeting Windows only.
 */

#ifdef LOADER_USE_CNG
static int loader_verify_signature_cng(
    const uint8_t *message,
    size_t message_size,
    const uint8_t *signature,
    const uint8_t *public_key)
{
    NTSTATUS status;
    BCRYPT_ALG_HANDLE alg_handle = NULL;
    BCRYPT_KEY_HANDLE key_handle = NULL;
    int result = 0;
    
    /* Open Ed25519 algorithm provider */
    status = BCryptOpenAlgorithmProvider(&alg_handle, L"ECDSA_P256", NULL, 0);
    if (!NT_SUCCESS(status)) {
        fprintf(stderr, "[LOADER] BCryptOpenAlgorithmProvider failed: 0x%08X\n", status);
        goto cleanup;
    }
    
    /* Import public key */
    status = BCryptImportKeyPair(alg_handle, NULL, L"ECCPUBLICBLOB",
        &key_handle, (PUCHAR)public_key, ED25519_PUBLIC_KEY_SIZE, 0);
    if (!NT_SUCCESS(status)) {
        fprintf(stderr, "[LOADER] BCryptImportKeyPair failed: 0x%08X\n", status);
        goto cleanup;
    }
    
    /* Verify signature */
    status = BCryptVerifySignature(key_handle, NULL,
        (PUCHAR)message, (ULONG)message_size,
        (PUCHAR)signature, ED25519_SIGNATURE_SIZE, 0);
    
    result = NT_SUCCESS(status) ? 1 : 0;
    
cleanup:
    if (key_handle) BCryptDestroyKey(key_handle);
    if (alg_handle) BCryptCloseAlgorithmProvider(alg_handle, 0);
    
    return result;
}
#endif

/* ============================================================================
 * Example: OpenSSL Implementation
 * ============================================================================
 * Uncomment and use if OpenSSL is available.
 */

#ifdef LOADER_USE_OPENSSL
#include <openssl/evp.h>
#include <openssl/pem.h>

static int loader_verify_signature_openssl(
    const uint8_t *message,
    size_t message_size,
    const uint8_t *signature,
    const uint8_t *public_key)
{
    EVP_PKEY *pkey = NULL;
    EVP_MD_CTX *ctx = NULL;
    int result = 0;
    
    /* Create EVP_PKEY from raw bytes */
    pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, NULL, 
        (const unsigned char *)public_key, ED25519_PUBLIC_KEY_SIZE);
    if (!pkey) {
        fprintf(stderr, "[LOADER] EVP_PKEY_new_raw_public_key failed\n");
        return 0;
    }
    
    /* Create message digest context */
    ctx = EVP_MD_CTX_new();
    if (!ctx) {
        fprintf(stderr, "[LOADER] EVP_MD_CTX_new failed\n");
        EVP_PKEY_free(pkey);
        return 0;
    }
    
    /* Verify signature */
    if (EVP_DigestVerifyInit(ctx, NULL, NULL, NULL, pkey) <= 0) {
        fprintf(stderr, "[LOADER] EVP_DigestVerifyInit failed\n");
        goto cleanup;
    }
    
    if (EVP_DigestVerifyUpdate(ctx, message, message_size) <= 0) {
        fprintf(stderr, "[LOADER] EVP_DigestVerifyUpdate failed\n");
        goto cleanup;
    }
    
    result = EVP_DigestVerifyFinal(ctx, (unsigned char *)signature, 
        ED25519_SIGNATURE_SIZE) == 1 ? 1 : 0;
    
cleanup:
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    
    return result;
}
#endif

/* ============================================================================
 * Binary update loading and verification
 * ============================================================================
 */

/**
 * loader_load_from_cdn
 * 
 * Downloads a signed binary from the Nexus CDN and verifies it.
 * 
 * @param url: Base URL (e.g., "https://cdn.updates.thenexus.cc")
 * @param binary_name: Filename (e.g., "loader.exe")
 * @param output_buffer: Pointer to store the verified binary
 * @param output_size: Pointer to store the binary size
 * 
 * @return: 1 if successful and verified, 0 on any error
 * 
 * Flow:
 * 1. Download binary_name from CDN
 * 2. Download binary_name.sig from CDN
 * 3. Verify signature using embedded public key
 * 4. Return verified binary in output_buffer
 */
int loader_load_from_cdn(
    const char *url,
    const char *binary_name,
    uint8_t **output_buffer,
    size_t *output_size)
{
    if (!url || !binary_name || !output_buffer || !output_size) {
        fprintf(stderr, "[LOADER] Invalid arguments to loader_load_from_cdn\n");
        return 0;
    }
    
    /*
     * TODO: Implement CDN download using WinHTTP or similar
     * 
     * Steps:
     * 1. Download "url/binary_name" to memory
     * 2. Download "url/binary_name.sig" to memory
     * 3. Verify: loader_verify_signature(binary_data, binary_size, sig_data, g_nexus_public_key)
     * 4. If valid, copy binary_data to output_buffer and set output_size
     * 5. Return 1 (success) or 0 (failure/invalid signature)
     */
    
    fprintf(stderr, "[LOADER] CDN loader not yet implemented\n");
    fprintf(stderr, "[LOADER] URL: %s, Binary: %s\n", url, binary_name);
    
    return 0;
}

/**
 * loader_verify_local_binary
 * 
 * Verifies a binary file on disk using the embedded public key.
 * 
 * @param binary_path: Path to the binary file
 * @param signature_path: Path to the .sig file
 * 
 * @return: 1 if signature is valid, 0 otherwise
 * 
 * Example:
 *   if (loader_verify_local_binary("C:\\loader.exe", "C:\\loader.exe.sig")) {
 *       printf("Signature valid, safe to execute\\n");
 *   } else {
 *       printf("Signature invalid or corrupt\\n");
 *   }
 */
int loader_verify_local_binary(
    const char *binary_path,
    const char *signature_path)
{
    FILE *binary_file = NULL;
    FILE *sig_file = NULL;
    uint8_t *binary_data = NULL;
    uint8_t signature[ED25519_SIGNATURE_SIZE];
    size_t binary_size;
    int result = 0;
    
    if (!binary_path || !signature_path) {
        fprintf(stderr, "[LOADER] Invalid arguments to loader_verify_local_binary\n");
        return 0;
    }
    
    /* Open and read binary */
    binary_file = fopen(binary_path, "rb");
    if (!binary_file) {
        fprintf(stderr, "[LOADER] Cannot open binary: %s\n", binary_path);
        return 0;
    }
    
    fseek(binary_file, 0, SEEK_END);
    binary_size = ftell(binary_file);
    fseek(binary_file, 0, SEEK_SET);
    
    if (binary_size == 0 || binary_size > 0x40000000) {  /* 1 GB limit */
        fprintf(stderr, "[LOADER] Binary size invalid: %zu bytes\n", binary_size);
        fclose(binary_file);
        return 0;
    }
    
    binary_data = (uint8_t *)malloc(binary_size);
    if (!binary_data) {
        fprintf(stderr, "[LOADER] Memory allocation failed for binary\n");
        fclose(binary_file);
        return 0;
    }
    
    if (fread(binary_data, 1, binary_size, binary_file) != binary_size) {
        fprintf(stderr, "[LOADER] Failed to read binary\n");
        goto cleanup;
    }
    
    fclose(binary_file);
    binary_file = NULL;
    
    /* Open and read signature */
    sig_file = fopen(signature_path, "rb");
    if (!sig_file) {
        fprintf(stderr, "[LOADER] Cannot open signature: %s\n", signature_path);
        goto cleanup;
    }
    
    if (fread(signature, 1, ED25519_SIGNATURE_SIZE, sig_file) != ED25519_SIGNATURE_SIZE) {
        fprintf(stderr, "[LOADER] Signature file size incorrect\n");
        goto cleanup;
    }
    
    fclose(sig_file);
    sig_file = NULL;
    
    /* Verify */
    result = loader_verify_signature(binary_data, binary_size, signature, g_nexus_public_key);
    
    if (result) {
        fprintf(stderr, "[LOADER] ✓ Signature valid: %s\n", binary_path);
    } else {
        fprintf(stderr, "[LOADER] ✗ Signature invalid or corrupt\n");
    }
    
cleanup:
    if (binary_file) fclose(binary_file);
    if (sig_file) fclose(sig_file);
    if (binary_data) free(binary_data);
    
    return result;
}

/* ============================================================================
 * Example usage and test
 * ============================================================================
 */

#ifdef LOADER_TEST_MAIN
int main(void)
{
    printf("=== Nexus Loader Update Verification ===\n\n");
    
    printf("Public Key (hex):\n");
    for (int i = 0; i < ED25519_PUBLIC_KEY_SIZE; i++) {
        printf("%02x%s", g_nexus_public_key[i], (i + 1) % 8 == 0 ? "\n" : " ");
    }
    printf("\n\n");
    
    /* Test local verification */
    printf("Testing local binary verification...\n");
    if (loader_verify_local_binary("loader.exe", "loader.exe.sig")) {
        printf("✓ Binary signature verified\n");
    } else {
        printf("✗ Binary signature invalid\n");
    }
    
    /* Test CDN loading */
    printf("\nTesting CDN download and verification...\n");
    uint8_t *buffer = NULL;
    size_t size = 0;
    if (loader_load_from_cdn("https://cdn.updates.thenexus.cc", "loader.exe", &buffer, &size)) {
        printf("✓ Downloaded and verified from CDN: %zu bytes\n", size);
        free(buffer);
    } else {
        printf("✗ CDN download or verification failed\n");
    }
    
    return 0;
}
#endif

#endif  /* LOADER_UPDATE_C */
