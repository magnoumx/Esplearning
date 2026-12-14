/* rr_icon_pack.c - manifest-driven sprite cache for the ESP.
 *
 * The old pack scanned every PNG on disk and picked the longest substring
 * match. FindFirstFile order decided which livery a model got, and a decode
 * failure was cached forever. This version reads icons.index (one row per
 * preferred livery), resolves names through a small cache, and keeps one D2D
 * bitmap per sprite with a GPU-generation guard.
 *
 * Runtime index (tab separated):
 *   category  id  file  w  h  aliases  sha256
 * `aliases` are lowercase alphanumeric names. The first is canonical.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "rr_icon_pack.h"
#include "nx_str.h"
#include "rr_paths.h"

#define PACK_MAX 1024
#define ALIAS_MAX 4
#define NAME_MAX 96
#define RESOLVE_CACHE 128

typedef struct {
    char     file[NAME_MAX];
    char     id[NAME_MAX];
    char     aliases[ALIAS_MAX][NAME_MAX];
    int      alias_count;
    char     category[8];
    int      w, h;
    void*    bmp;
    unsigned gen;
    unsigned failed_gen;
    int      failed;
    int      tried;
    uint64_t last_used;
} PackEntry;

typedef struct {
    char       name[NAME_MAX];
    PackEntry* entry;       /* NULL = negative cache */
} ResolveEntry;

static PackEntry  g_pack[PACK_MAX];
static int        g_pack_count;
static int        g_enabled = 1;
static int        g_scanned;
static char       g_dir[MAX_PATH];
static int        g_encrypted;
static char       g_override[MAX_PATH];
static unsigned   g_tick;
static ResolveEntry g_resolve[RESOLVE_CACHE];
static int        g_resolve_count;

static int        g_decodes;
static int        g_hits;
static int        g_misses;
static size_t     g_bytes;

static void normalise(const char* in, char* out, size_t cap) {
    size_t j = 0;
    if (!cap) return;
    for (size_t i = 0; in && in[i] && j + 1 < cap; ++i) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c)) out[j++] = (char)tolower(c);
    }
    out[j] = '\0';
}

static void key_of(const char* name, char* out, size_t cap) {
    char n[NAME_MAX];
    normalise(name, n, sizeof n);
    if (strncmp(n, "car", 3) == 0) memmove(n, n + 3, strlen(n + 3) + 1);
    else if (strncmp(n, "weapon", 6) == 0) memmove(n, n + 6, strlen(n + 6) + 1);
    size_t len = strlen(n);
    while (len && isdigit((unsigned char)n[len - 1])) n[--len] = '\0';
    _snprintf_s(out, cap, _TRUNCATE, "%s", n);
}

static int file_exists(const char* path) {
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

static char* trim(char* s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = 0;
    return s;
}

static int copy_alias(PackEntry* e, const char* value) {
    char key[NAME_MAX];
    normalise(value, key, sizeof key);
    if (!key[0] || e->alias_count >= ALIAS_MAX) return 0;
    for (int i = 0; i < e->alias_count; ++i)
        if (!strcmp(e->aliases[i], key)) return 0;
    _snprintf_s(e->aliases[e->alias_count], sizeof e->aliases[0], _TRUNCATE, "%s", key);
    ++e->alias_count;
    return 1;
}

static int parse_index(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || !line[0]) continue;
        char* p = line;
        char* fields[7] = { 0 };
        int n = 0;
        while (p && n < 7) {
            fields[n++] = p;
            char* tab = strchr(p, '\t');
            if (tab) { *tab = 0; p = tab + 1; }
            else p = NULL;
        }
        if (n < 7 || g_pack_count >= PACK_MAX) continue;
        PackEntry* e = &g_pack[g_pack_count];
        memset(e, 0, sizeof *e);
        _snprintf_s(e->category, sizeof e->category, _TRUNCATE, "%s", trim(fields[0]));
        _snprintf_s(e->id, sizeof e->id, _TRUNCATE, "%s", trim(fields[1]));
        _snprintf_s(e->file, sizeof e->file, _TRUNCATE, "%s", trim(fields[2]));
        e->w = atoi(trim(fields[3]));
        e->h = atoi(trim(fields[4]));
        char aliases[512];
        _snprintf_s(aliases, sizeof aliases, _TRUNCATE, "%s", trim(fields[5]));
        char* cursor = aliases;
        while (cursor && *cursor) {
            char* comma = strchr(cursor, ',');
            if (comma) *comma = 0;
            copy_alias(e, cursor);
            cursor = comma ? comma + 1 : NULL;
        }
        if (!e->alias_count) copy_alias(e, e->id);
        if (!e->file[0] || e->w <= 0 || e->h <= 0) continue;
        ++g_pack_count;
    }
    fclose(f);
    return g_pack_count > 0;
}

