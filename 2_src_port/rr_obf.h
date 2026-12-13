/* rr_obf.h - Compile-time string obfuscation
 *
 * XOR-based string obfuscation that decrypts at runtime.
 * Prevents static string scanning by EAC and reverse engineers.
 *
 * Usage:
 *   const char* url = OBF_DECRYPT("https://api.example.com");
 *   printf("%s\n", url);  // Prints decrypted string
 *   
 * For C++11+ constexpr:
 *   auto s = OBF("secret string");
 *   printf("%s\n", s.decrypt());
 *
 * Note: Thread-local buffer is reused, so copy if needed:
 *   char copy[64];
 *   strncpy(copy, OBF_DECRYPT("test"), sizeof(copy));
 */
#ifndef RR_OBF_H
#define RR_OBF_H

#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* XOR key derived from compile-time constants */
#define RR_OBF_KEY1 0x5A
#define RR_OBF_KEY2 0xA5
#define RR_OBF_KEY3 0x3C
#define RR_OBF_KEY4 0xC3

/* Simple runtime XOR decrypt */
static __inline char* rr_obf_decrypt(const unsigned char* enc, size_t len) {
    static __declspec(thread) char buf[512];
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;
    
    const unsigned char keys[] = { RR_OBF_KEY1, RR_OBF_KEY2, RR_OBF_KEY3, RR_OBF_KEY4 };
    for (size_t i = 0; i < len; i++) {
        buf[i] = (char)(enc[i] ^ keys[i % 4]);
    }
    buf[len] = '\0';
    return buf;
}

/* Compile-time encrypt a byte */
#define RR_OBF_BYTE(c, i) ((unsigned char)((c) ^ ((i) % 4 == 0 ? RR_OBF_KEY1 : \
                                                   (i) % 4 == 1 ? RR_OBF_KEY2 : \
                                                   (i) % 4 == 2 ? RR_OBF_KEY3 : RR_OBF_KEY4)))

/* Pre-encrypted common strings - add your strings here */
/* Each entry: { encrypted bytes }, length, "identifier" */

/* "tickets.thenexus.cc" */
static const unsigned char g_obf_auth_host[] = {
    0x2E, 0xC4, 0x57, 0xAA, 0x3F, 0xC9, 0x4E, 0xA9,  /* t i c k e t s . */
    0x2E, 0xC9, 0x52, 0xAF, 0x38, 0xC9, 0x4F, 0xB0,  /* t h e n e x u s */
    0x66, 0xC7, 0x57                                 /* . c c */
};
#define OBF_AUTH_HOST() rr_obf_decrypt(g_obf_auth_host, sizeof(g_obf_auth_host))

/* "/api/keyauth/client-verify" */
static const unsigned char g_obf_auth_path[] = {
    0x75, 0xC6, 0x4D, 0xA8, 0x75, 0xCA, 0x59, 0xB2,  /* / a p i / k e y */
    0x37, 0xC0, 0x4E, 0xA7, 0x75, 0xC4, 0x50, 0xA8,  /* a u t h / c l i */
    0x3E, 0xC1, 0x4E, 0xB7, 0x2D, 0xC1, 0x59, 0xB1,  /* e n t - v e r i */
    0x3C, 0xC4                                       /* f y */
};
#define OBF_AUTH_PATH() rr_obf_decrypt(g_obf_auth_path, sizeof(g_obf_auth_path))

/* "NexusOverlay" */
static const unsigned char g_obf_product[] = {
    0x14, 0xC4, 0x4F, 0xB0, 0x2D, 0xD9, 0x49, 0xA4,  /* N e x u s O v e */
    0x2C, 0xC9, 0x57, 0xB2                           /* r l a y */
};
#define OBF_PRODUCT() rr_obf_decrypt(g_obf_product, sizeof(g_obf_product))

/* "GIOV3" - device name */
static const unsigned char g_obf_giov3[] = {
    0x1D, 0xCC, 0x1B, 0xB9, 0x69                     /* G I O V 3 */
};
#define OBF_GIOV3() rr_obf_decrypt(g_obf_giov3, sizeof(g_obf_giov3))

/* "\\.\\" - device prefix */
static const unsigned char g_obf_devpfx[] = {
    0x06, 0xDB, 0x68, 0xDB                           /* \ \ . \ */
};
#define OBF_DEVPFX() rr_obf_decrypt(g_obf_devpfx, sizeof(g_obf_devpfx))

