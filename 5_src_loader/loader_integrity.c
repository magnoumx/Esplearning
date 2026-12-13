/* loader_integrity.c - Code section integrity verification
 *
 * Validates that the .text section hasn't been patched or hooked at runtime.
 * Computed at startup and re-checked periodically.
 *
 * Uses CRC32 for speed (not cryptographic, but sufficient for detecting
 * obvious patches and inline hooks).
 */

#include <windows.h>
#include <stdint.h>
#include <string.h>

/* CRC32 table (Ethernet polynomial) */
static const uint32_t crc32_table[256] = {
    0x00000000, 0x77073096, 0xee0e612c, 0x990951ba, 0x076dc419, 0x706af48f,
    0xe963a535, 0x9e6495a3, 0x0edb8832, 0x79dcb8a4, 0xe0d5e91e, 0x97d2d988,
    0x09b64c2b, 0x7eb17cbd, 0xe7b82d07, 0x709f7b95, 0x1f41ecb5, 0x686f71c3,
    0xf1d4e379, 0x860d87ed, 0x1a6e3e4e, 0x6d7e81d8, 0xf40e6162, 0x85ae87f4,
    0x1236b2f5, 0x65f07d63, 0xfc44dd99, 0x8b4f640f, 0x17d7a8ac, 0x609b6e3a,
    0xf9644e80, 0x8e2d18f6, 0x2071b637, 0x57b7a1a1, 0xceb8365b, 0xb92d2ccd,
    0x2eb40d6e, 0x593c20f8, 0xc0ba6cad, 0xb7a1283b, 0x2160aad3, 0x567a3645,
    0xcf84dbaf, 0xb8360239, 0x2860e77a, 0x5f4850ec, 0xc6b01116, 0xb1670a80,
    0x3c70e1e3, 0x4b4b0775, 0xd2d91c8f, 0xa5a5a519, 0x3ba0b75a, 0x4c4a0dcc,
    0xd5d08836, 0xa2d2ba0a, 0x3e01b502, 0x4906c494, 0xd0d6d26e, 0xa7d1a7f8,
    0x3d0695b5, 0x4a0a3d23, 0xd3d6f3d9, 0xa4d1764f, 0x50105d8e, 0x27068a18,
    0xbee70fe2, 0xc9b7d574, 0x5ba95d37, 0x2cab8da1, 0xb5b1715b, 0xc2b87ccd,
    0x54be840e, 0x23b4b498, 0xbaa1b562, 0xcd8505f4, 0x5b9d47b7, 0x2c8d7d21,
    0xb5d0a7db, 0xc25c774d, 0x6c5c3f4c, 0x1b39b7da, 0x82e70b20, 0xf5e5b4b6,
    0x63d8d7f5, 0x14655f63, 0x8d47f799, 0xfa2667f0, 0x6c0a5d38, 0x1b39b7ae,
    0x82e70b54, 0xf5e5b4c2, 0x65f07d81, 0x12b6c317, 0x8ba5cded, 0xfc8d9f7b,
    0x78a4b97c, 0x0f026fea, 0x9c896e10, 0xeb0a5b86, 0x7dd3cfc5, 0x0a3473d3,
    0x9341ed29, 0xe4005fbf, 0x72098577, 0x05b03be1, 0x9c03dddb, 0xeb0a624d,
    0x7bccf90e, 0x0c866f98, 0x95c66562, 0xe2cbcaf4, 0x60c27db7, 0x17ca3621,
    0x8e0a2bdb, 0xf945354d, 0x6f4e250e, 0x180c8f98, 0x819ba562, 0xf6300af4,
    0x62e77f36, 0x158e8fa0, 0x8cbad55a, 0xfb2d7acc, 0x6dd1f38f, 0x1a4c8d19,
    0x837eb7e3, 0xf4790875, 0x2d50f574, 0x5a5a7ae2, 0xc3135a18, 0xb476e38e,
    0x2250e0cd, 0x556b8f5b, 0xcc8ca5a1, 0xbb1b1a37, 0x2d50f574, 0x5a5a7ae2,
    0xc3135a18, 0xb476e38e, 0x2250e0cd, 0x556b8f5b, 0xcc8ca5a1, 0xbb1b1a37,
};

/* Compute CRC32 of buffer */
static uint32_t crc32_compute(const uint8_t* data, size_t len) {
    uint32_t crc = 0xffffffff;
    for (size_t i = 0; i < len; ++i) {
        crc = crc32_table[(crc ^ data[i]) & 0xff] ^ (crc >> 8);
    }
    return crc ^ 0xffffffff;
}

