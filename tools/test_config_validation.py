"""Exercise DPAPI v2 and legacy v1 storage bounds, migration, and corruption rejection."""
from pathlib import Path
import subprocess
import tempfile

repository = Path(__file__).resolve().parent.parent
source = repository / '2_src_port/rr_config_crypt.c'
harness = r'''
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "@@SOURCE@@"

static int save_bytes(const char* name, const void* data, size_t size) {
    FILE* f = NULL;
    if (fopen_s(&f, name, "wb")) return 0;
    int ok = (size == 0) || (fwrite(data, 1, size, f) == size);
    return fclose(f) == 0 && ok;
}

static size_t load_bytes(const char* name, unsigned char* buf, size_t cap) {
    FILE* f = NULL;
    if (fopen_s(&f, name, "rb")) return 0;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

static int check(int ok, const char* name) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    return !ok;
}

static int write_legacy_v1(const char* json, const char* filename) {
    size_t len = strlen(json);
    uint8_t key[32], iv[CONFIG_V1_NONCE_LEN], mac[CONFIG_TAG_LEN];
    uint8_t ct[256];
    if (len > sizeof(ct) || !derive_key_v1(key)) return 0;
    if (BCryptGenRandom(NULL, iv, sizeof(iv), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return 0;
    uint32_t crc = crc32_poly((const uint8_t*)json, len);
    if (!encrypt_payload((const uint8_t*)json, len, key, iv, sizeof(iv), NULL, 0, ct, mac)) return 0;
    FILE* f = NULL;
    if (fopen_s(&f, filename, "wb")) return 0;
    uint8_t ver = CONFIG_VERSION_V1;
    int ok = fwrite(&ver, 1, 1, f) == 1 &&
             fwrite(iv, 1, sizeof(iv), f) == sizeof(iv) &&
             fwrite(ct, 1, len, f) == len &&
             fwrite(mac, 1, sizeof(mac), f) == sizeof(mac) &&
             fwrite(&crc, 1, CONFIG_CRC_LEN, f) == CONFIG_CRC_LEN;
    return fclose(f) == 0 && ok;
}

int main(void) {
    const char* json = "{\"label\":\"\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7\"}";
    size_t length = strlen(json);
    if (!config_encrypt_to_file(json, "valid.cfg")) return 2;
    if (!config_encrypt_to_file(json, "valid2.cfg")) return 2;

    unsigned char raw[4608], raw2[4608];
    size_t size = load_bytes("valid.cfg", raw, sizeof(raw));
    size_t size2 = load_bytes("valid2.cfg", raw2, sizeof(raw2));
    if (size < 36 || size >= sizeof(raw) - 1) return 2;

    size_t wlen = (size_t)raw[1] | ((size_t)raw[2] << 8);
    int failures = 0;

    failures += check(raw[0] == CONFIG_VERSION_V2 &&
                      wlen >= 1 && wlen <= CONFIG_V2_MAX_WRAPPED_KEY &&
                      size == 3 + wlen + CONFIG_V2_NONCE_LEN + length + CONFIG_TAG_LEN + CONFIG_CRC_LEN,
                      "v2_dpapi_wire_format_and_length");

    failures += check(size != size2 || memcmp(raw, raw2, size) != 0,
                      "v2_nondeterministic_dpapi_wrapping_and_nonce");

    unsigned char output[128];
    memset(output, 0xA5, sizeof(output));
    int n = config_decrypt_from_file("valid.cfg", (char*)output, length);
    failures += check(n == (int)length && !memcmp(output, json, length) && output[length] == 0xA5,
                      "exact_capacity_UTF8_and_caller_terminator_contract");

    memset(output, 0xA5, sizeof(output));
    n = config_decrypt_from_file("valid.cfg", (char*)output, length - 1);
    int unchanged = 1;
    for (size_t i = 0; i < sizeof(output); ++i) unchanged &= output[i] == 0xA5;
    failures += check(n == 0 && unchanged, "undersized_output_rejected_before_writing");

    int rejected = 1;
    for (size_t cutoff = 0; cutoff < size; ++cutoff) {
        if (!save_bytes("invalid.cfg", raw, cutoff)) return 2;
        rejected &= config_decrypt_from_file("invalid.cfg", (char*)output, sizeof(output)) == 0;
    }
    failures += check(rejected, "every_truncated_v2_file_rejected");

    const size_t positions[] = {
        0,
        1,
        3,
        3 + wlen,
        3 + wlen + CONFIG_V2_NONCE_LEN,
        size - 20,
        size - 4
    };
    const char* labels[] = {
        "v2_wrong_version",
        "v2_changed_wlen",
        "v2_changed_wrapped_key",
        "v2_changed_nonce",
        "v2_changed_ciphertext",
        "v2_changed_tag",
        "v2_changed_CRC"
    };
    for (int i = 0; i < 7; ++i) {
        raw[positions[i]] ^= 0x40;
        if (!save_bytes("invalid.cfg", raw, size)) return 2;
        memset(output, 0xA5, sizeof(output));
        int dec = config_decrypt_from_file("invalid.cfg", (char*)output, sizeof(output));
        int untouched = 1;
        for (size_t k = 0; k < sizeof(output); ++k) untouched &= output[k] == 0xA5;
        failures += check(dec == 0 && untouched, labels[i]);
        raw[positions[i]] ^= 0x40;
    }

    raw[size] = 0x31;
    if (!save_bytes("invalid.cfg", raw, size + 1)) return 2;
    failures += check(config_decrypt_from_file("invalid.cfg", (char*)output, sizeof(output)) == 0,
                      "appended_data_rejected");

    failures += check(!config_decrypt_from_file(NULL, (char*)output, sizeof(output)) &&
                      !config_decrypt_from_file("valid.cfg", NULL, sizeof(output)) &&
                      !config_decrypt_from_file("valid.cfg", (char*)output, 0),
                      "invalid_arguments_rejected");

    /* Legacy v1 backwards-compatible read, tamper check, and v1->v2 upgrade. */
    if (!write_legacy_v1(json, "legacy_v1.cfg")) return 2;
    unsigned char v1raw[256];
    size_t v1size = load_bytes("legacy_v1.cfg", v1raw, sizeof(v1raw));
    memset(output, 0xA5, sizeof(output));
    int v1n = config_decrypt_from_file("legacy_v1.cfg", (char*)output, length);
    failures += check(v1size == length + 37 && v1n == (int)length &&
                      !memcmp(output, json, length) && output[length] == 0xA5,
                      "legacy_v1_compat_read");

    v1raw[17] ^= 0x40;
    if (!save_bytes("invalid.cfg", v1raw, v1size)) return 2;
    failures += check(config_decrypt_from_file("invalid.cfg", (char*)output, sizeof(output)) == 0,
                      "legacy_v1_tamper_rejected");

    int upgraded = config_encrypt_to_file(json, "legacy_v1.cfg") &&
                   load_bytes("legacy_v1.cfg", raw, sizeof(raw)) >= 36 &&
                   raw[0] == CONFIG_VERSION_V2 &&
                   config_decrypt_from_file("legacy_v1.cfg", (char*)output, length) == (int)length &&
                   !memcmp(output, json, length);
    failures += check(upgraded, "legacy_v1_migrates_to_v2_on_resave");

    /* Maximum payload boundary and oversized rejection. */
    char* large = (char*)malloc(65538);
    unsigned char* plain = (unsigned char*)malloc(65538);
    unsigned char* oversized = (unsigned char*)calloc(65620, 1);
    if (!large || !plain || !oversized) return 2;
    memset(large, 'A', 65536); large[0] = '"'; large[65535] = '"'; large[65536] = 0;
    memset(plain, 0xA5, 65538);
    int boundary = config_encrypt_to_file(large, "limit.cfg") &&
        config_decrypt_from_file("limit.cfg", (char*)plain, 65536) == 65536 &&
        !memcmp(plain, large, 65536) && plain[65536] == 0xA5;
    failures += check(boundary, "maximum_payload_round_trip_and_guard_byte");

    oversized[0] = CONFIG_VERSION_V1;
    if (!save_bytes("invalid.cfg", oversized, 65574)) return 2;
    failures += check(!config_decrypt_from_file("invalid.cfg", (char*)plain, 65537),
                      "oversized_v1_ciphertext_rejected");

    oversized[0] = CONFIG_VERSION_V2;
    oversized[1] = 1;
    oversized[2] = 0;
    if (!save_bytes("invalid.cfg", oversized, 65573)) return 2;
    failures += check(!config_decrypt_from_file("invalid.cfg", (char*)plain, 65537),
                      "oversized_v2_ciphertext_rejected");

    large[65536] = 'A'; large[65537] = 0;
    failures += check(!config_encrypt_to_file(large, "oversized.cfg"), "oversized_save_rejected");

    free(oversized); free(plain); free(large);
    printf("RESULT validation_failures=%d\n", failures);
    return failures ? 1 : 0;
}
'''.replace('@@SOURCE@@', source.as_posix())

with tempfile.TemporaryDirectory(prefix='nexus-config-validation-') as directory:
    directory = Path(directory)
    c = directory / 'validation.c'
    exe = directory / 'validation.exe'
    c.write_text(harness, encoding='utf-8')
    subprocess.run(['cl', '/nologo', '/W3', '/MT', '/std:c11', '/D_CRT_SECURE_NO_WARNINGS',
                    '/I', str(repository / '2_src_port'), str(c),
                    f'/Fo:{directory / "validation.obj"}', f'/Fe:{exe}', 'advapi32.lib'], check=True)
    raise SystemExit(subprocess.run([str(exe)], cwd=directory).returncode)
