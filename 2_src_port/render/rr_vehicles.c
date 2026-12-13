/* rr_vehicles.c - vehicle hull outlines, class glyphs and chams.
 * Extracted from rr_draw.c.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#include "gpu.h"
#include "menu_bridge.h"
#include "rr_game.h"
#include "rr_draw.h"
#include "rr_cham_model.h"
#include "rr_body_joints.h"
#include "rr_vehicle_cham_model.h"
#include "rr_icons.h"
#include "rr_icon_pack.h"

#include "nexus_theme.h"
#include "rr_render.h"
#include "rr_render_internal.h"
#include "rr_world_card.h"

static const RR_VEHICLE_MESH* vehicle_mesh(const RR_PLAYER* p) {
    char key[RR_NAME_MAX];
    size_t length = 0;
    for (const unsigned char* c = (const unsigned char*)p->name; *c && length < sizeof(key) - 1; ++c) {
        if (isalnum(*c)) key[length++] = (char)tolower(*c);
    }
    key[length] = '\0';
    for (size_t i = 0; i < sizeof(rr_vehicle_meshes) / sizeof(rr_vehicle_meshes[0]); ++i) {
        const RR_VEHICLE_MESH* mesh = &rr_vehicle_meshes[i];
        if (strstr(key, mesh->name)) return mesh;
    }
    return NULL;
}

void draw_vehicle_cham(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh) {
    const RR_VEHICLE_MESH* mesh = vehicle_mesh(p);
    if (!mesh) return;
    RR_V3 positions[RR_VEHICLE_MESH_MAX_VERTICES];
    float projected[2 * RR_VEHICLE_MESH_MAX_VERTICES];
    const float* pose = p->vehicle_pose;
    for (int i = 0; i < mesh->vertices; ++i) {
        const short* v = mesh->positions + 3 * i;
        float x = v[0] * 0.001f, y = v[1] * 0.001f, z = v[2] * 0.001f;
        positions[i] = (RR_V3){
            pose[0] * x + pose[1] * y + pose[2] * z + pose[3],
            pose[4] * x + pose[5] * y + pose[6] * z + pose[7],
            pose[8] * x + pose[9] * y + pose[10] * z + pose[11]
        };
    }
    game_w2s_many(cam, positions, mesh->vertices, vw, vh, projected);
    float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (int i = 0; i < mesh->vertices; ++i) {
        float x = projected[2 * i], y = projected[2 * i + 1];
        if (!isfinite(x) || !isfinite(y)) continue;
        left = fminf(left, x); right = fmaxf(right, x);
        top = fminf(top, y); bottom = fmaxf(bottom, y);
    }
    if (right < 0 || bottom < 0 || left > vw || top > vh || right - left < 2.0f || bottom - top < 2.0f) return;
    /* A single translucent amber identifies the vehicle independently of the
     * role colors used for its occupants. */
    RGBA color = NX_RGBA(70, style_slot(10));
    r_fill_triangles(projected, mesh->vertices, mesh->triangles, mesh->faces, color);
}

/* Real body outline.
 *
 * The small glyph says "a car"; this draws the car. The vehicle mesh already
 * carried for the translucent cham is projected through the same pose and
 * reduced to its convex silhouette, so the shape follows the actual body, its
 * orientation and the perspective. Cheap: one hull over a few dozen points.
 */
