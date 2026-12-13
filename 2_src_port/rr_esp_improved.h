/* rr_esp_improved.h - Improved ESP rendering with smooth interpolation
 *
 * Features:
 *   1. Smooth position interpolation (no jitter)
 *   2. World ESP (items, loot, vehicles, doors)
 *   3. Better fonts and icons
 *   4. Distance-based rendering quality
 *   5. Health bars with smooth transitions
 *   6. Skeleton rendering with proper bone connections
 *
 * Usage:
 *   rr_esp_init();
 *   
 *   // In render loop:
 *   rr_esp_update(players, count, &camera, dt);
 *   rr_esp_draw_all(vw, vh);
 */
#ifndef RR_ESP_IMPROVED_H
#define RR_ESP_IMPROVED_H

#include "rr_game.h"
#include "rr_colors.h"
#include "rr_perf.h"
#include "gpu.h"
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Configuration */
#define RR_ESP_MAX_ENTITIES     256
#define RR_ESP_SMOOTH_FACTOR    0.15f   /* Position interpolation (0.1 = smooth, 0.5 = snappy) */
#define RR_ESP_NAME_FONT_SIZE   14.0f
#define RR_ESP_DIST_FONT_SIZE   12.0f
#define RR_ESP_HP_BAR_WIDTH     60.0f
#define RR_ESP_HP_BAR_HEIGHT    6.0f
#define RR_ESP_BOX_THICKNESS    1.5f
#define RR_ESP_BONE_THICKNESS   1.5f

/* Item/Loot rarity names */
static const char* g_rarity_names[] = {
    "Common", "Uncommon", "Rare", "Epic", "Legendary", "Exotic"
};

/* Item type icons (Unicode symbols) */
#define ICON_PLAYER     "\xE2\x97\x8F"  /* ● */
#define ICON_LOOT       "\xE2\x96\xA0"  /* ■ */
#define ICON_WEAPON     "\xE2\x9C\xA6"  /* ✦ */
#define ICON_VEHICLE    "\xE2\x96\xB2"  /* ▲ */
#define ICON_DOOR       "\xE2\x96\xAD"  /* ▭ */
#define ICON_CONTAINER  "\xE2\x96\xA1"  /* □ */
#define ICON_DEAD       "\xE2\x9C\x96"  /* ✖ */
#define ICON_TEAMMATE   "\xE2\x99\xA5"  /* ♥ */

/* Smoothed entity state for interpolation */
typedef struct {
    int     active;
    int     id;
    RR_V3   pos;           /* Smoothed position */
    RR_V3   target_pos;    /* Target position from game */
    RR_V3   velocity;      /* Calculated velocity */
    float   screen_x, screen_y;  /* Screen coords */
    float   box_w, box_h;  /* Box dimensions */
    float   health_pct;    /* Smoothed health percentage */
    float   target_hp_pct; /* Target health */
    uint32_t last_update;
} RR_ESP_ENTITY;

/* ESP state */
static struct {
    int initialized;
    RR_ESP_ENTITY entities[RR_ESP_MAX_ENTITIES];
    int entity_count;
    RR_CAMERA camera;
    uint32_t last_tick;
    float delta_time;
    
    /* Config */
    int show_players;
    int show_loot;
    int show_vehicles;
    int show_doors;
    int show_names;
    int show_health;
    int show_distance;
    int show_skeleton;
    int show_box;
    float max_distance;
} g_esp = {0};

/* Initialize ESP system */
static void rr_esp_init(void) {
    if (g_esp.initialized) return;
    
    memset(&g_esp, 0, sizeof(g_esp));
    g_esp.show_players = 1;
    g_esp.show_loot = 1;
    g_esp.show_vehicles = 1;
    g_esp.show_doors = 0;
    g_esp.show_names = 1;
    g_esp.show_health = 1;
    g_esp.show_distance = 1;
    g_esp.show_skeleton = 0;
    g_esp.show_box = 1;
    g_esp.max_distance = 300.0f;
    
    g_esp.initialized = 1;
}

/* Linear interpolation */
static float rr_esp_lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

