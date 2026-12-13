/* rr_stealth.c - UD stealth primitives.
 *
 * Uses the memory transport (rr_mem.c) to erase traces inside the game
 * process after injection, and local utilities for pre-map preparation.
 *
 * AGENTS.md §3.1: erase PE headers after mapping, randomize section names
 * per build, verify stealth with real checks.
 */
#include "rr_stealth.h"
#include "rr_mem.h"

#include <windows.h>
#include <bcrypt.h>
#include <string.h>
#include <stdio.h>

#pragma comment(lib, "bcrypt.lib")

/* ---- PE header erasure ------------------------------------------------- */

int stealth_erase_pe_header(uint64_t module_base) {
    if (!module_base) return 0;

    /* Read the DOS header to find the PE header offset and total header size. */
    uint8_t dos[0x40];
    if (!rr_read(module_base, dos, sizeof dos)) return 0;
    if (dos[0] != 'M' || dos[1] != 'Z') return 0;

    int32_t pe_off = 0;
    memcpy(&pe_off, dos + 0x3C, 4);
    if (pe_off < 0x40 || pe_off > 0x1000) return 0;

    /* Read the optional header to get SizeOfHeaders. */
    uint8_t pe_hdr[0x18];
    if (!rr_read(module_base + (uint64_t)pe_off, pe_hdr, sizeof pe_hdr)) return 0;
    if (pe_hdr[0] != 'P' || pe_hdr[1] != 'E') return 0;

    uint16_t opt_size = 0;
    memcpy(&opt_size, pe_hdr + 0x14, 2);

    /* SizeOfHeaders is at optional header + 0x3C (PE32+). */
    uint32_t hdr_size = 0;
    if (!rr_read(module_base + (uint64_t)pe_off + 0x18 + 0x3C, &hdr_size, 4)) return 0;
    if (hdr_size < 0x40 || hdr_size > 0x2000) hdr_size = 0x1000;

    /* Zero the entire header region. The pages are already committed as
     * MEM_IMAGE, so we just overwrite with zeros. */
    uint8_t zeros[0x200];
    memset(zeros, 0, sizeof zeros);

    for (uint32_t off = 0; off < hdr_size; off += (uint32_t)sizeof zeros) {
        uint32_t chunk = hdr_size - off;
        if (chunk > (uint32_t)sizeof zeros) chunk = (uint32_t)sizeof zeros;
        if (!rr_write(module_base + off, zeros, chunk)) return 0;
    }
    return 1;
}

int stealth_zero_remote(uint64_t addr, uint32_t size) {
    if (!addr || !size) return 0;
    uint8_t zeros[0x200];
    memset(zeros, 0, sizeof zeros);

    for (uint32_t off = 0; off < size; off += (uint32_t)sizeof zeros) {
        uint32_t chunk = size - off;
        if (chunk > (uint32_t)sizeof zeros) chunk = (uint32_t)sizeof zeros;
        if (!rr_write(addr + off, zeros, chunk)) return 0;
    }
    return 1;
}

/* ---- Section name randomization ---------------------------------------- */

static void fill_random_bytes(uint8_t* out, int n) {
    /* BCryptGenRandom is available on all supported Windows versions. */
    if (BCryptGenRandom(NULL, out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        /* Fallback: rdtsc-based, not cryptographic but sufficient for names. */
        for (int i = 0; i < n; i++) {
            unsigned __int64 t = __rdtsc();
            out[i] = (uint8_t)(t ^ (t >> 8) ^ (t >> 16));
        }
    }
}

int stealth_randomize_sections(uint8_t* pe_buf, uint32_t pe_size) {
    if (!pe_buf || pe_size < 0x100) return 0;
    if (pe_buf[0] != 'M' || pe_buf[1] != 'Z') return 0;

    int32_t pe_off = 0;
    memcpy(&pe_off, pe_buf + 0x3C, 4);
    if (pe_off < 0x40 || (uint32_t)pe_off + 0x18 > pe_size) return 0;
    if (pe_buf[pe_off] != 'P' || pe_buf[pe_off + 1] != 'E') return 0;

    uint16_t nsec = 0, opt_size = 0;
    memcpy(&nsec, pe_buf + pe_off + 6, 2);
    memcpy(&opt_size, pe_buf + pe_off + 0x14, 2);
    if (nsec > 96) return 0;

    uint32_t sec_start = (uint32_t)pe_off + 0x18 + opt_size;
    if (sec_start + (uint32_t)nsec * 40 > pe_size) return 0;

    static const char charset[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    int count = 0;

    for (int i = 0; i < nsec; i++) {
        uint8_t* sec = pe_buf + sec_start + (uint32_t)i * 40;
        /* Generate a random 7-char name starting with '.' */
        sec[0] = '.';
        uint8_t rnd[7];
        fill_random_bytes(rnd, 7);
        for (int k = 0; k < 7; k++)
            sec[1 + k] = charset[rnd[k] % (sizeof(charset) - 1)];
        count++;
    }
    return count;
}

/* ---- Random name generation -------------------------------------------- */

void stealth_random_name(char* out, int len) {
    if (!out || len <= 0) return;
    static const char charset[] =
        "abcdefghijklmnopqrstuvwxyz"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "0123456789";
    uint8_t rnd[64];
    int todo = len < 64 ? len : 64;
    fill_random_bytes(rnd, todo);
    for (int i = 0; i < todo; i++)
        out[i] = charset[rnd[i] % (sizeof(charset) - 1)];
    out[todo] = 0;
}

/* ---- Module visibility check ------------------------------------------- */

int stealth_module_visible(uint64_t module_base) {
    if (!module_base) return 0;

    /* Walk the target's PEB->Ldr->InLoadOrderModuleList via the memory
     * transport. If the module_base appears as a DllBase in any entry, it is
     * still linked and therefore visible to EnumProcessModules / NtQueryVirtualMemory. */
    uint64_t peb = rr_peb();
    if (!peb) return 0;

    /* PEB->Ldr is at +0x18 (x64). */
    uint64_t ldr = rr_u64(peb + 0x18);
    if (!ldr) return 0;

    /* PEB_LDR_DATA.InLoadOrderModuleList is at +0x10. */
    uint64_t head = ldr + 0x10;
    uint64_t node = rr_u64(head);
    if (!node) return 0;

    for (int i = 0; i < 512 && node && node != head; i++) {
        /* LDR_DATA_TABLE_ENTRY.DllBase is at +0x30 (x64). */
        uint64_t dll_base = rr_u64(node + 0x30);
        if (dll_base == module_base) return 1;
        uint64_t next = rr_u64(node);
        if (next == node) break;
        node = next;
    }
    return 0;
}
