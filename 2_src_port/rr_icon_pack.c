/* rr_icon_pack.c - game sprite icons for the ESP. See rr_icon_pack.h.
 *
 * Sprites are extracted from the game's addressable bundles by
 * tools/extract_icons.py and installed as <home>\icons\<sprite>.png. Names are
 * matched to entities by normalising both sides to lowercase alphanumerics:
 * the game writes "longhornwildpolice01" in world data and the atlas calls the
 * same sprite "longhorn_wild_4", so a literal compare never hits.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "rr_icon_pack.h"
#include "nx_str.h"
#include "rr_paths.h"

#define PACK_MAX 1024

typedef struct {
    char  file[80];     /* sprite name without extension */
    char  key[80];      /* normalised, trailing variant digits stripped */
    void* bmp;          /* decoded lazily */
    int   tried;
} PackEntry;

static PackEntry g_pack[PACK_MAX];
static int  g_pack_count;
static int  g_enabled = 1;
static int  g_scanned;
static char g_dir[MAX_PATH];

static void normalise(const char* in, char* out, size_t cap) {
    size_t j = 0;
    if (!cap) return;
    for (size_t i = 0; in && in[i] && j + 1 < cap; ++i) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c)) out[j++] = (char)tolower(c);
    }
    out[j] = '\0';
}

/* "longhorn_wild_4" -> "longhornwild": the numeric suffix names a livery, not
 * a model, and the world name carries its own two-digit index. */
static void key_of(const char* name, char* out, size_t cap) {
    char n[96];
    normalise(name, n, sizeof n);
    if (strncmp(n, "car", 3) == 0) memmove(n, n + 3, strlen(n + 3) + 1);
    else if (strncmp(n, "weapon", 6) == 0) memmove(n, n + 6, strlen(n + 6) + 1);
    size_t len = strlen(n);
    while (len && isdigit((unsigned char)n[len - 1])) n[--len] = '\0';
    snprintf(out, cap, "%s", n);
}

static void scan(void) {
    if (g_scanned) return;
    g_scanned = 1;
    char home[MAX_PATH];
    if (!rr_home_dir(home, sizeof home)) return;
    _snprintf_s(g_dir, sizeof g_dir, _TRUNCATE, "%s\\icons", home);
    char pattern[MAX_PATH];
    _snprintf_s(pattern, sizeof pattern, _TRUNCATE, "%s\\*.png", g_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (g_pack_count >= PACK_MAX) break;
        char* dot = strrchr(fd.cFileName, '.');
        size_t len = dot ? (size_t)(dot - fd.cFileName) : strlen(fd.cFileName);
        if (len >= sizeof g_pack[0].file) continue;
        PackEntry* e = &g_pack[g_pack_count];
        memcpy(e->file, fd.cFileName, len);
        e->file[len] = 0;
        key_of(e->file, e->key, sizeof e->key);
        e->bmp = NULL;
        e->tried = 0;
        g_pack_count++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

void icon_pack_enable(int on) { g_enabled = on; }

int icon_pack_count(void) {
    scan();
    return g_pack_count;
}

static void* bitmap(PackEntry* e) {
    if (!e->tried) {
        char narrow[MAX_PATH + 128];
        wchar_t path[MAX_PATH + 128];
        snprintf(narrow, sizeof narrow, "%s\\%s.png", g_dir, e->file);
        MultiByteToWideChar(CP_ACP, 0, narrow, -1, path, MAX_PATH + 128);
        e->bmp = r_image_load(path);
        e->tried = 1;
    }
    return e->bmp;
}

/* Category fallback for rows whose name carries no model: the atlas has these
 * UI icons even when the entity is called "Cash" or "Medkit". */
static const char* category_file(ICON_KIND k) {
    switch (k) {
    /* Any vehicle whose model name has no sprite still reads as a car. */
    case ICON_SEDAN: case ICON_SUV: case ICON_PICKUP: case ICON_TRUCK:
    case ICON_SPORT: case ICON_BIKE: case ICON_HELI: case ICON_BOAT:
    case ICON_ARMORED: case ICON_POLICE:
        return "ui_Car";
    case ICON_MONEY:     return "ui_LootMoney";
    case ICON_MEDICAL:   return "ui_Syringe";
    case ICON_ARMOR:     return "ui_ArmorPlate";
    case ICON_ATM:       return "ui_ATM";
    case ICON_WEAPON:    return "ui_Equip_Weapon";
    case ICON_CRATE:     return "ui_ManyCargo";
    case ICON_CONTAINER: return nx_join2("ui_PoliceEquipmentB","ox");
    default:             return NULL;
    }
}

static PackEntry* find_file(const char* name) {
    if (!name) return NULL;
    for (int i = 0; i < g_pack_count; ++i)
        if (!_stricmp(g_pack[i].file, name)) return &g_pack[i];
    return NULL;
}

int icon_pack_draw(const char* entity, ICON_KIND kind, float cx, float cy,
                   float size, RGBA color) {
    if (!g_enabled || size < 2.0f) return 0;
    scan();
    if (!g_pack_count) return 0;

    char want[96];
    normalise(entity, want, sizeof want);

    PackEntry* best = NULL;
    size_t best_len = 0;
    if (want[0]) {
        for (int i = 0; i < g_pack_count; ++i) {
            const char* key = g_pack[i].key;
            size_t len = strlen(key);
            /* Longest match wins so "longhornwildpolice01" does not fall to
             * the shorter "longhorn" family. */
            if (len >= 3 && len > best_len && strstr(want, key)) {
                best = &g_pack[i];
                best_len = len;
            }
        }
    }
    if (!best) {
        const char* f = category_file(kind);
        if (!f) return 0;
        best = find_file(f);
        if (!best) return 0;
    }
    void* bmp = bitmap(best);
    if (!bmp) return 0;
    float bw = 0.0f, bh = 0.0f;
    r_image_size(bmp, &bw, &bh);
    if (bw <= 0.0f || bh <= 0.0f) return 0;
    float h = size * 2.0f;
    float w = h * (bw / bh);
    if (w > h * 2.2f) w = h * 2.2f;
    float a = ((color >> 24) & 0xFF) / 255.0f;
    if (a <= 0.0f) a = 1.0f;
    r_image_draw(bmp, cx - w * 0.5f, cy - h * 0.5f, w, h, a);
    return 1;
}
