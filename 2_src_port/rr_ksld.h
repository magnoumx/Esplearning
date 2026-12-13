/* rr_ksld.h — KslD.sys (Windows Defender) kernel memory backend. */
#ifndef RR_KSLD_H
#define RR_KSLD_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int  ksld_open(void);
void ksld_close(void);
int  ksld_ready(void);
int  ksld_attach(unsigned long pid);
unsigned long long ksld_peb(void);
int  ksld_read(uint64_t va, void* out, unsigned long n);
int  ksld_read_batch(void* items, int n);
#ifdef __cplusplus
}
#endif
#endif
