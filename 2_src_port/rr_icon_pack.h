/* rr_icon_pack.h - game sprite icons for the ESP.
 *
 * The shipped sprites are extracted from the game's own UI atlases
 * (carspriteatlas, weaponsspriteatlas, fullspriteatlas) into
 * <home>\icons\*.png. `icon_pack_draw` picks the best sprite for an entity
 * name and falls back to the vector glyph in rr_icons.c when no file matches,
 * so a machine without the pack looks exactly like before.
 */
#ifndef RR_ICON_PACK_H
#define RR_ICON_PACK_H

#include "gpu.h"
#include "rr_icons.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Global switch. Off for the render tests: their digests and goldens describe
 * the vector build, which must not depend on files on disk. */
void icon_pack_enable(int on);

/* Returns 1 when a sprite was drawn at (cx, cy) with half-height `size`;
 * 0 means "nothing matched, draw the vector glyph instead". */
int icon_pack_draw(const char* entity, ICON_KIND kind, float cx, float cy,
                   float size, RGBA color);

/* Number of sprites found on this machine (0 = pack missing). */
int icon_pack_count(void);

#ifdef __cplusplus
}
#endif

#endif /* RR_ICON_PACK_H */
