/* loader_update.h - Auto-update mechanism with Cloudflare integration
 *
 * Checks for new loader version at startup, downloads from Cloudflare CDN,
 * verifies signature, and self-replaces if newer version available.
 *
 * Update endpoint: https://updates.thenexus.cc/v1/loader/check
 * Cloudflare worker validates signature + serves via CDN
 */

#ifndef LOADER_UPDATE_H
#define LOADER_UPDATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Update check result */
typedef struct {
    int available;              /* 1 = new version, 0 = current */
    char version[32];           /* e.g., "1.2.5" */
    char download_url[256];     /* Full URL to .exe.signed */
    char signature[256];        /* Hex-encoded Ed25519 signature */
    uint64_t file_size;         /* Expected size after download */
    char sha256[65];            /* Hex-encoded SHA256 of .exe */
} UpdateInfo;

/* Check for updates (non-blocking, with timeout) */
int update_check(UpdateInfo* info);

/* Download and verify update, replace current binary */
int update_install(const UpdateInfo* info);

/* Get current loader version string */
const char* update_current_version(void);

#ifdef __cplusplus
}
#endif

#endif /* LOADER_UPDATE_H */