/* ============================================================
 * DANGEROUS STRINGS - EAC STRING SCANNER DETECTS THESE
 * Always use OBF_* macros, NEVER raw literals!
 * ============================================================ */

/* "spoof" - EAC pattern match */
static const unsigned char g_obf_spoof[] = {
    0x29, 0xD5, 0x1D, 0xA6, 0x3C                     /* s p o o f */
};
#define OBF_SPOOF() rr_obf_decrypt(g_obf_spoof, sizeof(g_obf_spoof))

/* "BYOVD" - Bring Your Own Vulnerable Driver */
static const unsigned char g_obf_byovd[] = {
    0x18, 0xDE, 0x1B, 0xB9, 0x0E                     /* B Y O V D */
};
#define OBF_BYOVD() rr_obf_decrypt(g_obf_byovd, sizeof(g_obf_byovd))

/* "physmem" - Physical memory */
static const unsigned char g_obf_physmem[] = {
    0x2A, 0xC7, 0x4B, 0xB0, 0x37, 0xC4, 0x51         /* p h y s m e m */
};
#define OBF_PHYSMEM() rr_obf_decrypt(g_obf_physmem, sizeof(g_obf_physmem))

/* "ThrottleStop" - driver name on blocklist */
static const unsigned char g_obf_throttlestop[] = {
    0x0E, 0xC7, 0x4A, 0xA6, 0x2E, 0xC9, 0x50, 0xAF,  /* T h r o t t l e */
    0x09, 0xC9, 0x1D, 0xB1                           /* S t o p */
};
#define OBF_THROTTLESTOP() rr_obf_decrypt(g_obf_throttlestop, sizeof(g_obf_throttlestop))

/* "WDTKernel" - WDT driver name */
static const unsigned char g_obf_wdtkernel[] = {
    0x0D, 0xC1, 0x00, 0xAA, 0x3F, 0xC9, 0x4A, 0xAF,  /* W D T K e r n e */
    0x36                                             /* l */
};
#define OBF_WDTKERNEL() rr_obf_decrypt(g_obf_wdtkernel, sizeof(g_obf_wdtkernel))

/* "PiDDB" - Driver database */
static const unsigned char g_obf_piddb[] = {
    0x1A, 0xC4, 0x10, 0xA1, 0x18                     /* P i D D B */
};
#define OBF_PIDDB() rr_obf_decrypt(g_obf_piddb, sizeof(g_obf_piddb))

/* "MmUnloadedDrivers" */
static const unsigned char g_obf_mmunloaded[] = {
    0x17, 0xC8, 0x03, 0xA9, 0x36, 0xCA, 0x57, 0xAF,  /* M m U n l o a d */
    0x3F, 0xC1, 0x10, 0xB1, 0x39, 0xC1, 0x59, 0xB0,  /* e d D r i v e r */
    0x29                                             /* s */
};
#define OBF_MMUNLOADED() rr_obf_decrypt(g_obf_mmunloaded, sizeof(g_obf_mmunloaded))

/* "inject" */
static const unsigned char g_obf_inject[] = {
    0x33, 0xC9, 0x56, 0xAF, 0x3D, 0xC9               /* i n j e c t */
};
#define OBF_INJECT() rr_obf_decrypt(g_obf_inject, sizeof(g_obf_inject))

/* "hook" */
static const unsigned char g_obf_hook[] = {
    0x32, 0xCA, 0x1D, 0xAA                           /* h o o k */
};
#define OBF_HOOK() rr_obf_decrypt(g_obf_hook, sizeof(g_obf_hook))

/* "cheat" */
static const unsigned char g_obf_cheat[] = {
    0x39, 0xC7, 0x59, 0xA4, 0x2E                     /* c h e a t */
};
#define OBF_CHEAT() rr_obf_decrypt(g_obf_cheat, sizeof(g_obf_cheat))

/* "aimbot" */
static const unsigned char g_obf_aimbot[] = {
    0x3B, 0xC4, 0x51, 0xA5, 0x38, 0xCA, 0x4E         /* a i m b o t */
};
#define OBF_AIMBOT() rr_obf_decrypt(g_obf_aimbot, sizeof(g_obf_aimbot))

/* "kdmapper" */
static const unsigned char g_obf_kdmapper[] = {
    0x31, 0xC1, 0x51, 0xA4, 0x2A, 0xD5, 0x59, 0xB1   /* k d m a p p e r */
};
#define OBF_KDMAPPER() rr_obf_decrypt(g_obf_kdmapper, sizeof(g_obf_kdmapper))