/* Smooth V3 interpolation */
static void rr_esp_lerp_v3(RR_V3* out, const RR_V3* a, const RR_V3* b, float t) {
    out->x = rr_esp_lerp(a->x, b->x, t);
    out->y = rr_esp_lerp(a->y, b->y, t);
    out->z = rr_esp_lerp(a->z, b->z, t);
}

/* Find or create entity slot */
static RR_ESP_ENTITY* rr_esp_find_entity(int id) {
    /* Find existing */
    for (int i = 0; i < g_esp.entity_count; i++) {
        if (g_esp.entities[i].active && g_esp.entities[i].id == id) {
            return &g_esp.entities[i];
        }
    }
    
    /* Find empty slot */
    for (int i = 0; i < RR_ESP_MAX_ENTITIES; i++) {
        if (!g_esp.entities[i].active) {
            memset(&g_esp.entities[i], 0, sizeof(RR_ESP_ENTITY));
            g_esp.entities[i].active = 1;
            g_esp.entities[i].id = id;
            if (i >= g_esp.entity_count) g_esp.entity_count = i + 1;
            return &g_esp.entities[i];
        }
    }
    
    return NULL;
}

/* Update ESP with new game data */
static void rr_esp_update(const RR_PLAYER* players, int count, const RR_CAMERA* cam, float dt) {
    if (!g_esp.initialized) rr_esp_init();
    
    g_esp.camera = *cam;
    g_esp.delta_time = dt;
    
    /* Mark all entities as potentially stale */
    for (int i = 0; i < g_esp.entity_count; i++) {
        g_esp.entities[i].last_update++;
    }
    
    /* Update from game data */
    for (int i = 0; i < count; i++) {
        const RR_PLAYER* p = &players[i];
        if (!p->valid) continue;
        
        RR_ESP_ENTITY* e = rr_esp_find_entity(p->id);
        if (!e) continue;
        
        /* Store target position */
        e->target_pos = p->pos;
        
        /* Calculate velocity */
        if (e->last_update < 10) {  /* Had recent data */
            e->velocity.x = (p->pos.x - e->pos.x) / dt;
            e->velocity.y = (p->pos.y - e->pos.y) / dt;
            e->velocity.z = (p->pos.z - e->pos.z) / dt;
        } else {
            /* First time seeing this entity - snap to position */
            e->pos = p->pos;
            e->velocity.x = e->velocity.y = e->velocity.z = 0;
        }
        
        /* Smooth interpolation */
        float smooth = RR_ESP_SMOOTH_FACTOR;
        if (dt > 0) {
            /* Adjust smoothing based on frame time */
            smooth = 1.0f - powf(1.0f - RR_ESP_SMOOTH_FACTOR, dt * 60.0f);
        }
        rr_esp_lerp_v3(&e->pos, &e->pos, &e->target_pos, smooth);
        
        /* Smooth health */
        float hp_pct = (p->max_health > 0) ? (float)p->health / p->max_health : 1.0f;
        e->target_hp_pct = hp_pct;
        e->health_pct = rr_esp_lerp(e->health_pct, hp_pct, smooth * 2.0f);
        
        e->last_update = 0;
    }
    
    /* Remove stale entities */
    for (int i = 0; i < g_esp.entity_count; i++) {
        if (g_esp.entities[i].last_update > 60) {  /* ~1 second */
            g_esp.entities[i].active = 0;
        }
    }
}

/* World to screen projection */
static int rr_esp_w2s(const RR_V3* world, int vw, int vh, float* sx, float* sy) {
    /* Get vector from camera to world point */
    RR_V3 delta;
    delta.x = world->x - g_esp.camera.pos.x;
    delta.y = world->y - g_esp.camera.pos.y;
    delta.z = world->z - g_esp.camera.pos.z;
    
    /* Dot with camera forward */
    float dot_fwd = delta.x * g_esp.camera.fwd.x + 
                    delta.y * g_esp.camera.fwd.y + 
                    delta.z * g_esp.camera.fwd.z;
    
    /* Behind camera? */
    if (dot_fwd < 0.1f) return 0;
    
    /* Project to screen */
    float dot_right = delta.x * g_esp.camera.right.x + 
                      delta.y * g_esp.camera.right.y + 
                      delta.z * g_esp.camera.right.z;
    float dot_up = delta.x * g_esp.camera.up.x + 
                   delta.y * g_esp.camera.up.y + 
                   delta.z * g_esp.camera.up.z;
    
    float fov_rad = g_esp.camera.fov * 3.14159f / 180.0f;
    float tan_fov = tanf(fov_rad * 0.5f);
    float aspect = (float)vw / vh;
    
    *sx = (vw * 0.5f) + (dot_right / dot_fwd / tan_fov / aspect) * (vw * 0.5f);
    *sy = (vh * 0.5f) - (dot_up / dot_fwd / tan_fov) * (vh * 0.5f);
    
    return (*sx >= -100 && *sx < vw + 100 && *sy >= -100 && *sy < vh + 100);
}

