/* rr_icons.c - vector category glyphs.
 *
 * Shapes are authored in a normalised box: x right, y down, roughly [-1, 1].
 * `s` scales them to the screen. Vehicles are drawn from above, nose to the
 * right, which is how a top-down map reads; items are drawn as flat glyphs.
 */
#include <string.h>
#include <ctype.h>
#include "rr_icons.h"
#include "nx_str.h"

/* Fills `out` with the lower-cased name, truncated. Name matching is
 * case-insensitive because the game is inconsistent about it. */
static void lower_copy(char* out, size_t cap, const char* in) {
    size_t i = 0;
    if (!cap) return;
    if (in) for (; in[i] && i + 1 < cap; ++i) out[i] = (char)tolower((unsigned char)in[i]);
    out[i] = '\0';
}

static int has(const char* hay, const char* needle) { return strstr(hay, needle) != NULL; }

ICON_KIND icon_vehicle(const char* name) {
    char n[96];
    lower_copy(n, sizeof n, name);
    if (has(n, "heli") || has(n, "chopper") || has(n, "rotor")) return ICON_HELI;
    if (has(n, "police") || has(n, "cop") || has(n, "sheriff") || has(n, "patrol") ||
        has(n, "swat")) return ICON_POLICE;
    if (has(n, "boat") || has(n, "dinghy") || has(n, "yacht") || has(n, "ship") ||
        has(n, "ferry")) return ICON_BOAT;
    if (has(n, "bike") || has(n, "motorcycle") || has(n, "scooter") || has(n, "quad"))
        return ICON_BIKE;
    if (has(n, "truck") || has(n, "lorry") || has(n, "semi") || has(n, "hauler") ||
        has(n, "tanker") || has(n, "van-truck") || has(n, "garbage") ||
        has(n, "dump") || has(n, "flatbed")) return ICON_TRUCK;
    if (has(n, "pickup") || has(n, "ute")) return ICON_PICKUP;
    if (has(n, "armored") || has(n, "armoured") || has(n, "apc") || has(n, "tank") ||
        has(n, "swat") || has(n, "btr")) return ICON_ARMORED;
    if (has(n, "van") || has(n, "suv") || has(n, "wagon") || has(n, "jeep") ||
        has(n, "bus") || has(n, "minibus") || has(n, "longhorn") ||
        has(n, "burrito") || has(n, "rumpo") || has(n, nx_join2("bo","xville")) ||
        has(n, "ambulance")) return ICON_SUV;
    if (has(n, "sport") || has(n, "coupe") || has(n, "super") || has(n, "race") ||
        has(n, "gtr") || has(n, "gt3")) return ICON_SPORT;
    return ICON_SEDAN;
}

ICON_KIND icon_loot(const char* name, int kind) {
    char n[96];
    lower_copy(n, sizeof n, name);
    if (has(n, "atm")) return ICON_ATM;
    if (has(n, "garage")) return ICON_GARAGE;
    if (has(n, "workbench") || has(n, "bench")) return ICON_WORKBENCH;
    if (has(n, "grow") || has(n, "plant") || has(n, "weed") || has(n, "farm"))
        return ICON_GROWTABLE;
    if (has(n, "crypto") || has(n, "miner") || has(n, "rig") || has(n, "computer"))
        return ICON_CRYPTO;
    if (has(n, "alarm") || has(n, "siren")) return ICON_ALARM;
    if (has(n, nx_join2("cam","era")) || has(n, "cctv")) return ICON_CAMERA;
    if (has(n, "body") || has(n, "corpse")) return ICON_BODY;
    if (has(n, "keycard") || has(n, "key card") || has(n, "card")) return ICON_KEYCARD;
    if (has(n, "jewel") || has(n, "diamond") || has(n, "gold") || has(n, "ring") ||
        has(n, "necklace") || has(n, "watch")) return ICON_JEWEL;
    if (has(n, "ammo") || has(n, "bullet") || has(n, "rounds") || has(n, "magazine"))
        return ICON_AMMO;
    if (has(n, "rifle") || has(n, "pistol") || has(n, "smg") || has(n, "shotgun") ||
        has(n, "sniper") || has(n, "gun") || has(n, "ak47") || has(n, "m4"))
        return ICON_WEAPON;
    if (has(n, "bat") || has(n, "knife") || has(n, "axe") || has(n, "machete") ||
        has(n, "melee")) return ICON_MELEE;
    if (has(n, "armor") || has(n, "armour") || has(n, "vest") || has(n, "plate") ||
        has(n, "helmet")) return ICON_ARMOR;
    if (has(n, "med") || has(n, "bandage") || has(n, "syringe") || has(n, "heal"))
        return ICON_MEDICAL;
    if (has(n, "cash") || has(n, "money") || has(n, "dollar") || has(n, "wallet"))
        return ICON_MONEY;
    if (has(n, "crate") || has(n, nx_join2("b","ox")) || has(n, "case") || has(n, "bag") ||
        has(n, "backpack")) return ICON_CRATE;
    if (has(n, "door") || kind == 4) return ICON_DOOR;
    if (has(n, "container") || has(n, "storage") || has(n, "locker") || kind == 3)
        return ICON_CONTAINER;
    if (kind == 5 || kind == 6) return ICON_CRATE;
    return ICON_GENERIC;
}

