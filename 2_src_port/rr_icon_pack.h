/* rr_icon_pack.h - game sprite icons for the ESP.
 *
 * The shipped sprites are extracted from the game's own UI atlases into
 * <home>\icons\*.png. A generated icons.index names one preferred livery per
 * model and maps the entity names the game writes to that sprite. The runtime
 * keeps one decoded D2D bitmap per sprite, retries after a device reset, and
 * falls back to the vector glyph in rr_icons.c when no sprite matches.
 */
#ifndef RR_ICON_PACK_H
#define RR_ICON_PACK_H

#include "gpu.h"
#include "rr_icons.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int    entries;      /* manifest entries */
    int    decodes;      /* successful WIC decodes this process */
    int    hits;         /* resolved cache hits */
    int    misses;       /* unresolved lookups */
    size_t bytes;        /* decoded RGBA estimate */
} ICON_PACK_METRICS;

/* Global switch. Off for the render tests: their digests and goldens describe
 * the vector build, which must not depend on files on disk. */
void icon_pack_enable(int on);

/* Returns 1 when a sprite was drawn at (cx, cy) with half-height `size`;
 * 0 means "nothing matched, draw the vector glyph instead". */
int icon_pack_draw(const char* entity, ICON_KIND kind, float cx, float cy,
                   float size, RGBA color);

/* Image access for composed cards. Returns the decoded bitmap and its native
 * size; NULL means the caller should use the vector glyph. The pointer is
 * owned by the pack cache and must not be released by the caller. */
void* icon_pack_image(const char* entity, ICON_KIND kind, float* w, float* h);

/* Number of sprites found on this machine (0 = pack missing). */
int icon_pack_count(void);

/* Drop every decoded bitmap and rescan the index. Called after an update and
 * on shutdown so no D2D bitmap outlives its device. */
void icon_pack_reload(void);
void icon_pack_shutdown(void);

/* Test/portable override. NULL restores <home>\icons. */
int  icon_pack_set_dir(const char* dir);

void icon_pack_metrics(ICON_PACK_METRICS* out);

#ifdef __cplusplus
}
#endif

#endif /* RR_ICON_PACK_H */