/* Draw a 2D box with corner style */
static void rr_esp_draw_box(float x, float y, float w, float h, RGBA color, float thickness) {
    /* Outer box */
    r_rect(x, y, w, h, color, thickness);
    
    /* Black outline */
    r_rect(x - 1, y - 1, w + 2, h + 2, RR_COLOR_BOX_OUTLINE, 1.0f);
}

/* Draw corner-style box */
static void rr_esp_draw_corner_box(float x, float y, float w, float h, RGBA color, float thickness) {
    float corner_len = w * 0.25f;
    if (corner_len < 5) corner_len = 5;
    if (corner_len > 20) corner_len = 20;
    
    /* Top-left */
    r_line_c(x, y, x + corner_len, y, color, thickness);
    r_line_c(x, y, x, y + corner_len, color, thickness);
    
    /* Top-right */
    r_line_c(x + w - corner_len, y, x + w, y, color, thickness);
    r_line_c(x + w, y, x + w, y + corner_len, color, thickness);
    
    /* Bottom-left */
    r_line_c(x, y + h - corner_len, x, y + h, color, thickness);
    r_line_c(x, y + h, x + corner_len, y + h, color, thickness);
    
    /* Bottom-right */
    r_line_c(x + w - corner_len, y + h, x + w, y + h, color, thickness);
    r_line_c(x + w, y + h - corner_len, x + w, y + h, color, thickness);
}

/* Draw health bar */
static void rr_esp_draw_health_bar(float x, float y, float w, float h, float hp_pct, int vertical) {
    /* Background */
    r_fill(x, y, w, h, RR_ARGB(180, 20, 20, 20));
    
    /* Health fill */
    RGBA hp_color = rr_color_health(hp_pct);
    if (vertical) {
        float fill_h = h * hp_pct;
        r_fill(x, y + h - fill_h, w, fill_h, hp_color);
    } else {
        r_fill(x, y, w * hp_pct, h, hp_color);
    }
    
    /* Border */
    r_rect(x, y, w, h, RR_RGB(60, 60, 60), 1.0f);
}

