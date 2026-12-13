/* loader_session.h - Session token binding
 *
 * Binds loader to specific overlay process to prevent swapping.
 * Session token passed to overlay at startup; overlay validates on each auth.
 */

#ifndef LOADER_SESSION_H
#define LOADER_SESSION_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Session token (unique per loader + overlay pair) */
typedef struct {
    uint32_t token;         /* Random value unique to this session */
    uint32_t loader_base;   /* Loader.exe base address */
    uint32_t overlay_pid;   /* RobRunPort.exe process ID */
    uint64_t timestamp;     /* Session creation time */
} SessionToken;

/* Generate unique session token */
void session_token_generate(SessionToken* out);

/* Validate session token (overlay calls this) */
int session_token_validate(const SessionToken* token);

/* Encode session token as hex string for transmission */
int session_token_encode(const SessionToken* token, char* out, size_t out_len);

/* Decode session token from hex string */
int session_token_decode(const char* hex, SessionToken* out);

#ifdef __cplusplus
}
#endif

#endif /* LOADER_SESSION_H */