void draw_vehicle_outline(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh,
                                 RGBA color, float width) {
    const RR_VEHICLE_MESH* mesh = vehicle_mesh(p);
    if (!mesh || mesh->vertices < 3 || mesh->vertices > RR_VEHICLE_MESH_MAX_VERTICES) return;
    RR_V3 positions[RR_VEHICLE_MESH_MAX_VERTICES];
    float projected[2 * RR_VEHICLE_MESH_MAX_VERTICES];
    const float* pose = p->vehicle_pose;
    for (int i = 0; i < mesh->vertices; ++i) {
        const short* v = mesh->positions + 3 * i;
        float x = v[0] * 0.001f, y = v[1] * 0.001f, z = v[2] * 0.001f;
        positions[i] = (RR_V3){
            pose[0] * x + pose[1] * y + pose[2] * z + pose[3],
            pose[4] * x + pose[5] * y + pose[6] * z + pose[7],
            pose[8] * x + pose[9] * y + pose[10] * z + pose[11]
        };
    }
    game_w2s_many(cam, positions, mesh->vertices, vw, vh, projected);

    /* Convex hull (monotone chain) of the projected points. */
    float pts[2 * RR_VEHICLE_MESH_MAX_VERTICES];
    int n = 0;
    for (int i = 0; i < mesh->vertices; ++i) {
        float x = projected[2 * i], y = projected[2 * i + 1];
        if (!isfinite(x) || !isfinite(y)) continue;
        pts[2 * n] = x; pts[2 * n + 1] = y; ++n;
    }
    if (n < 3) return;
    /* Insertion sort by x then y: the mesh is small and this runs per vehicle. */
    for (int i = 1; i < n; ++i) {
        float kx = pts[2 * i], ky = pts[2 * i + 1];
        int j = i - 1;
        while (j >= 0 && (pts[2 * j] > kx || (pts[2 * j] == kx && pts[2 * j + 1] > ky))) {
            pts[2 * (j + 1)] = pts[2 * j]; pts[2 * (j + 1) + 1] = pts[2 * j + 1];
            --j;
        }
        pts[2 * (j + 1)] = kx; pts[2 * (j + 1) + 1] = ky;
    }
    float hull[2 * RR_VEHICLE_MESH_MAX_VERTICES + 2];
    int h = 0;
    /* Lower hull, then upper hull; a point is dropped while the turn is not
     * counter-clockwise. Standard monotone chain.
     */
    for (int i = 0; i < n; ++i) {
        while (h >= 2) {
            float ax = hull[2 * (h - 2)], ay = hull[2 * (h - 2) + 1];
            float bx = hull[2 * (h - 1)], by = hull[2 * (h - 1) + 1];
            if ((bx - ax) * (pts[2 * i + 1] - ay) - (by - ay) * (pts[2 * i] - ax) <= 0.0f) --h;
            else break;
        }
        hull[2 * h] = pts[2 * i]; hull[2 * h + 1] = pts[2 * i + 1]; ++h;
    }
    for (int i = n - 2, floor = h + 1; i >= 0; --i) {
        while (h >= floor) {
            float ax = hull[2 * (h - 2)], ay = hull[2 * (h - 2) + 1];
            float bx = hull[2 * (h - 1)], by = hull[2 * (h - 1) + 1];
            if ((bx - ax) * (pts[2 * i + 1] - ay) - (by - ay) * (pts[2 * i] - ax) <= 0.0f) --h;
            else break;
        }
        hull[2 * h] = pts[2 * i]; hull[2 * h + 1] = pts[2 * i + 1]; ++h;
    }
    if (h > 1) --h;                        /* last point repeats the first */
    if (h < 3) return;
    hull[2 * h] = hull[0]; hull[2 * h + 1] = hull[1];
    r_polyline(hull, h + 1, color, width);
}

/* Category glyphs. Vector outlines instead of bitmaps: they stay crisp at any
 * distance scale, need no texture atlas, and cost a handful of lines.
 * `vehicle` picks the hull shape; loot falls back to a box glyph.
 */
/* Glyph size follows distance: a car two metres away should read as a car, not
 * as a dot, and a car at 80 m must not cover the street. `dist` is metres.
 */
void draw_vehicle_icon(float cx, float cy, int kind, RGBA color, float dist,
                              const char* name) {
    float s = 15.0f - dist * 0.09f;
    if (s > 16.0f) s = 16.0f;
    if (s < 5.0f) s = 5.0f;
    /* The silhouette comes from the model name, not the coarse is_vehicle
     * class: a helicopter used to be "kind 2" and everything else a car.
     */
    ICON_KIND k = (kind == 2) ? ICON_HELI
                : (kind == 3) ? icon_vehicle(name && name[0] ? name : "van")
                              : icon_vehicle(name);
    /* Game sprite when the pack has this model, vector hull otherwise. */
    if (icon_pack_draw(name, k, cx, cy, s, color)) return;
    icon_draw(k, cx, cy, s, color, s > 9.0f ? 1.9f : 1.4f);
}