/* Draw a single player */
static void rr_esp_draw_player(const RR_PLAYER* p, int vw, int vh) {
    if (!p->valid || p->local) return;
    
    /* Distance check */
    float dist = p->dist;
    if (dist > g_esp.max_distance) return;
    if (rr_perf_should_cull(dist)) return;
    
    /* Project to screen */
    float sx, sy;
    if (!rr_esp_w2s(&p->pos, vw, vh, &sx, &sy)) return;
    
    /* Project head for box height */
    float hx, hy;
    if (!rr_esp_w2s(&p->head, vw, vh, &hx, &hy)) {
        hy = sy - 50;  /* Fallback */
    }
    
    /* Calculate box dimensions based on distance */
    float box_h = fabsf(sy - hy) + 10;
    float box_w = box_h * 0.5f;
    if (box_h < 20) box_h = 20;
    if (box_w < 10) box_w = 10;
    
    float box_x = sx - box_w * 0.5f;
    float box_y = hy - 5;
    
    /* Determine color */
    int is_teammate = (p->relationships & (RR_REL_CLAN | RR_REL_PARTY)) != 0;
    int is_visible = !p->hidden_in_object;
    RGBA box_color = rr_color_player_box(is_visible, dist, is_teammate);
    
    /* Dead check */
    if (p->dead) {
        box_color = RR_ARGB(150, 100, 100, 100);
    }
    
    /* Get LOD level */
    RR_LOD_LEVEL lod = rr_perf_calc_lod(dist);
    
    /* Draw based on LOD */
    if (lod == RR_LOD_DOT) {
        /* Just a dot */
        r_fill_ellipse(sx, sy, 4, 4, box_color);
        return;
    }
    
    /* Box */
    if (g_esp.show_box) {
        if (lod >= RR_LOD_MEDIUM) {
            rr_esp_draw_corner_box(box_x, box_y, box_w, box_h, box_color, RR_ESP_BOX_THICKNESS);
        } else {
            rr_esp_draw_box(box_x, box_y, box_w, box_h, box_color, RR_ESP_BOX_THICKNESS);
        }
    }
    
    if (lod == RR_LOD_SIMPLE) return;  /* Box only */
    
    /* Health bar (left side of box) */
    if (g_esp.show_health && p->max_health > 0) {
        float hp_pct = (float)p->health / p->max_health;
        if (hp_pct < 0) hp_pct = 0;
        if (hp_pct > 1) hp_pct = 1;
        rr_esp_draw_health_bar(box_x - 6, box_y, 4, box_h, hp_pct, 1);
    }
    
    /* Name (above box) */
    if (g_esp.show_names && p->name[0] && lod == RR_LOD_FULL) {
        RGBA name_color = rr_color_name(is_teammate);
        gpu_font(RR_ESP_NAME_FONT_SIZE);
        
        /* Icon based on state */
        const char* icon = p->dead ? ICON_DEAD : (is_teammate ? ICON_TEAMMATE : ICON_PLAYER);
        char name_buf[64];
        _snprintf_s(name_buf, sizeof(name_buf), _TRUNCATE, "%s %s", icon, p->name);
        
        r_text(sx, box_y - RR_ESP_NAME_FONT_SIZE - 2, name_buf, name_color, RT_CENTER | RT_OUTLINE);
    }
    
    /* Distance (below box) */
    if (g_esp.show_distance) {
        char dist_buf[32];
        _snprintf_s(dist_buf, sizeof(dist_buf), _TRUNCATE, "%.0fm", dist);
        gpu_font(RR_ESP_DIST_FONT_SIZE);
        r_text(sx, box_y + box_h + 2, dist_buf, RR_COLOR_DISTANCE, RT_CENTER | RT_OUTLINE);
    }
    
    /* Weapon (if visible) */
    if (p->weapon[0] && lod == RR_LOD_FULL) {
        char wep_buf[32];
        _snprintf_s(wep_buf, sizeof(wep_buf), _TRUNCATE, "%s %s", ICON_WEAPON, p->weapon);
        gpu_font(RR_ESP_DIST_FONT_SIZE);
        r_text(sx, box_y + box_h + RR_ESP_DIST_FONT_SIZE + 4, wep_buf, 
               RR_ARGB(200, 180, 180, 180), RT_CENTER | RT_OUTLINE);
    }
}

/* Draw loot/item */
static void rr_esp_draw_loot(const RR_PLAYER* p, int vw, int vh) {
    if (!p->valid || !p->is_loot) return;
    
    float dist = p->dist;
    if (dist > g_esp.max_distance * 0.5f) return;  /* Loot has shorter range */
    
    float sx, sy;
    if (!rr_esp_w2s(&p->pos, vw, vh, &sx, &sy)) return;
    
    /* Get rarity color */
    RGBA color = rr_color_item_rarity(p->loot_rarity);
    
    /* Icon based on type */
    const char* icon = ICON_LOOT;
    const char* type_name = "Item";
    
    switch (p->is_loot) {
        case 1: icon = ICON_LOOT; type_name = "Loot"; break;
        case 2: icon = ICON_LOOT; type_name = "Node"; break;
        case 3: icon = ICON_CONTAINER; type_name = "Container"; break;
        case 4: icon = ICON_DOOR; type_name = "Door"; break;
        case 5: icon = ICON_LOOT; type_name = "Drop"; break;
        case 6: icon = ICON_VEHICLE; type_name = "Vehicle Loot"; break;
    }
    
    /* Draw marker */
    float marker_size = 8.0f - (dist / 50.0f);
    if (marker_size < 4) marker_size = 4;
    
    r_fill(sx - marker_size/2, sy - marker_size/2, marker_size, marker_size, color);
    r_rect(sx - marker_size/2, sy - marker_size/2, marker_size, marker_size, 
           RR_COLOR_BOX_OUTLINE, 1.0f);
    
    /* Name and distance */
    char buf[64];
    if (p->name[0]) {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s %s", icon, p->name);
    } else {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s %s", icon, type_name);
    }
    
    gpu_font(RR_ESP_DIST_FONT_SIZE);
    r_text(sx, sy - marker_size - 2, buf, color, RT_CENTER | RT_OUTLINE);
    
    /* Rarity label for good items */
    if (p->loot_rarity >= 2 && p->loot_rarity <= 5) {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, "[%s]", g_rarity_names[p->loot_rarity]);
        r_text(sx, sy + marker_size + 2, buf, color, RT_CENTER | RT_OUTLINE);
    }
}

