/* pack_payload.c - build step for the self-contained loader.
 *
 * Encrypts each payload with RC4 keyed by (build key || 8-byte nonce) and
 * writes "<nonce><ciphertext>". The loader reverses it. This is obfuscation,
 * not cryptography: it keeps the payload bytes and their strings out of the
 * executable, which is what signature matching looks at.
 *
 * Usage: pack_payload.exe <input> <output>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>

static const unsigned char kKey[16] = {
    0x4e, 0x58, 0x2d, 0x52, 0x52, 0x2d, 0x31, 0x39,
    0x64, 0x33, 0x66, 0x61, 0x37, 0x63, 0x30, 0x35
};

static void rc4(const unsigned char* k, size_t klen, unsigned char* d, size_t n) {
    unsigned char s[256];
    for (int i = 0; i < 256; ++i) s[i] = (unsigned char)i;
    unsigned j = 0;
    for (int i = 0; i < 256; ++i) {
        j = (unsigned)(j + s[i] + k[i % klen]) & 0xFF;
        unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
    }
    unsigned i = 0;
    j = 0;
    for (size_t p = 0; p < n; ++p) {
        i = (i + 1) & 0xFF;
        j = (j + s[i]) & 0xFF;
        unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
        d[p] ^= s[(s[i] + s[j]) & 0xFF];
    }
}

/* CRC-32 (IEEE). Stored inside the encrypted blob so a patched payload cannot
 * simply carry a matching trailer.
 */
static unsigned crc32(const unsigned char* d, size_t n) {
    unsigned c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (unsigned)(-(int)(c & 1)));
    }
    return c ^ 0xFFFFFFFFu;
}

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <input> <output>\n", argv[0]);
        return 2;
    }
    FILE* in = fopen(argv[1], "rb");
    if (!in) {
        fprintf(stderr, "pack: cannot read %s\n", argv[1]);
        return 1;
    }
    fseek(in, 0, SEEK_END);
    long size = ftell(in);
    fseek(in, 0, SEEK_SET);
    if (size <= 0) {
        fprintf(stderr, "pack: %s is empty\n", argv[1]);
        fclose(in);
        return 1;
    }
    unsigned char* buf = (unsigned char*)malloc((size_t)size);
    if (!buf || fread(buf, 1, (size_t)size, in) != (size_t)size) {
        fprintf(stderr, "pack: read failed for %s\n", argv[1]);
        fclose(in);
        free(buf);
        return 1;
    }
    fclose(in);

    /* Append the checksum to the plaintext before encrypting. */
    {
        unsigned char* grown = (unsigned char*)realloc(buf, (size_t)size + 4);
        if (!grown) { fclose(in); free(buf); return 1; }
        buf = grown;
        unsigned c = crc32(buf, (size_t)size);
        buf[size]     = (unsigned char)(c & 0xFF);
        buf[size + 1] = (unsigned char)((c >> 8) & 0xFF);
        buf[size + 2] = (unsigned char)((c >> 16) & 0xFF);
        buf[size + 3] = (unsigned char)((c >> 24) & 0xFF);
        size += 4;
    }

    unsigned char nonce[8];
    unsigned seed = (unsigned)time(NULL) ^ (unsigned)GetTickCount() ^ (unsigned)size;
    for (int i = 0; i < 8; ++i) {
        seed = seed * 1103515245u + 12345u;
        nonce[i] = (unsigned char)(seed >> 16);
    }
    unsigned char key[24];
    memcpy(key, kKey, 16);
    memcpy(key + 16, nonce, 8);
    rc4(key, sizeof key, buf, (size_t)size);

    FILE* out = fopen(argv[2], "wb");
    if (!out) {
        fprintf(stderr, "pack: cannot write %s\n", argv[2]);
        free(buf);
        return 1;
    }
    fwrite(nonce, 1, 8, out);
    fwrite(buf, 1, (size_t)size, out);
    fclose(out);
    free(buf);
    printf("packed %s (%ld bytes) -> %s\n", argv[1], size, argv[2]);
    return 0;
}
