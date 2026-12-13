/* loader_cert_pin.h - Certificate pinning
 *
 * Pins server TLS certificate SHA256 to prevent MITM attacks.
 * Validates during update endpoint connection.
 */

#ifndef LOADER_CERT_PIN_H
#define LOADER_CERT_PIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pin a certificate by its SHA256 hash of SPKI (Subject Public Key Info) */
typedef struct {
    uint8_t hash[32];       /* SHA256 hash */
    const char* domain;     /* e.g., "updates.thenexus.cc" */
} CertPin;

/* Add certificate pin to whitelist */
int cert_pin_add(const char* domain, const uint8_t sha256[32]);

/* Verify certificate during TLS handshake */
int cert_pin_verify(const char* domain, const uint8_t cert_sha256[32]);

/* Get pinned cert for domain (returns hash or NULL) */
const uint8_t* cert_pin_get(const char* domain);

/* Clear all pins (on shutdown) */
void cert_pin_clear(void);

#ifdef __cplusplus
}
#endif

#endif /* LOADER_CERT_PIN_H */