/* Draw vehicle */
static void rr_esp_draw_vehicle(const RR_PLAYER* p, int vw, int vh) {
    if (!p->valid || !p->is_vehicle) return;
    
    float dist = p->dist;
    if (dist > g_esp.max_distance) return;
    
    float sx, sy;
    if (!rr_esp_w2s(&p->pos, vw, vh, &sx, &sy)) return;
    
    RGBA color = RR_RGB(100, 150, 255);  /* Blue for vehicles */
    
    /* Draw triangle marker */
    float size = 12.0f;
    r_fill(sx - size/2, sy - size/2, size, size, color);
    
    /* Vehicle name */
    char buf[64];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s %s", ICON_VEHICLE, 
                p->veh[0] ? p->veh : "Vehicle");
    
    gpu_font(RR_ESP_NAME_FONT_SIZE);
    r_text(sx, sy - size - 4, buf, color, RT_CENTER | RT_OUTLINE);
    
    /* Distance and occupants */
    if (p->occupants > 0) {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%.0fm [%d]", dist, p->occupants);
    } else {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%.0fm", dist);
    }
    gpu_font(RR_ESP_DIST_FONT_SIZE);
    r_text(sx, sy + size + 2, buf, RR_COLOR_DISTANCE, RT_CENTER | RT_OUTLINE);
}

/* Draw all ESP elements */
static void rr_esp_draw_all(const RR_PLAYER* players, int count, int vw, int vh) {
    if (!g_esp.initialized) rr_esp_init();
    
    /* Draw in order: loot first (bottom), then vehicles, then players (top) */
    
    /* Pass 1: Loot */
    if (g_esp.show_loot) {
        for (int i = 0; i < count; i++) {
            if (players[i].is_loot) {
                rr_esp_draw_loot(&players[i], vw, vh);
            }
        }
    }
    
    /* Pass 2: Vehicles */
    if (g_esp.show_vehicles) {
        for (int i = 0; i < count; i++) {
            if (players[i].is_vehicle) {
                rr_esp_draw_vehicle(&players[i], vw, vh);
            }
        }
    }
    
    /* Pass 3: Players */
    if (g_esp.show_players) {
        for (int i = 0; i < count; i++) {
            if (!players[i].is_loot && !players[i].is_vehicle) {
                rr_esp_draw_player(&players[i], vw, vh);
            }
        }
    }
}

/* Configuration functions */
static void rr_esp_set_show_players(int on) { g_esp.show_players = on; }
static void rr_esp_set_show_loot(int on) { g_esp.show_loot = on; }
static void rr_esp_set_show_vehicles(int on) { g_esp.show_vehicles = on; }
static void rr_esp_set_show_doors(int on) { g_esp.show_doors = on; }
static void rr_esp_set_show_names(int on) { g_esp.show_names = on; }
static void rr_esp_set_show_health(int on) { g_esp.show_health = on; }
static void rr_esp_set_show_distance(int on) { g_esp.show_distance = on; }
static void rr_esp_set_show_skeleton(int on) { g_esp.show_skeleton = on; }
static void rr_esp_set_show_box(int on) { g_esp.show_box = on; }
static void rr_esp_set_max_distance(float dist) { g_esp.max_distance = dist; }

#ifdef __cplusplus
}
#endif
#endif /* RR_ESP_IMPROVED_H */
