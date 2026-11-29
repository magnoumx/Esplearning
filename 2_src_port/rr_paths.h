/* rr_paths.h - one place for the data directory.
 *
 * Everything a customer needs to keep (licence key, settings, logs) lives in a
 * fixed folder instead of next to the executable: the overlay runs from a
 * random temp folder, so anything relative is deleted with it.
 */
#ifndef RR_PATHS_H
#define RR_PATHS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Creates and returns the data directory. C:\Nexus when it can be created,
 * %LOCALAPPDATA%\Nexus otherwise. Returns 1 on success. */
int rr_home_dir(char* out, size_t n);

/* "<home>\<leaf>" for settings files. Falls back to the executable folder when
 * the home directory is unavailable. */
void rr_data_path(const char* leaf, char* out, size_t n);

/* "<home>\logs\<leaf>", created on demand. Falls back to the executable
 * folder, so logging never silently stops. */
void rr_log_path(const char* leaf, char* out, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* RR_PATHS_H */
