/* rr_clean.h - Steam / EOS ban-trace cleaner. */
#ifndef RR_CLEAN_H
#define RR_CLEAN_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clear the trace groups named in `mask` (comma list, or "all"), writing a
 * per-step report into `out`. Never deletes the game install or library.
 * Steps: temp, masq, prefetch, steam, eac, eos, net, report.
 */
void rr_clean_run(const char* mask, char* out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