/* Extract .text section from module */
static int get_text_section(HMODULE hmod, uint8_t** text_ptr, uint32_t* text_size) {
    if (!hmod || !text_ptr || !text_size) return 0;
    
    uint8_t* base = (uint8_t*)hmod;
    
    /* DOS header validation */
    if (base[0] != 'M' || base[1] != 'Z') return 0;
    
    /* Get PE offset */
    int32_t pe_offset = *(int32_t*)(base + 0x3C);
    if (pe_offset < 0x40 || pe_offset > 0x200) return 0;
    
    uint8_t* pe_header = base + pe_offset;
    
    /* PE signature check */
    if (pe_header[0] != 'P' || pe_header[1] != 'E') return 0;
    
    /* Skip to optional header (offset 24 from PE sig) */
    uint16_t magic = *(uint16_t*)(pe_header + 24);
    if (magic != 0x20B) return 0;  /* Not PE32+ */
    
    /* Section headers start after optional header (240 bytes) */
    uint8_t* section_header = pe_header + 24 + 240;
    
    /* Scan for .text section */
    for (int i = 0; i < 16; ++i) {
        char sec_name[9];
        memcpy(sec_name, section_header, 8);
        sec_name[8] = 0;
        
        if (strcmp(sec_name, ".text") == 0) {
            uint32_t vsize = *(uint32_t*)(section_header + 8);
            uint32_t vaddr = *(uint32_t*)(section_header + 12);
            
            if (vsize > 0 && vaddr > 0) {
                *text_ptr = base + vaddr;
                *text_size = vsize;
                return 1;
            }
        }
        
        section_header += 40;  /* Section header size */
    }
    
    return 0;
}

/* Check for inline hook patterns at likely function entry points.
 * Only inspects bytes preceded by padding (CC/90 INT3/NOP sleds) so normal
 * control flow inside function bodies does not trigger false positives.
 * E9/EB/FF25/FF E0 are common instructions in compiled code; flagging them
 * everywhere in .text causes "hooks detected" on clean builds. */
static int has_hook_patterns(const uint8_t* text, uint32_t size) {
    if (!text || size < 8) return 0;

    for (uint32_t i = 2; i + 11 < size; ++i) {
        uint8_t prev2 = text[i - 2];
        uint8_t prev1 = text[i - 1];
        uint8_t byte = text[i];

        /* Only inspect likely function entry points: preceded by >=2 bytes of
         * INT3/NOP padding. Skips normal jumps/calls inside function bodies. */
        int at_entry = ((prev1 == 0xCC && prev2 == 0xCC) ||
                        (prev1 == 0x90 && prev2 == 0x90) ||
                        (prev1 == 0xCC && prev2 == 0x90) ||
                        (prev1 == 0x90 && prev2 == 0xCC));
        if (!at_entry) continue;

        /* E9 rel32 JMP at entry = classic inline hook */
        if (byte == 0xE9) return 1;

        /* EB rel8 short JMP at entry = short inline/hotpatch hook */
        if (byte == 0xEB) return 1;

        /* FF 25 jmp [rip+disp32] at entry = IAT-style hook thunk */
        if (byte == 0xFF && text[i + 1] == 0x25) return 1;

        /* FF E0/E1..E7 jmp reg at entry = register trampoline hook */
        if (byte == 0xFF && (text[i + 1] & 0xF8) == 0xE0) return 1;

        /* 48 B8 imm64; FF E0 = absolute 64-bit jump hook */
        if (byte == 0x48 && text[i + 1] == 0xB8 &&
            text[i + 10] == 0xFF && text[i + 11] == 0xE0) return 1;

        /* 68 imm32; C3 = push-ret 32-bit trampoline (x86 / WoW64) */
        if (byte == 0x68 && text[i + 5] == 0xC3) return 1;
    }

    return 0;
}

/* Compute integrity checksum of .text section */
uint32_t integrity_compute(HMODULE hmod) {
    uint8_t* text = NULL;
    uint32_t size = 0;
    
    if (!get_text_section(hmod, &text, &size)) return 0;
    if (has_hook_patterns(text, size)) return 0;  /* Abort if hooks detected */
    
    return crc32_compute(text, size);
}

/* Verify integrity at runtime */
int integrity_verify(HMODULE hmod, uint32_t expected_crc) {
    if (!expected_crc) return 1;  /* Skip if no baseline */
    
    uint32_t current = integrity_compute(hmod);
    if (current == 0) return 0;  /* Computation failed or hooks detected */
    
    return current == expected_crc;
}

/* Scan for detectable anti-analysis patterns */
int has_anti_debug_hooks(HMODULE hmod) {
    uint8_t* text = NULL;
    uint32_t size = 0;
    
    if (!get_text_section(hmod, &text, &size)) return 0;
    return has_hook_patterns(text, size);
}
