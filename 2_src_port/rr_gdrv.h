/* rr_gdrv.h — Kernel R/W backend using Gigabyte gdrv.sys.
 *
 * Provides cross-process memory reading via IOCTL_GIO_MEMCPY and
 * physical memory page-table walking. No custom driver needed.
 */
#ifndef RR_GDRV_H
#define RR_GDRV_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Open gdrv.sys (loads via SCM if needed), verify IOCTL, resolve kernel symbols.
 * gdrv_path: full path to gdrv.sys file on disk.
 * Returns 1 on success, 0 on failure. */
int  gio_open(const char* gdrv_path);

/* Unload gdrv.sys and clean up. */
void gio_close(void);

/* 1 if the GIO backend is ready for reads. */
int  gio_ready(void);

/* Attach to a target process by PID: finds EPROCESS, reads CR3. */
int  gio_attach(unsigned long pid);

/* Read `n` bytes from virtual address `va` in the attached process.
 * Returns 1 on success, 0 on failure. */
int  gio_read(uint64_t va, void* out, unsigned long n);

/* Read a batch (array of {addr, size, dst} items). Returns success count. */
int  gio_read_batch(void* items, int n);

/* Get the kernel ImageFileName of the attached process. */
int  gio_proc_name(char* out, int cap);

/* Resolve the attached process's PEB address without OpenProcess (EAC sees
 * that call). Reads EPROCESS.Peb and validates it against the game DTB, so
 * module walks work when only the kernel backend is active. 0 = unknown. */
uint64_t gio_peb(void);

/* Enumerate committed user-space regions from the target's page tables. The
 * NxPort driver answers rr_query_region directly, but when only GIO is loaded
 * there is no VAD query, so the heap scanners need this list to find anything.
 * `out` is treated as an array of {uint64_t base, uint64_t size}; returns the
 * number of regions written (0 on failure). Result is cached briefly. */
int  gio_fill_regions(void* out, int max, uint64_t min_bytes);

/* Diagnostic: log derived EPROCESS field offsets (name/pid/links/dtb) for the
 * running Windows build to gio_debug.log. Requires gio_open() first. */
int  gio_eprocess_layout(void);

#ifdef __cplusplus
}
#endif

#endif /* RR_GDRV_H */
