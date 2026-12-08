/* rr_mem.h - Read-only user-mode target-memory access for ROB RUN.
 *
 * Stripped 2026-12-08 from the NxPort IOCTL transport: reads go through
 * OpenProcess(PROCESS_VM_READ) + ReadProcessMemory, regions through
 * VirtualQueryEx. The write path, remote allocation, thread creation,
 * mouse injection, process hiding and the --drvcheck device diagnostics
 * were removed with the kernel driver. Helpers locate modules through the
 * target PEB and loader list, including GameAssembly.dll. Windows structure
 * offsets used by those helpers are layout assumptions for the supported
 * x64 build; verify them when changing Windows versions.
 */
#ifndef RR_MEM_H
#define RR_MEM_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Lifecycle. rr_drv_open opens the attached target with read-only rights;
 * it returns 0 when no target pid is attached yet (diagnostics that do not
 * need a target still run). */
int  rr_drv_open(void);
void rr_drv_close(void);
int  rr_drv_live(void);          /* 1 = a successful read happened           */
int  rr_drv_ready(void);         /* 1 = target process handle open           */

/* Raw access: each individual request is limited to 64 KiB. */
int  rr_read (uint64_t addr, void* out, size_t n);

/* Read up to n address/size/destination items per call. Return the
 * successful-item count, zero for an invalid/empty request, or -1 when
 * every item failed. Only successful items are copied; callers can retry
 * with rr_read().
 */
typedef struct RR_RD_REQ {
    uint64_t addr;
    uint32_t size;
    void*    dst;
} RR_RD_REQ;
int  rr_read_batch(RR_RD_REQ* items, int n);
extern long g_batch_status, g_batch_info, g_batch_expected;

/* One memory-region descriptor for a target address (VirtualQueryEx). */
typedef struct RR_REGION {
    uint64_t base, size;
    uint32_t state, protect, type;
} RR_REGION;
int  rr_query_region(uint64_t addr, RR_REGION* out);

/* Small-read helpers return zero on failure. Check rr_ok() to distinguish
 * a failed read from a successfully read zero.
 */
uint64_t rr_u64(uint64_t addr);
uint32_t rr_u32(uint64_t addr);
int32_t  rr_i32(uint64_t addr);
float    rr_f32(uint64_t addr);
int      rr_ok(void);            /* 1 = the last small read succeeded        */

/* Target process. */
extern uint32_t g_rr_pid;
int      rr_attach(const char* exe_name);   /* 0 = not running              */
void     rr_force_pid(uint32_t pid);        /* attach to an exact pid      */
/* Return 1 if the PID appears in the process snapshot, 0 if absent, or
 * -1 if enumeration fails. A failed snapshot is not evidence of absence.
 */
int      rr_process_visible(uint32_t pid);
uint64_t rr_image_base(void);               /* PEB->ImageBaseAddress        */
uint64_t rr_peb(void);                      /* Cached target PEB address. */

/* Module lookup through the target PEB. name is case-insensitive, e.g.
 * "GameAssembly.dll". On success *base is the loaded base and *size the
 * SizeOfImage from the LDR entry. */
int rr_module(const char* name, uint64_t* base, uint32_t* size);

/* Enumerates the target's loaded modules (same LDR walk). names is a flat
 * buffer of max entries x 64 bytes. Returns the number written. Used by
 * --probe to show that the PEB walk is alive even when no IL2CPP module is
 * present in the target. */
int rr_modules(char* names, uint64_t* bases, uint32_t* sizes, int max);

/* Pattern scan over a module image. */
/* Pattern mask: x matches a fixed byte and ? matches any byte. Return
 * the number of hits, up to max_hits, and fill hits[] with absolute addresses.
 */
int rr_scan(uint64_t start, uint64_t size, const uint8_t* pat, const char* mask,
            uint64_t* hits, int max_hits);

/* Diagnostics. */
long rr_stat_calls(void);        /* reads since the last reset              */
long rr_stat_bytes(void);
long rr_stat_inflight(void);      /* threads currently inside a read        */
long rr_stat_slow(void);          /* reads that took over a second          */

#ifdef __cplusplus
}
#endif

#endif /* RR_MEM_H */
