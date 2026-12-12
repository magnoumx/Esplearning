/* menu_message_signing.h - HMAC-SHA256 message integrity for WebView2 communication
 *
 * All messages between the overlay and menu (via WebView2) are signed with
 * an ephemeral key derived from process entropy. This prevents:
 *   - Attackers hooking message callbacks to modify settings
 *   - Injecting fake commands or forged configuration
 *   - Tampering with authentication state through message manipulation
 *
 * Usage:
 *   // Send signed message:
 *   char* envelope = sign_message(json_payload, &env_len);
 *   g_wv->PostWebMessageAsJson(CComBSTR(envelope));
 *
 *   // Verify received message:
 *   char* payload = verify_message(envelope_json);
 *   if (!payload) { fprintf(stderr, "Invalid signature\n"); return; }
 *   handle_menu_command(payload);
 */

#ifndef MENU_MESSAGE_SIGNING_H
#define MENU_MESSAGE_SIGNING_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Message envelope structure (in JSON):
 *   {
 *     "sig": "hex-encoded HMAC-SHA256",
 *     "nonce": uint32 (incremented each message),
 *     "ts": uint64 (milliseconds since start),
 *     "msg": "original payload"
 *   }
 */

/* Initialize message signing (called once at menu startup) */
void msg_signing_init(void);

/* Sign a message, returning JSON envelope string.
 * out_len: receives length of returned string (excluding null terminator)
 * Returns: pointer to static buffer (valid until next call), or NULL on error.
 * CRITICAL: Caller must use immediately; buffer is overwritten on next call.
 */
char* sign_message(const char* payload, size_t* out_len);

/* Verify and extract payload from signed envelope JSON.
 * Returns: pointer to static buffer containing the original payload, or NULL if:
 *   - JSON parsing fails
 *   - HMAC signature is invalid
 *   - Nonce/timestamp check fails
 *   - Message replay detected
 * CRITICAL: Caller must use immediately; buffer is overwritten on next call.
 */
char* verify_message(const char* envelope_json);

/* Get current session nonce (for diagnostics) */
uint32_t msg_signing_get_nonce(void);

/* Get current session salt (for diagnostics) */
uint32_t msg_signing_get_salt(void);

/* Shutdown message signing (cleanup on menu close) */
void msg_signing_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