/* Rarity tint of a loot row, shared by the glyph and the text. */
/* Rarity ramp, shared by the glyph, the label and the radar blip.
 *
 * Every tier used to return the same two colours, so the tiers were invisible
 * on screen even though the filters worked. Exotic and legendary share the top
 * slot on purpose: the palette has one "best" accent.
 */
/* One compact pill per item: rarity-coloured name, then distance. The old form
 * printed name / rarity / distance as three fragments and doubled the string
 * length for nodes, which is what turned the screen into a wall of text.
 */

static const char* vehicle_short_label(int kind, const char* raw) {
    if (kind == 2) return "HELI";
    if (kind == 3) return "VAN";
    char low[96];
    size_t n = 0;
    if (raw) for (; raw[n] && n + 1 < sizeof low; ++n)
        low[n] = (char)tolower((unsigned char)raw[n]);
    low[n] = 0;
    if (strstr(low, "police") || strstr(low, "cop") || strstr(low, "sheriff") ||
        strstr(low, "patrol") || strstr(low, "swat")) return "POL";
    if (strstr(low, "truck") || strstr(low, "lorry") || strstr(low, "semi") ||
        strstr(low, "hauler") || strstr(low, "tanker") || strstr(low, "dump")) return "TRUCK";
    if (strstr(low, "van") || strstr(low, "bus") || strstr(low, "minibus") ||
        strstr(low, "burrito") || strstr(low, "rumpo")) return "VAN";
    if (strstr(low, "suv") || strstr(low, "jeep") || strstr(low, "wagon")) return "SUV";
    if (strstr(low, "pickup") || strstr(low, "ute")) return "PU";
    if (strstr(low, "sport") || strstr(low, "coupe") || strstr(low, "gtr") ||
        strstr(low, "race") || strstr(low, "super")) return "SPORT";
    if (strstr(low, "bike") || strstr(low, "moto") || strstr(low, "scooter")) return "BIKE";
    if (strstr(low, "boat") || strstr(low, "dinghy") || strstr(low, "yacht")) return "BOAT";
    return "CAR";
}

static void vehicle_model_label(const char* raw, char* out, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; raw && raw[i] && j + 1 < cap; ++i) {
        char c = raw[i];
        out[j++] = (c == '_' || c == '-') ? ' ' : (char)toupper((unsigned char)c);
    }
    out[j] = 0;
}

