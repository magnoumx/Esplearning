/* rr_orelia.h — Orelia IOCTL driver (\\.\Steam64) backend. */
#ifndef RR_ORELIA_H
#define RR_ORELIA_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int  orelia_open(void);
void orelia_close(void);
int  orelia_ready(void);
int  orelia_attach(unsigned long pid);
unsigned long long orelia_peb(void);
int  orelia_read(uint64_t va, void* out, unsigned long n);
int  orelia_read_batch(void* items, int n);
#ifdef __cplusplus
}
#endif
#endif
