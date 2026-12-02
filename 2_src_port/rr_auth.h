/* rr_auth.h - licence gate for the overlay.
 *
 * The gate is deliberately not a boolean the client owns: a patcher can flip
 * "licensed" in a minute, so the overlay also needs a value only the server can
 * mint. Everything here follows the reference client's model:
 *
 *   POST  /api/keyauth/client-verify   bind this machine, get a session token
 *   POST  /api/client/report-issue     diagnostics, invalid key, tamper alerts
 *
 * The reply is ECDSA-P256 signed over the exact body. The public key ships in
 * this file; the signing key never leaves the Worker. A tampered reply, a
 * patched gate or an expired token all fail closed.
 *
 * The token is short-lived and re-issued by the heartbeat. Session gain derived
 * from the server's per-session key scales the aim output, so a cracked build
 * that patches the boolean still moves with a factor of 0 (no tracking).
 */
#ifndef RR_AUTH_H
#define RR_AUTH_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    RR_AUTH_IDLE = 0,
    RR_AUTH_CHECKING,
    RR_AUTH_OK,
    RR_AUTH_INVALID,
    RR_AUTH_EXPIRED,
    RR_AUTH_HWID_MISMATCH,
    RR_AUTH_HWID_REQUIRED,
    RR_AUTH_OFFLINE,
    RR_AUTH_MAINTENANCE,
    RR_AUTH_TAMPER
} RR_AUTH_STATE;

/* Starts the worker thread. `license_key` may be empty for an interactive
 * prompt; a key typed into the menu is accepted by rr_auth_set_key().
 */
void rr_auth_start(const char* license_key);
void rr_auth_stop(void);

/* Replace the key and re-verify immediately. */
void rr_auth_set_key(const char* license_key);
void rr_auth_trust(const char* license_key);

RR_AUTH_STATE rr_auth_state(void);
/* Human-readable line for the footer; never empty while not idle. */
const char* rr_auth_message(void);
/* Unix seconds of the licence expiry, 0 for lifetime, -1 unknown. */
long long rr_auth_expiry(void);
const char* rr_auth_plan(void);

/* 1 while a server token is present, unexpired and bound to this key+HWID. */
int rr_auth_live(void);
/* Session gain 0.90..1.10 from the server key; 0.0 when not live. */
float rr_auth_gain(void);
/* 1 when the cloud reports a newer build; copies its version into out. */
int rr_auth_update_pending(char* out, size_t n);
const char* rr_auth_version(void);

/* Stable machine id, "NXR-..." - the binding unit. */
int rr_auth_hwid(char* out, size_t n);

/* Diagnostic report; fire-and-forget, never blocks the caller. */
void rr_auth_report(const char* issue_type, const char* details);

#ifdef __cplusplus
}
#endif
#endif