void draw_vehicle_marker(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh) {
    if (!p || !cam) return;
    float x = 0.0f, y = 0.0f;
    if (!game_w2s(cam, &p->pos, vw, vh, &x, &y)) return;

    BR_Config* b = br_get();
    if (!b) return;
    RGBA color = (p->occupants_known && p->occupants > 0)
        ? RRGB(255, 80, 80) : style_slot(10);
    int mode = b->vehicle_label;
    int shape = b->vehicle_shape;
    if (shape) draw_vehicle_outline(p, cam, vw, vh, color, 1.6f);

    int show_icon = b->vehicle_icons && mode != 0;
    if (mode == 1 && !show_icon) mode = 0;
    int show_text = mode != 1;
    int show_name = show_text && b->vehicle_name;
    int show_dist = b->vehicle_distance && p->dist >= 1.0f;

    if (!show_icon && !show_text) {
        if (!shape) r_fill_ellipse(x, y, 3.0f, 3.0f, color);
        return;
    }

    ICON_KIND k = (p->is_vehicle == 2) ? ICON_HELI
                : (p->is_vehicle == 3) ? icon_vehicle(p->name[0] ? p->name : "van")
                                       : icon_vehicle(p->name);
    void* image = NULL;
    float iw = 0.0f, ih = 0.0f;
    if (show_icon) {
        /* A police livery may not be named "police" in the model table, but
         * the card label already resolved it. Prefer the dedicated police car
         * sprite before falling back to the generic sedan drawing. */
        int police = (k == ICON_POLICE) ||
                     !strcmp(vehicle_short_label(p->is_vehicle, p->name), "POL");
        if (police)
            image = icon_pack_image("police_romanov_r22", ICON_POLICE, &iw, &ih);
        if (!image) image = icon_pack_image(p->name, k, &iw, &ih);
        if (!image) image = icon_pack_image("ui_Car", k, &iw, &ih);
    }

    char title[RR_NAME_MAX + 32] = "";
    if (show_name) {
        char model[RR_NAME_MAX];
        vehicle_model_label(p->name, model, sizeof model);
        const char* name = b->vehicle_name_mode == 0 ? vehicle_short_label(p->is_vehicle, p->name)
                          : b->vehicle_name_mode == 1 ? model
                                                      : (p->name[0] ? p->name : "CAR");
        char extra[64] = "";
        int at = 0;
        if (b->car_owner && (strstr(p->role, "op") || strstr(p->role, "olice")))
            at += snprintf(extra + at, sizeof extra - (size_t)at, " POL");
        if (b->show_vehicle_speed && p->vehicle_speed > 1.0f && at < (int)sizeof extra)
            at += snprintf(extra + at, sizeof extra - (size_t)at, " %.0f", p->vehicle_speed * 3.6f);
        if (b->show_vehicle_trunk) {
            int trunk = game_vehicle_trunk_count(game_world_addr(), p->id);
            if (trunk > 0 && at < (int)sizeof extra - 12)
                at += snprintf(extra + at, sizeof extra - (size_t)at, " T%d", trunk);
        }
        if (b->show_vehicle_occupants && p->occupants_known && p->occupants > 0)
            at += snprintf(extra + at, sizeof extra - (size_t)at, " %d", p->occupants);
        snprintf(title, sizeof title, "%s%s", name, extra);
    }

    char value[24] = "";
    if (show_dist) snprintf(value, sizeof value, "%.0f m", p->dist);

    float icon_h = (float)b->vehicle_icon_size / (1.0f + p->dist / (float)b->vehicle_icon_falloff);
    if (icon_h < 10.0f) icon_h = 10.0f;
    if (icon_h > (float)b->vehicle_icon_size) icon_h = (float)b->vehicle_icon_size;

    if (mode == 1) {
        float h = icon_h;
        float w = image && ih > 0.0f ? h * (iw / ih) : h;
        float alpha = (float)b->vehicle_icon_opacity / 100.0f;
        if (image) {
            RGBA tint = b->vehicle_icon_tint == 1 ? color :
                        b->vehicle_icon_tint == 2 ? RRGB(255, 255, 255) : 0;
            r_image_draw_ex(image, x - w * 0.5f, y - h * 0.5f, w, h, alpha,
                            tint, b->image_filter);
        } else {
            icon_draw(k, x, y, h * 0.42f, color, 1.4f);
        }
        if (show_dist) {
            gpu_font_ex((float)b->vehicle_distance_size, b->vehicle_distance_weight);
            float tw = r_text_width(value);
            r_text(x - tw * 0.5f, y + h * 0.5f + 4.0f, value,
                   style_slot(21), RT_OUTLINE);
        }
        return;
    }

    WORLD_CARD card;
    world_card_from_config(&card, b, b->vehicle_distance_size, b->vehicle_distance_weight,
                           b->vehicle_name_size, b->vehicle_name_weight);
    card.image = image;
    card.image_w = iw;
    card.image_h = ih;
    card.image_height = icon_h;
    card.image_opacity = (float)b->vehicle_icon_opacity / 100.0f;
    card.image_tint = b->vehicle_icon_tint == 1 ? color :
                      b->vehicle_icon_tint == 2 ? RRGB(255, 255, 255) : 0;
    card.vector_kind = show_icon ? k : ICON_GENERIC;
    card.vector_color = color;
    card.title = show_name && title[0] ? title : NULL;
    card.value = show_dist ? value : NULL;
    card.accent_fill = 1.0f - p->dist / 200.0f;
    if (card.accent_fill < 0.08f) card.accent_fill = 0.08f;
    if (card.accent_fill > 1.0f) card.accent_fill = 1.0f;
    float mw = 0.0f, mh = 0.0f;
    world_card_measure(&card, &mw, &mh);
    /* Stable anchor: the card starts below the projection and grows
     * downward. label_place() made the card jump between frames as player
     * labels changed, which read as "the car ESP is lagging". */
    float cx = x;
    float cy = y + 18.0f + mh * 0.5f;
    float ox = x, oy = y, ow = 0.0f, oh = 0.0f;
    world_card_draw(&card, cx, cy, &ox, &oy, &ow, &oh);
    (void)ox; (void)oy; (void)ow; (void)oh;
}