/* Fallback for a pack without an index: group by model key, prefer _1, then
 * the lowest numeric suffix. Deterministic, unlike the old first-file-wins. */
static void scan_directory(void) {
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
        char stem[NAME_MAX];
        memcpy(stem, fd.cFileName, len);
        stem[len] = 0;
        char key[NAME_MAX];
        key_of(stem, key, sizeof key);
        if (!key[0]) continue;
        int found = -1;
        for (int i = 0; i < g_pack_count; ++i) {
            if (!strcmp(g_pack[i].id, key)) { found = i; break; }
        }
        int prefer = (strstr(stem, "_1") != NULL) || (strstr(stem, "_01") != NULL);
        if (found >= 0 && !prefer) continue;
        if (found < 0) {
            found = g_pack_count++;
            memset(&g_pack[found], 0, sizeof g_pack[found]);
            _snprintf_s(g_pack[found].category, sizeof g_pack[found].category, _TRUNCATE,
                        "%s", strncmp(stem, "car", 3) == 0 ? "car" :
                                 strncmp(stem, "weapon", 6) == 0 ? "weapon" : "ui");
            _snprintf_s(g_pack[found].id, sizeof g_pack[found].id, _TRUNCATE, "%s", key);
        }
        PackEntry* e = &g_pack[found];
        _snprintf_s(e->file, sizeof e->file, _TRUNCATE, "%s", fd.cFileName);
        e->w = e->h = 0;
        e->alias_count = 0;
        copy_alias(e, stem);
        copy_alias(e, key);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void scan(void) {
    if (g_scanned) return;
    g_scanned = 1;
    g_pack_count = 0;
    g_resolve_count = 0;
    g_dir[0] = 0;
    g_encrypted = 0;

    if (g_override[0]) {
        _snprintf_s(g_dir, sizeof g_dir, _TRUNCATE, "%s", g_override);
    } else {
        const char* env = getenv("NX_ICON_DIR");
        if (env && *env) _snprintf_s(g_dir, sizeof g_dir, _TRUNCATE, "%s", env);
        else {
            char home[MAX_PATH];
            if (!rr_home_dir(home, sizeof home)) return;
            char current[MAX_PATH], line[512], sha[128] = "", dir[512] = "";
            _snprintf_s(current, sizeof current, _TRUNCATE, "%s\\assets\\icons\\current.txt", home);
            FILE* f = fopen(current, "r");
            if (f) {
                while (fgets(line, sizeof line, f)) {
                    char* eq = strchr(line, '=');
                    if (!eq) continue;
                    *eq++ = 0;
                    char* value = eq;
                    size_t n = strlen(value);
                    while (n && (value[n - 1] == '\r' || value[n - 1] == '\n')) value[--n] = 0;
                    if (!strcmp(line, "sha256")) _snprintf_s(sha, sizeof sha, _TRUNCATE, "%s", value);
                    else if (!strcmp(line, "dir")) _snprintf_s(dir, sizeof dir, _TRUNCATE, "%s", value);
                    else if (!strcmp(line, "enc")) g_encrypted = atoi(value) != 0;
                }
                fclose(f);
            }
            if (dir[0] && file_exists(dir)) {
                _snprintf_s(g_dir, sizeof g_dir, _TRUNCATE, "%s", dir);
            } else if (sha[0]) {
                _snprintf_s(g_dir, sizeof g_dir, _TRUNCATE, "%s\\assets\\icons\\%s", home, sha);
                if (!file_exists(g_dir)) _snprintf_s(g_dir, sizeof g_dir, _TRUNCATE, "%s\\icons", home);
            } else {
                _snprintf_s(g_dir, sizeof g_dir, _TRUNCATE, "%s\\icons", home);
            }
        }
    }

    if (!g_encrypted) {
        const char* enc = getenv("NX_ICON_ENC");
        if (enc && *enc == '1') g_encrypted = 1;
    }

    char index[MAX_PATH];
    _snprintf_s(index, sizeof index, _TRUNCATE, "%s\\icons.index", g_dir);
    if (!parse_index(index)) {
        _snprintf_s(index, sizeof index, _TRUNCATE, "%s\\..\\icons.index", g_dir);
        if (!parse_index(index)) scan_directory();
    }
}

static PackEntry* resolve(const char* entity, int* hit) {
    char want[NAME_MAX];
    normalise(entity, want, sizeof want);
    if (hit) *hit = 0;
    if (!want[0]) return NULL;

    for (int i = 0; i < g_resolve_count; ++i) {
        if (!strcmp(g_resolve[i].name, want)) {
            if (hit) *hit = 1;
            return g_resolve[i].entry;
        }
    }

    PackEntry* best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < g_pack_count; ++i) {
        PackEntry* e = &g_pack[i];
        for (int a = 0; a < e->alias_count; ++a) {
            const char* alias = e->aliases[a];
            size_t len = strlen(alias);
            if (len < 3) continue;
            if (!strcmp(alias, want)) { best = e; best_len = len; break; }
            if (len > best_len && strstr(want, alias)) { best = e; best_len = len; }
        }
        if (best && best_len == strlen(want)) break;
    }

    int slot = g_resolve_count;
    if (slot >= RESOLVE_CACHE) slot = RESOLVE_CACHE - 1;
    else ++g_resolve_count;
    _snprintf_s(g_resolve[slot].name, sizeof g_resolve[slot].name, _TRUNCATE, "%s", want);
    g_resolve[slot].entry = best;
    return best;
}

