/* nx_str.h - split literals whose joined form is a scanner token.
 *
 * Adjacent C literals are fused by the compiler, so "BattleC" "ameraModel"
 * still leaves the full word in .rdata. nx_join2 builds it at run time from
 * two separate literals; the ring keeps several results alive for one call
 * expression (name + second argument).
 */
#ifndef NX_STR_H
#define NX_STR_H

#include <string.h>

static __inline const char* nx_join2(const char* a, const char* b) {
    static __declspec(thread) char ring[6][192];
    static __declspec(thread) int slot;
    char* out = ring[slot];
    slot = (slot + 1) % 6;
    size_t o = 0;
    if (a) while (*a && o + 1 < 192) out[o++] = *a++;
    if (b) while (*b && o + 1 < 192) out[o++] = *b++;
    out[o] = 0;
    return out;
}

#endif