ICON_KIND icon_weapon(const char* name) {
    char low[40];
    lower_copy(low, sizeof low, name ? name : "");
    if (!low[0]) return ICON_W_PISTOL;
    if (has(low, "knife") || has(low, "machete") || has(low, "bat") ||
        has(low, "axe") || has(low, "crowbar") || has(low, "melee")) return ICON_W_MELEE;
    if (has(low, "rpg") || has(low, "launcher") || has(low, "grenade") ||
        has(low, "c4") || has(low, "explosive")) return ICON_W_LAUNCHER;
    if (has(low, "shotgun") || has(low, "pump") || has(low, "sawn")) return ICON_W_SHOTGUN;
    if (has(low, "sniper") || has(low, "awp") || has(low, "kar98") ||
        has(low, "scope") || has(low, "hunting")) return ICON_W_SNIPER;
    if (has(low, "smg") || has(low, "mp5") || has(low, "uzi") ||
        has(low, "vector") || has(low, "p90")) return ICON_W_SMG;
    if (has(low, "rifle") || has(low, "ak") || has(low, "m4") ||
        has(low, "ar15") || has(low, "carbine") || has(low, "scar")) return ICON_W_RIFLE;
    return ICON_W_PISTOL;
}

const char* icon_name(ICON_KIND k) {
    static const char* const names[ICON_COUNT] = {
        "generic", "sedan", "suv", "pickup", "truck", "sport", "bike", "heli", "boat",
        "armored", "police", "weapon", "melee", "armor", "medical", "money", "crate", "keycard",
        "jewel", "ammo", "container", "door", "atm", "garage", "workbench", "growtable",
        "crypto", "alarm", "cam", "body"
    };
    return (k >= 0 && k < ICON_COUNT) ? names[k] : "generic";
}

/* Normalised polyline. `count` is the number of points (x,y pairs). */
static void poly(const float* n, int count, float cx, float cy, float sx, float sy,
                 RGBA c, float w) {
    float buf[64];
    if (count > 32) count = 32;
    for (int i = 0; i < count; ++i) {
        buf[i * 2] = cx + n[i * 2] * sx;
        buf[i * 2 + 1] = cy + n[i * 2 + 1] * sy;
    }
    r_polyline(buf, count, c, w);
}

/* Closed outline: repeats the first point so the stroke meets itself. */
static void loop(const float* n, int count, float cx, float cy, float sx, float sy,
                 RGBA c, float w) {
    float buf[66];
    if (count > 32) count = 32;
    for (int i = 0; i < count; ++i) {
        buf[i * 2] = cx + n[i * 2] * sx;
        buf[i * 2 + 1] = cy + n[i * 2 + 1] * sy;
    }
    buf[count * 2] = buf[0];
    buf[count * 2 + 1] = buf[1];
    r_polyline(buf, count + 1, c, w);
}

