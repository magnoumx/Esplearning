/* loader_integrity.h - Code section integrity verification
 *
 * Validates that the .text section hasn't been patched or hooked at runtime.
 * Computed at startup and re-checked periodically.
 */

#ifndef LOADER_INTEGRITY_H
#define LOADER_INTEGRITY_H

#include <windows.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Compute integrity checksum of .text section */
uint32_t integrity_compute(HMODULE hmod);

/* Verify integrity at runtime */
int integrity_verify(HMODULE hmod, uint32_t expected_crc);

/* Scan for detectable anti-analysis patterns */
int has_anti_debug_hooks(HMODULE hmod);

#ifdef __cplusplus
}
#endif

#endif /* LOADER_INTEGRITY_H */