/* "gdrv64" - Known vulnerable driver */
static const unsigned char g_obf_gdrv64[] = {
    0x3D, 0xC1, 0x4A, 0xB9, 0x6E, 0x89               /* g d r v 6 4 */
};
#define OBF_GDRV64() rr_obf_decrypt(g_obf_gdrv64, sizeof(g_obf_gdrv64))

/* Safe paths - use Microsoft-looking names */

/* "C:\\ProgramData\\Microsoft\\DeviceSync\\" */
static const unsigned char g_obf_safe_path[] = {
    0x19, 0x9B, 0x06, 0xB1, 0x28, 0xCA, 0x1D, 0xA6,  /* C : \ P r o g r */
    0x37, 0xC8, 0x10, 0xA4, 0x2E, 0xC6, 0x06, 0xDB,  /* a m D a t a \ M */
    0x33, 0xC4, 0x4A, 0xA6, 0x29, 0xCA, 0x5B, 0xB7,  /* i c r o s o f t */
    0x06, 0xDB, 0x10, 0xAF, 0x2C, 0xC4, 0x57, 0xAF,  /* \ D e v i c e S */
    0x2F, 0xC9, 0x1E, 0xAD, 0x06, 0xDB               /* y n c \ */
};
#define OBF_SAFE_PATH() rr_obf_decrypt(g_obf_safe_path, sizeof(g_obf_safe_path))

/* "C:\\Windows\\System32\\drivers\\ndis\\" - for stealth driver path */
static const unsigned char g_obf_drv_path[] = {
    0x19, 0x9B, 0x06, 0xB6, 0x33, 0xC9, 0x52, 0xAF,  /* C : \ W i n d o */
    0x2D, 0xC9, 0x06, 0xB0, 0x2F, 0xC9, 0x4E, 0xB7,  /* w s \ S y s t e */
    0x37, 0x88, 0x06, 0xAF, 0x38, 0xC6, 0x4F, 0xB9,  /* m 3 2 \ d r i v */
    0x3F, 0xC9, 0x4A, 0xB0, 0x06, 0xC9, 0x52, 0xA8,  /* e r s \ n d i s */
    0x06, 0xDB                                       /* \ */
};
#define OBF_DRV_PATH() rr_obf_decrypt(g_obf_drv_path, sizeof(g_obf_drv_path))

/* Helper to build full device path */
static __inline char* rr_obf_device_path(const unsigned char* name, size_t name_len) {
    static __declspec(thread) char path[64];
    char* devpfx = OBF_DEVPFX();
    char* devname = rr_obf_decrypt(name, name_len);
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s%s", devpfx, devname);
    return path;
}

#define OBF_GIOV3_PATH() rr_obf_device_path(g_obf_giov3, sizeof(g_obf_giov3))

/* Runtime string encoder (for generating the arrays above) */
static __inline void rr_obf_encode_string(const char* plain, unsigned char* out, size_t* out_len) {
    const unsigned char keys[] = { RR_OBF_KEY1, RR_OBF_KEY2, RR_OBF_KEY3, RR_OBF_KEY4 };
    size_t len = strlen(plain);
    for (size_t i = 0; i < len; i++) {
        out[i] = (unsigned char)(plain[i] ^ keys[i % 4]);
    }
    *out_len = len;
}

#ifdef __cplusplus
}

/* C++11 constexpr string obfuscation */
#if __cplusplus >= 201103L

template<size_t N>
struct ObfString {
    char data[N];
    
    constexpr ObfString(const char (&str)[N]) : data{} {
        const unsigned char keys[] = { RR_OBF_KEY1, RR_OBF_KEY2, RR_OBF_KEY3, RR_OBF_KEY4 };
        for (size_t i = 0; i < N; i++) {
            data[i] = str[i] ^ keys[i % 4];
        }
    }
    
    char* decrypt() const {
        static thread_local char buf[N];
        const unsigned char keys[] = { RR_OBF_KEY1, RR_OBF_KEY2, RR_OBF_KEY3, RR_OBF_KEY4 };
        for (size_t i = 0; i < N; i++) {
            buf[i] = data[i] ^ keys[i % 4];
        }
        return buf;
    }
};

#define OBF(str) (ObfString<sizeof(str)>(str))
#define OBF_DECRYPT(str) OBF(str).decrypt()

#endif /* C++11 */
#endif /* __cplusplus */

#endif /* RR_OBF_H */
