/* rr_wdt.h — Kernel R/W backend using WDTKernel.sys (Dell Watchdog Timer).
 *
 * Uses the same driver the spoofer loads (\\.\__WDT__).
 * Provides physical memory R/W via byte-granular IOCTLs,
 * then walks page tables for virtual→physical translation.
 */
#ifndef RR_WDT_H
#define RR_WDT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Open the WDT device (must already be loaded by the spoofer). */
int  wdt_open(void);

/* Close the device. */
void wdt_close(void);

/* 1 if the WDT backend is ready. */
int  wdt_ready(void);

/* Attach to a target process by PID. */
int  wdt_attach(unsigned long pid);

/* Read n bytes from virtual address va in the attached process. */
int  wdt_read(uint64_t va, void* out, unsigned long n);

/* Read a batch of items. */
int  wdt_read_batch(void* items, int n);

#ifdef __cplusplus
}
#endif

#endif /* RR_WDT_H */