/* Tyres: short bars along the body edge. Round dots sat outside the hull and
 * read as antennae at icon size. */
static void wheels(float cx, float cy, float sx, float edge_y, float w, RGBA c) {
    float tw = sx * 0.20f, th = edge_y * 0.40f;
    float x = sx * 0.52f, y = edge_y * 1.02f;
    r_fill(cx - x - tw * 0.5f, cy - y - th * 0.5f, tw, th, c);
    r_fill(cx + x - tw * 0.5f, cy - y - th * 0.5f, tw, th, c);
    r_fill(cx - x - tw * 0.5f, cy + y - th * 0.5f, tw, th, c);
    r_fill(cx + x - tw * 0.5f, cy + y - th * 0.5f, tw, th, c);
}

void icon_draw(ICON_KIND k, float cx, float cy, float s, RGBA c, float w) {
    if (s < 2.0f) return;

    switch (k) {
    /* ---- vehicles, top-down ---- */
    case ICON_POLICE:
    case ICON_SEDAN:
    case ICON_SPORT: {
        int sport = (k == ICON_SPORT);
        float half = sport ? 0.46f : 0.56f;
        float body[] = { -0.99f, 0.42f, -0.80f, half, 0.66f, half, 0.96f, sport ? 0.30f : 0.40f,
                         0.96f, sport ? -0.30f : -0.40f, 0.66f, -half, -0.80f, -half, -0.99f, -0.42f };
        loop(body, 8, cx, cy, s, s * 0.74f, c, w);
        /* cabin: windscreen, roof, rear glass */
        float cabin[] = { -0.24f, half * 0.56f, 0.26f, half * 0.56f,
                          0.42f, half * 0.22f, 0.42f, -half * 0.22f,
                          0.26f, -half * 0.56f, -0.24f, -half * 0.56f };
        poly(cabin, 6, cx, cy, s, s * 0.74f, c, w * 0.8f);
        wheels(cx, cy, s, half * s * 0.74f, w, c);
        if (k == ICON_POLICE) {
            float lw = s * 0.34f, lh = s * 0.12f;
            r_fill(cx - lw * 0.5f, cy - lh * 0.5f, lw, lh, c);
        }
        break;
    }
    case ICON_SUV: {
        float body[] = { -0.97f, 0.62f, -0.74f, 0.80f, 0.74f, 0.78f, 0.97f, 0.50f,
                         0.97f, -0.50f, 0.74f, -0.78f, -0.74f, -0.80f, -0.97f, -0.62f };
        loop(body, 8, cx, cy, s, s * 0.72f, c, w);
        float cabin[] = { -0.32f, 0.46f, 0.44f, 0.44f, 0.60f, 0.24f, 0.60f, -0.24f,
                          0.44f, -0.44f, -0.32f, -0.46f };
        poly(cabin, 6, cx, cy, s, s * 0.72f, c, w * 0.8f);
        wheels(cx, cy, s, 0.80f * s * 0.72f, w, c);
        break;
    }
    case ICON_PICKUP: {
        float body[] = { -0.99f, 0.58f, -0.99f, -0.58f, 0.26f, -0.58f, 0.32f, -0.76f,
                         0.82f, -0.76f, 0.99f, -0.44f, 0.99f, 0.44f, 0.82f, 0.76f,
                         0.32f, 0.76f, 0.26f, 0.58f };
        loop(body, 10, cx, cy, s, s * 0.60f, c, w);
        /* cab glass at the front, open bed at the back */
        float cab[] = { 0.32f, 0.34f, 0.66f, 0.34f, 0.66f, -0.34f, 0.32f, -0.34f };
        poly(cab, 4, cx, cy, s, s * 0.60f, c, w * 0.7f);
        float bed[] = { -0.86f, 0.42f, -0.10f, 0.42f, -0.10f, -0.42f, -0.86f, -0.42f };
        loop(bed, 4, cx, cy, s, s * 0.60f, c, w * 0.7f);
        wheels(cx, cy, s, 0.58f * s * 0.60f, w, c);
        break;
    }
    case ICON_TRUCK: {
        float trailer[] = { -0.99f, 0.66f, -0.99f, -0.66f, 0.04f, -0.66f, 0.04f, 0.66f };
        loop(trailer, 4, cx, cy, s, s * 0.58f, c, w);
        float cab[] = { 0.12f, 0.62f, 0.12f, -0.62f, 0.84f, -0.62f, 0.99f, -0.28f,
                        0.99f, 0.28f, 0.84f, 0.62f };
        loop(cab, 6, cx, cy, s, s * 0.58f, c, w);
        float screen[] = { 0.66f, 0.44f, 0.66f, -0.44f };
        poly(screen, 2, cx, cy, s, s * 0.58f, c, w * 0.7f);
        float tw = s * 0.19f, th = s * 0.20f;
        for (int i = 0; i < 2; ++i) {
            float x = cx + (i ? s * 0.40f : -s * 0.40f);
            r_fill(x - tw * 0.5f, cy - s * 0.66f, tw, th, c);
            r_fill(x - tw * 0.5f, cy + s * 0.66f - th, tw, th, c);
        }
        r_fill(cx - s * 0.78f - tw * 0.5f, cy - s * 0.66f, tw, th, c);
        r_fill(cx - s * 0.78f - tw * 0.5f, cy + s * 0.66f - th, tw, th, c);
        break;
    }
    case ICON_ARMORED: {
        float body[] = { -0.96f, 0.66f, -0.80f, 0.84f, 0.80f, 0.84f, 0.96f, 0.66f,
                         0.96f, -0.66f, 0.80f, -0.84f, -0.80f, -0.84f, -0.96f, -0.66f };
        loop(body, 8, cx, cy, s, s * 0.64f, c, w);
        r_ellipse(cx + s * 0.10f, cy, s * 0.30f, s * 0.30f, c, w * 0.85f);
        wheels(cx, cy, s, 0.84f * s * 0.64f, w, c);
        break;
    }
    case ICON_BIKE: {
        r_ellipse(cx - s * 0.62f, cy, s * 0.30f, s * 0.30f, c, w);
        r_ellipse(cx + s * 0.62f, cy, s * 0.30f, s * 0.30f, c, w);
        float frame[] = { -0.62f, 0.0f, -0.18f, 0.0f, 0.34f, 0.0f, 0.62f, 0.0f };
        poly(frame, 4, cx, cy, s, s, c, w * 0.9f);
        float seat[] = { -0.30f, 0.0f, -0.10f, -0.42f, 0.24f, -0.42f };
        poly(seat, 3, cx, cy, s, s, c, w * 0.8f);
        break;
    }
    case ICON_HELI: {
        r_ellipse(cx, cy, s * 0.86f, s * 0.30f, c, w * 0.7f);   /* rotor disc */
        float body[] = { -0.44f, 0.34f, 0.22f, 0.34f, 0.40f, 0.16f, 0.40f, -0.16f,
                         0.22f, -0.34f, -0.44f, -0.34f };
        loop(body, 6, cx, cy, s, s * 0.90f, c, w);
        float boom[] = { 0.40f, 0.0f, 0.94f, 0.0f };
        poly(boom, 2, cx, cy, s * 0.80f, s, c, w * 0.9f);
        float tail[] = { 0.94f, 0.22f, 0.94f, -0.22f };
        poly(tail, 2, cx, cy, s * 0.80f, s, c, w * 0.9f);
        float skid[] = { -0.34f, 0.62f, 0.24f, 0.62f };
        poly(skid, 2, cx, cy, s, s * 0.90f, c, w * 0.7f);
        break;
    }
    case ICON_BOAT: {
        float hull[] = { -0.90f, 0.46f, 0.52f, 0.46f, 0.98f, 0.0f, 0.52f, -0.46f,
                         -0.90f, -0.46f, -0.74f, 0.0f };
        loop(hull, 6, cx, cy, s, s * 0.70f, c, w);
        float deck[] = { -0.40f, 0.30f, 0.20f, 0.30f, 0.36f, 0.0f, -0.40f, 0.0f };
        poly(deck, 4, cx, cy, s, s * 0.70f, c, w * 0.75f);
        break;
    }

    /* ---- carryables and loot ---- */
    case ICON_WEAPON: {
        float rifle[] = { -0.95f, 0.12f, 0.80f, 0.12f };
        poly(rifle, 2, cx, cy, s, s, c, w * 1.15f);
        float stock[] = { -0.95f, 0.12f, -0.72f, 0.36f, -0.56f, 0.12f };
        poly(stock, 3, cx, cy, s, s, c, w * 0.9f);
        float mag[] = { 0.06f, 0.12f, 0.20f, 0.62f };
        poly(mag, 2, cx, cy, s, s, c, w * 0.9f);
        float grip[] = { -0.20f, 0.12f, -0.30f, 0.50f };
        poly(grip, 2, cx, cy, s, s, c, w * 0.9f);
        float barrel[] = { 0.80f, 0.12f, 0.96f, 0.12f };
        poly(barrel, 2, cx, cy, s, s, c, w * 1.3f);
        break;
    }
    case ICON_MELEE: {
        float bat[] = { -0.52f, 0.78f, 0.96f, -0.42f };
        poly(bat, 2, cx, cy, s, s, c, w * 2.2f);
        float head[] = { 0.62f, -0.28f, 0.96f, -0.42f, 0.74f, -0.10f };
        poly(head, 3, cx, cy, s, s, c, w * 1.3f);
        r_fill_ellipse(cx - s * 0.58f, cy + s * 0.84f, s * 0.13f, s * 0.13f, c);
        break;
    }
    case ICON_ARMOR: {
        float shield[] = { -0.74f, -0.80f, 0.74f, -0.80f, 0.74f, 0.02f, 0.0f, 0.88f,
                           -0.74f, 0.02f };
        loop(shield, 5, cx, cy, s, s, c, w);
        float strap[] = { -0.32f, -0.30f, 0.32f, -0.30f };
        poly(strap, 2, cx, cy, s, s, c, w * 0.8f);
        break;
    }
    case ICON_MEDICAL: {
        float box[] = { -0.80f, -0.62f, 0.80f, -0.62f, 0.80f, 0.62f, -0.80f, 0.62f };
        loop(box, 4, cx, cy, s, s, c, w);
        float v[] = { 0.0f, -0.36f, 0.0f, 0.36f };
        float h[] = { -0.34f, 0.0f, 0.34f, 0.0f };
        poly(v, 2, cx, cy, s, s, c, w * 1.1f);
        poly(h, 2, cx, cy, s, s, c, w * 1.1f);
        break;
    }
    case ICON_MONEY: {
        float back[] = { -0.86f, -0.24f, 0.86f, -0.24f, 0.86f, 0.44f, -0.86f, 0.44f };
        poly(back, 4, cx, cy, s, s, c, w * 0.7f);
        float note[] = { -0.92f, -0.60f, 0.92f, -0.60f, 0.92f, 0.12f, -0.92f, 0.12f };
        loop(note, 4, cx, cy, s, s, c, w);
        r_fill_ellipse(cx, cy - s * 0.24f, s * 0.20f, s * 0.20f, c);
        break;
    }
    case ICON_CRATE: {
        float box[] = { -0.80f, -0.80f, 0.80f, -0.80f, 0.80f, 0.80f, -0.80f, 0.80f };
        loop(box, 4, cx, cy, s, s, c, w);
        float d1[] = { -0.80f, -0.80f, 0.80f, 0.80f };
        float d2[] = { 0.80f, -0.80f, -0.80f, 0.80f };
        poly(d1, 2, cx, cy, s, s, c, w * 0.7f);
        poly(d2, 2, cx, cy, s, s, c, w * 0.7f);
        break;
    }
    case ICON_KEYCARD: {
        float card[] = { -0.80f, -0.56f, 0.80f, -0.56f, 0.80f, 0.56f, -0.80f, 0.56f };
        loop(card, 4, cx, cy, s, s, c, w);
        float stripe[] = { -0.80f, -0.16f, 0.80f, -0.16f };
        poly(stripe, 2, cx, cy, s, s, c, w * 1.2f);
        r_fill_ellipse(cx + s * 0.44f, cy + s * 0.30f, s * 0.14f, s * 0.14f, c);
        break;
    }
    case ICON_JEWEL: {
        float gem[] = { -0.72f, -0.24f, -0.36f, -0.72f, 0.36f, -0.72f, 0.72f, -0.24f,
                        0.0f, 0.84f };
        loop(gem, 5, cx, cy, s, s, c, w);
        float cut[] = { -0.72f, -0.24f, 0.72f, -0.24f };
        poly(cut, 2, cx, cy, s, s, c, w * 0.7f);
        break;
    }
    case ICON_AMMO: {
        float bullet[] = { -0.24f, 0.86f, -0.24f, -0.40f, 0.0f, -0.86f, 0.24f, -0.40f,
                           0.24f, 0.86f };
        loop(bullet, 5, cx, cy, s, s, c, w);
        float base[] = { -0.24f, 0.52f, 0.24f, 0.52f };
        poly(base, 2, cx, cy, s, s, c, w * 0.8f);
        break;
    }

    /* ---- world fixtures ---- */
    case ICON_W_PISTOL: {
        float body[] = { -0.70f, 0.0f, 0.62f, 0.0f };
        poly(body, 2, cx, cy, s, s * 0.55f, c, w * 1.2f);
        float grip[] = { 0.10f, 0.0f, 0.30f, 0.52f };
        poly(grip, 2, cx, cy, s, s * 0.55f, c, w);
        float guard[] = { -0.04f, 0.18f, 0.24f, 0.18f };
        poly(guard, 2, cx, cy, s, s * 0.55f, c, w * 0.8f);
        break;
    }
    case ICON_W_RIFLE: {
        float body[] = { -0.98f, 0.0f, 0.86f, 0.0f };
        poly(body, 2, cx, cy, s, s * 0.42f, c, w * 1.1f);
        float stock[] = { -0.98f, 0.0f, -0.70f, 0.34f, -0.52f, 0.0f };
        poly(stock, 3, cx, cy, s, s * 0.42f, c, w * 0.9f);
        float mag[] = { 0.02f, 0.0f, 0.18f, 0.50f };
        poly(mag, 2, cx, cy, s, s * 0.42f, c, w);
        float grip[] = { -0.30f, 0.0f, -0.40f, 0.38f };
        poly(grip, 2, cx, cy, s, s * 0.42f, c, w);
        break;
    }
    case ICON_W_SHOTGUN: {
        float barrel[] = { -0.96f, -0.08f, 0.90f, -0.08f };
        poly(barrel, 2, cx, cy, s, s * 0.38f, c, w * 1.2f);
        float tube[] = { -0.60f, 0.16f, 0.74f, 0.16f };
        poly(tube, 2, cx, cy, s, s * 0.38f, c, w * 0.8f);
        float stock[] = { -0.96f, 0.0f, -0.66f, 0.36f, -0.50f, 0.0f };
        poly(stock, 3, cx, cy, s, s * 0.38f, c, w * 0.9f);
        break;
    }
    case ICON_W_SNIPER: {
        float barrel[] = { -0.98f, 0.0f, 0.96f, 0.0f };
        poly(barrel, 2, cx, cy, s, s * 0.32f, c, w);
        float stock[] = { -0.98f, 0.0f, -0.64f, 0.40f, -0.44f, 0.0f };
        poly(stock, 3, cx, cy, s, s * 0.32f, c, w * 0.9f);
        r_ellipse(cx - 0.08f * s, cy - 0.30f * s, s * 0.26f, s * 0.16f, c, w);
        float bipod[] = { 0.52f, 0.0f, 0.62f, 0.38f, 0.86f, 0.38f };
        poly(bipod, 3, cx, cy, s, s * 0.32f, c, w * 0.8f);
        break;
    }
    case ICON_W_SMG: {
        float body[] = { -0.72f, 0.0f, 0.64f, 0.0f };
        poly(body, 2, cx, cy, s, s * 0.48f, c, w * 1.1f);
        float stock[] = { -0.72f, 0.0f, -0.92f, 0.28f };
        poly(stock, 2, cx, cy, s, s * 0.48f, c, w * 0.9f);
        float mag[] = { 0.12f, 0.0f, 0.28f, 0.58f };
        poly(mag, 2, cx, cy, s, s * 0.48f, c, w);
        break;
    }
    case ICON_W_MELEE: {
        float blade[] = { -0.94f, -0.18f, 0.66f, 0.12f };
        poly(blade, 2, cx, cy, s, s * 0.60f, c, w * 1.1f);
        float edge[] = { -0.94f, -0.18f, 0.12f, -0.34f, 0.66f, 0.12f };
        poly(edge, 3, cx, cy, s, s * 0.60f, c, w * 0.8f);
        float guard[] = { 0.34f, -0.22f, 0.34f, 0.42f };
        poly(guard, 2, cx, cy, s, s * 0.60f, c, w * 0.9f);
        float grip[] = { 0.34f, 0.10f, 0.86f, 0.10f };
        poly(grip, 2, cx, cy, s, s * 0.60f, c, w * 1.2f);
        break;
    }
    case ICON_W_LAUNCHER: {
        float tube[] = { -0.92f, -0.16f, 0.86f, -0.16f, 0.86f, 0.20f, -0.92f, 0.20f };
        loop(tube, 4, cx, cy, s, s * 0.44f, c, w);
        float cone[] = { 0.86f, 0.02f, 0.34f, 0.36f, 0.34f, -0.32f };
        poly(cone, 3, cx, cy, s, s * 0.44f, c, w * 0.9f);
        break;
    }
    case ICON_CONTAINER: {
        float box[] = { -0.90f, -0.50f, 0.90f, -0.50f, 0.90f, 0.62f, -0.90f, 0.62f };
        loop(box, 4, cx, cy, s, s, c, w);
        float lid[] = { -0.90f, -0.20f, 0.90f, -0.20f };
        poly(lid, 2, cx, cy, s, s, c, w * 1.1f);
        float rib1[] = { -0.44f, -0.20f, -0.44f, 0.62f };
        float rib2[] = { 0.44f, -0.20f, 0.44f, 0.62f };
        poly(rib1, 2, cx, cy, s, s, c, w * 0.6f);
        poly(rib2, 2, cx, cy, s, s, c, w * 0.6f);
        break;
    }
    case ICON_DOOR: {
        float d[] = { -0.56f, -0.86f, 0.56f, -0.86f, 0.56f, 0.86f, -0.56f, 0.86f };
        loop(d, 4, cx, cy, s, s, c, w);
        r_fill_ellipse(cx + s * 0.30f, cy, s * 0.11f, s * 0.11f, c);
        break;
    }
    case ICON_ATM: {
        float b[] = { -0.72f, -0.86f, 0.72f, -0.86f, 0.72f, 0.86f, -0.72f, 0.86f };
        loop(b, 4, cx, cy, s, s, c, w);
        float slot[] = { -0.36f, -0.34f, 0.36f, -0.34f };
        poly(slot, 2, cx, cy, s, s, c, w * 1.3f);
        float keypad[] = { -0.28f, 0.16f, 0.28f, 0.16f };
        poly(keypad, 2, cx, cy, s, s, c, w * 0.8f);
        break;
    }
    case ICON_GARAGE: {
        float roof[] = { -0.86f, -0.30f, 0.0f, -0.86f, 0.86f, -0.30f };
        poly(roof, 3, cx, cy, s, s, c, w);
        float bay[] = { -0.62f, -0.30f, -0.62f, 0.86f, 0.62f, 0.86f, 0.62f, -0.30f };
        poly(bay, 4, cx, cy, s, s, c, w);
        float slat1[] = { -0.62f, 0.12f, 0.62f, 0.12f };
        float slat2[] = { -0.62f, 0.50f, 0.62f, 0.50f };
        poly(slat1, 2, cx, cy, s, s, c, w * 0.6f);
        poly(slat2, 2, cx, cy, s, s, c, w * 0.6f);
        break;
    }
    case ICON_WORKBENCH: {
        float top[] = { -0.86f, -0.20f, 0.86f, -0.20f, 0.86f, 0.10f, -0.86f, 0.10f };
        loop(top, 4, cx, cy, s, s, c, w);
        float l1[] = { -0.70f, 0.10f, -0.70f, 0.86f };
        float l2[] = { 0.70f, 0.10f, 0.70f, 0.86f };
        poly(l1, 2, cx, cy, s, s, c, w * 0.9f);
        poly(l2, 2, cx, cy, s, s, c, w * 0.9f);
        break;
    }
    case ICON_GROWTABLE: {
        float tray[] = { -0.86f, 0.10f, 0.86f, 0.10f, 0.72f, 0.72f, -0.72f, 0.72f };
        loop(tray, 4, cx, cy, s, s, c, w);
        float stem[] = { 0.0f, 0.10f, 0.0f, -0.50f };
        poly(stem, 2, cx, cy, s, s, c, w);
        float leafR[] = { 0.0f, -0.30f, 0.46f, -0.62f };
        float leafL[] = { 0.0f, -0.30f, -0.46f, -0.62f };
        poly(leafR, 2, cx, cy, s, s, c, w * 0.85f);
        poly(leafL, 2, cx, cy, s, s, c, w * 0.85f);
        break;
    }
    case ICON_CRYPTO: {
        float screen[] = { -0.84f, -0.70f, 0.84f, -0.70f, 0.84f, 0.28f, -0.84f, 0.28f };
        loop(screen, 4, cx, cy, s, s, c, w);
        float stand[] = { 0.0f, 0.28f, 0.0f, 0.62f };
        float base[] = { -0.36f, 0.62f, 0.36f, 0.62f };
        poly(stand, 2, cx, cy, s, s, c, w * 0.9f);
        poly(base, 2, cx, cy, s, s, c, w * 0.9f);
        float bar[] = { 0.0f, -0.48f, 0.0f, -0.06f };
        poly(bar, 2, cx, cy, s, s, c, w * 1.1f);
        break;
    }
    case ICON_ALARM: {
        float bell[] = { -0.56f, 0.44f, -0.56f, -0.10f, -0.30f, -0.56f, 0.0f, -0.68f,
                         0.30f, -0.56f, 0.56f, -0.10f, 0.56f, 0.44f };
        poly(bell, 7, cx, cy, s, s, c, w);
        float lip[] = { -0.70f, 0.44f, 0.70f, 0.44f };
        poly(lip, 2, cx, cy, s, s, c, w);
        r_fill_ellipse(cx, cy + s * 0.66f, s * 0.14f, s * 0.14f, c);
        break;
    }
    case ICON_CAMERA: {
        float body[] = { -0.80f, -0.20f, 0.20f, -0.20f, 0.20f, 0.44f, -0.80f, 0.44f };
        loop(body, 4, cx, cy, s, s, c, w);
        float lens[] = { 0.20f, -0.06f, 0.60f, 0.12f, 0.60f, 0.34f, 0.20f, 0.52f };
        poly(lens, 4, cx, cy, s, s, c, w);
        float mount[] = { -0.50f, 0.44f, -0.50f, 0.80f };
        poly(mount, 2, cx, cy, s, s, c, w * 0.8f);
        break;
    }
    case ICON_BODY: {
        r_ellipse(cx, cy, s * 0.62f, s * 0.90f, c, w);
        float zip[] = { 0.0f, -0.80f, 0.0f, 0.80f };
        poly(zip, 2, cx, cy, s, s, c, w * 0.7f);
        r_fill_ellipse(cx, cy - s * 0.80f, s * 0.13f, s * 0.13f, c);
        break;
    }

    case ICON_GENERIC:
    default:
        r_ellipse(cx, cy, s * 0.52f, s * 0.52f, c, w);
        break;
    }
}
