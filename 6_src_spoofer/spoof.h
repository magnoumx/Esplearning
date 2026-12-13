#ifndef SPOOF_H
#define SPOOF_H

/*
 * spoof.h - Nexus HWID Spoofer
 *
 * Hookless where possible: patches cached data in device extensions and
 * physical-mapped firmware tables. Inline hooks only where no data-only
 * approach exists (SMBIOS query path).
 *
 * Spoofs:  disk serials, SMBIOS UUID/serials, NIC MAC, volume serial,
 *          GPU adapter ID, registry identifiers (MachineGuid etc.)
 *
 * Safety:  NEVER touches Windows SID, SAM hive, or SECURITY hive.
 *          NEVER modifies boot configuration or EFI variables destructively.
 *
 * Loading: manual-mapped via kdmapper/nxmap BEFORE the game/EAC starts.
 */

#ifdef _KERNEL_MODE
#include <ntddk.h>
#else
#include <windows.h>
#endif

/* ---- seed-based deterministic value generation ---- */

/* FNV-1a 64-bit: deterministic hash from seed + tag string.
 * Same seed+tag always produces the same value. */
static __forceinline unsigned __int64 spoof_hash(unsigned int seed, const char* tag) {
    unsigned __int64 h = 0xcbf29ce484222325ULL;
    unsigned int s = seed;
    /* Mix seed bytes */
    while (s) {
        h ^= (s & 0xFF);
        h *= 0x100000001b3ULL;
        s >>= 8;
    }
    /* Mix tag string */
    while (*tag) {
        h ^= (unsigned char)*tag++;
        h *= 0x100000001b3ULL;
    }
    return h;
}

/* Generate a fake serial string from seed+tag.
 * Writes up to `maxlen-1` alphanumeric chars + NUL. */
static __forceinline void spoof_serial(unsigned int seed, const char* tag,
                                        char* out, int maxlen) {
    static const char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    unsigned __int64 h = spoof_hash(seed, tag);
    int i;
    if (maxlen <= 0) return;
    for (i = 0; i < maxlen - 1; i++) {
        /* Re-hash every 8 chars to avoid repetition */
        if (i > 0 && (i % 8) == 0) {
            h = spoof_hash((unsigned int)(h & 0xFFFFFFFF), tag);
        }
        out[i] = alphabet[h % 35];
        h >>= 4;
        if (h == 0) h = spoof_hash(seed + i, tag);
    }
    out[i] = '\0';
}

/* Generate a fake UUID from seed. Format: XXXXXXXX-XXXX-4XXX-YXXX-XXXXXXXXXXXX */
static __forceinline void spoof_uuid(unsigned int seed, unsigned char uuid[16]) {
    unsigned __int64 h1 = spoof_hash(seed, "uuid_lo");
    unsigned __int64 h2 = spoof_hash(seed, "uuid_hi");
    int i;
    for (i = 0; i < 8; i++) {
        uuid[i]     = (unsigned char)(h1 >> (i * 8));
        uuid[8 + i] = (unsigned char)(h2 >> (i * 8));
    }
    /* Version 4 UUID markers */
    uuid[6] = (uuid[6] & 0x0F) | 0x40;  /* version 4 */
    uuid[8] = (uuid[8] & 0x3F) | 0x80;  /* variant 1 */
}

/* Generate a fake MAC from seed+tag. First byte has local bit set, multicast cleared. */
static __forceinline void spoof_mac(unsigned int seed, const char* tag,
                                     unsigned char mac[6]) {
    unsigned __int64 h = spoof_hash(seed, tag);
    int i;
    for (i = 0; i < 6; i++) {
        mac[i] = (unsigned char)(h >> (i * 8));
    }
    mac[0] = (mac[0] & 0xFE) | 0x02;  /* locally administered, unicast */
}

/* ---- IOCTL interface (spoofer driver <-> usermode) ---- */

#define SPOOF_DEVICE_TYPE  0x8A00UL
#define SPOOF_CTL(fn)      (unsigned long)((SPOOF_DEVICE_TYPE << 16) | (((unsigned long)(fn)) << 2))

/* Send seed to the driver. Input: SPOOF_CONFIG. */
#define SPOOF_IO_CONFIGURE  SPOOF_CTL(0x01)
/* Query spoof status. Output: SPOOF_STATUS. */
#define SPOOF_IO_STATUS     SPOOF_CTL(0x02)
/* Trigger cleanup and unload hooks. No I/O. */
#define SPOOF_IO_CLEANUP    SPOOF_CTL(0x03)

#pragma pack(push, 1)

typedef struct _SPOOF_CONFIG {
    unsigned int  seed;           /* 0 = generate random */
    unsigned int  flags;          /* bitmask: what to spoof */
    unsigned int  key;            /* session auth key */
    unsigned int  reserved;
} SPOOF_CONFIG;

/* Flags for SPOOF_CONFIG.flags */
#define SPOOF_FLAG_DISK     0x01
#define SPOOF_FLAG_SMBIOS   0x02
#define SPOOF_FLAG_NIC      0x04
#define SPOOF_FLAG_REGISTRY 0x08
#define SPOOF_FLAG_GPU      0x10
#define SPOOF_FLAG_VOLUME   0x20
#define SPOOF_FLAG_ALL      0x3F

typedef struct _SPOOF_STATUS {
    unsigned int  seed_active;
    unsigned int  disks_spoofed;
    unsigned int  smbios_spoofed;
    unsigned int  nics_spoofed;
    unsigned int  registry_spoofed;
    unsigned int  gpu_spoofed;
    unsigned int  hooks_active;
    unsigned int  errors;
} SPOOF_STATUS;

#pragma pack(pop)

/* ---- SMBIOS table types we patch ---- */

#define SMBIOS_TYPE_BIOS       0
#define SMBIOS_TYPE_SYSTEM     1
#define SMBIOS_TYPE_BASEBOARD  2
#define SMBIOS_TYPE_CHASSIS    3
#define SMBIOS_TYPE_END        127

/* Raw SMBIOS firmware table header returned by NtQuerySystemInformation */
typedef struct _RAW_SMBIOS_DATA {
    unsigned char  Used20CallingMethod;
    unsigned char  SMBIOSMajorVersion;
    unsigned char  SMBIOSMinorVersion;
    unsigned char  DmiRevision;
    unsigned long  Length;
    unsigned char  SMBIOSTableData[1];  /* variable */
} RAW_SMBIOS_DATA;

/* SMBIOS structure header */
typedef struct _SMBIOS_HEADER {
    unsigned char  Type;
    unsigned char  Length;
    unsigned short Handle;
} SMBIOS_HEADER;

#endif /* SPOOF_H */