static PackEntry* find_id(const char* id) {
    if (!id) return NULL;
    for (int i = 0; i < g_pack_count; ++i) {
        if (!_stricmp(g_pack[i].id, id) || !_stricmp(g_pack[i].file, id)) return &g_pack[i];
    }
    return NULL;
}

static const char* category_file(ICON_KIND k) {
    switch (k) {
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
    case ICON_CONTAINER: return "ui_PoliceEquipmentBox";
    default:             return NULL;
    }
}

static void* load_encrypted_image(const char* path) {
    static const unsigned char key[16] = {
        0x4E,0x58,0x49,0x43,0x4F,0x4E,0x53,0x45,0x43,0x55,0x52,0x45,0x4B,0x45,0x59,0x31
    };
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n <= 0 || n > (24L << 20)) { fclose(f); return NULL; }
    rewind(f);
    unsigned char* buf = (unsigned char*)malloc((size_t)n);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(buf); return NULL; }
    for (long i = 0; i < n; ++i) buf[i] ^= key[i & 15];
    void* bmp = r_image_load_mem(buf, (size_t)n);
    free(buf);
    return bmp;
}

static void* bitmap(PackEntry* e) {
    if (!e) return NULL;
    unsigned gen = gpu_generation();
    if (e->bmp) {
        if (e->gen == gen) {
            e->last_used = ++g_tick;
            return e->bmp;
        }
        r_image_release(e->bmp);
        e->bmp = NULL;
        e->tried = 0;
    }
    if (e->failed && e->failed_gen == gen) return NULL;
    if (!gpu_ready()) return NULL;

    char path[MAX_PATH + NAME_MAX];
    wchar_t wide[MAX_PATH + NAME_MAX];
    _snprintf_s(path, sizeof path, _TRUNCATE, "%s\\%s", g_dir, e->file);
    MultiByteToWideChar(CP_ACP, 0, path, -1, wide, MAX_PATH + NAME_MAX);
    e->bmp = g_encrypted ? load_encrypted_image(path) : r_image_load(wide);
    e->tried = 1;
    e->gen = gen;
    if (!e->bmp) {
        e->failed = 1;
        e->failed_gen = gen;
        return NULL;
    }
    float w = 0.0f, h = 0.0f;
    r_image_size(e->bmp, &w, &h);
    if (w <= 0.0f || h <= 0.0f) {
        r_image_release(e->bmp);
        e->bmp = NULL;
        e->failed = 1;
        e->failed_gen = gen;
        return NULL;
    }
    e->w = (int)(w + 0.5f);
    e->h = (int)(h + 0.5f);
    e->last_used = ++g_tick;
    ++g_decodes;
    g_bytes += (size_t)e->w * (size_t)e->h * 4u;
    return e->bmp;
}

