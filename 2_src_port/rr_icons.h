/* rr_icons.h - category glyphs for the ESP overlay.
 *
 * Every marker used to be one of three car shapes or a dot. These are vector
 * silhouettes keyed off the entity name: a pickup reads as a pickup, a
 * container as a container. Nothing is bitmapped, so the cost is a handful of
 * line segments per marker at any zoom level.
 */
#ifndef RR_ICONS_H
#define RR_ICONS_H

#include "gpu.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ICON_GENERIC = 0,
    /* vehicles */
    ICON_SEDAN, ICON_SUV, ICON_PICKUP, ICON_TRUCK, ICON_SPORT,
    ICON_BIKE, ICON_HELI, ICON_BOAT, ICON_ARMORED, ICON_POLICE,
    /* carryables and loot */
    ICON_WEAPON, ICON_MELEE, ICON_ARMOR, ICON_MEDICAL, ICON_MONEY,
    ICON_CRATE, ICON_KEYCARD, ICON_JEWEL, ICON_AMMO,
    ICON_W_PISTOL, ICON_W_RIFLE, ICON_W_SHOTGUN, ICON_W_SNIPER,
    ICON_W_SMG, ICON_W_MELEE, ICON_W_LAUNCHER,
    /* world fixtures */
    ICON_CONTAINER, ICON_DOOR, ICON_ATM, ICON_GARAGE, ICON_WORKBENCH,
    ICON_GROWTABLE, ICON_CRYPTO, ICON_ALARM, ICON_CAMERA, ICON_BODY,
    ICON_COUNT
} ICON_KIND;

/* Vehicle silhouette from the entity name; ICON_GENERIC when the name gives
 * nothing away. */
ICON_KIND icon_vehicle(const char* name);

/* Item or fixture glyph. `kind` is RR_PLAYER.is_loot (3 container, 4 door,
 * 5 dropped, 6 vehicle loot). */
ICON_KIND icon_loot(const char* name, int kind);

/* Held-weapon glyph from the replicated WeaponDescription name. */
ICON_KIND icon_weapon(const char* name);

/* Draws `k` centred at (cx, cy) inside a box roughly 2*s wide, as a stroke
 * outline. `stroke` is the pen width in pixels. */
void icon_draw(ICON_KIND k, float cx, float cy, float s, RGBA c, float stroke);

const char* icon_name(ICON_KIND k);

#ifdef __cplusplus
}
#endif

#endif /* RR_ICONS_H */
