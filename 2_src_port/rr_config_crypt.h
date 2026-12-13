/* rr_config_crypt.h - Encrypted configuration storage
 *
 * Format version 2 (default write format, APP-011):
 *   Generates a fresh 256-bit random data-encryption key (DEK) and 96-bit
 *   nonce per save, wraps the DEK with Windows DPAPI (CryptProtectData with
 *   CRYPTPROTECT_UI_FORBIDDEN and domain-separation entropy), and encrypts
 *   the payload with AES-256-GCM authenticating the full v2 header as AAD.
 *   CRC32 additionally checks accidental corruption.
 *
 * Legacy format version 1 (read-only migration path):
 *   Older version-1 files derived an AES-256-GCM key from local identity
 *   fields. config_decrypt_from_file still reads version-1 files so existing
 *   preferences migrate cleanly to version 2 on the next save.
 *
 * Shareable appearance export codes are handled separately in the UI/codec
 * layer and must never include credentials, tokens, or protected settings.
 *
 * Usage:
 *   // Save encrypted (writes format version 2):
 *   config_encrypt_to_file(json_string, "config.enc");
 *
 *   // Load decrypted (supports version 2 and legacy version 1):
 *   char json[4096];
 *   config_decrypt_from_file("config.enc", json, sizeof(json));
 */

#ifndef RR_CONFIG_CRYPT_H
#define RR_CONFIG_CRYPT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Encrypt plaintext JSON and save to file.
 * Returns: 1 on success, 0 on error (file I/O, encryption failure)
 */
int config_encrypt_to_file(const char* json, const char* filename);

/* Load and decrypt config from file.
 * out: buffer to receive decrypted JSON (must be max_len bytes)
 * max_len: size of output buffer
 * Returns: number of bytes decrypted (0 if file not found, decryption fails, or corrupted)
 * Note: Returned string is NOT null-terminated; caller must add if needed.
 */
int config_decrypt_from_file(const char* filename, char* out, size_t max_len);

/* Get the calling thread's last error message (for diagnostics). */
const char* config_crypt_get_error(void);

#ifdef __cplusplus
}
#endif

#endif