void icon_pack_enable(int on) { g_enabled = on ? 1 : 0; }

int icon_pack_count(void) {
    scan();
    return g_pack_count;
}

void* icon_pack_image(const char* entity, ICON_KIND kind, float* w, float* h) {
    if (w) *w = 0.0f;
    if (h) *h = 0.0f;
    if (!g_enabled) return NULL;
    scan();
    if (!g_pack_count) return NULL;

    int hit = 0;
    PackEntry* e = resolve(entity, &hit);
    if (hit) ++g_hits;
    if (!e) {
        const char* f = category_file(kind);
        e = find_id(f);
    }
    if (!e) {
        ++g_misses;
        return NULL;
    }
    void* bmp = bitmap(e);
    if (!bmp) {
        const char* f = category_file(kind);
        PackEntry* fallback = find_id(f);
        if (fallback && fallback != e) {
            e = fallback;
            bmp = bitmap(e);
        }
    }
    if (!bmp) { ++g_misses; return NULL; }
    if (w) *w = (float)e->w;
    if (h) *h = (float)e->h;
    return bmp;
}

int icon_pack_draw(const char* entity, ICON_KIND kind, float cx, float cy,
                   float size, RGBA color) {
    if (!g_enabled || size < 2.0f) return 0;
    float bw = 0.0f, bh = 0.0f;
    void* bmp = icon_pack_image(entity, kind, &bw, &bh);
    if (!bmp || bw <= 0.0f || bh <= 0.0f) return 0;
    float h = size * 2.0f;
    float w = h * (bw / bh);
    float a = ((color >> 24) & 0xFF) / 255.0f;
    if (a <= 0.0f) a = 1.0f;
    r_image_draw_ex(bmp, cx - w * 0.5f, cy - h * 0.5f, w, h, a, 0, 0);
    return 1;
}

void icon_pack_reload(void) {
    icon_pack_shutdown();
    g_scanned = 0;
    scan();
}

void icon_pack_shutdown(void) {
    for (int i = 0; i < g_pack_count; ++i) {
        if (g_pack[i].bmp) r_image_release(g_pack[i].bmp);
        g_pack[i].bmp = NULL;
        g_pack[i].tried = 0;
        g_pack[i].failed = 0;
        g_pack[i].failed_gen = 0;
    }
    g_pack_count = 0;
    g_resolve_count = 0;
    g_scanned = 0;
    g_decodes = g_hits = g_misses = 0;
    g_bytes = 0;
}

int icon_pack_set_dir(const char* dir) {
    if (!dir) { g_override[0] = 0; }
    else _snprintf_s(g_override, sizeof g_override, _TRUNCATE, "%s", dir);
    icon_pack_shutdown();
    scan();
    return g_pack_count;
}

void icon_pack_metrics(ICON_PACK_METRICS* out) {
    if (!out) return;
    out->entries = g_pack_count;
    out->decodes = g_decodes;
    out->hits = g_hits;
    out->misses = g_misses;
    out->bytes = g_bytes;
}
