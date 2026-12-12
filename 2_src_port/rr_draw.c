/* rr_draw.c - Render ROB RUN snapshots with the gpu.cpp drawing interface.
 *
 * The frame includes player labels, boxes, radar, world markers, vehicle hulls
 * and a skinned reference body. Full-rig poses are filtered in world space
 * before projection. When a rig is unavailable, estimated body points keep
 * basic markers visible. rr_game.c supplies snapshots; this module draws them.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <ctype.h>

#include "gpu.h"
#include "menu_bridge.h"
#include "rr_game.h"
#include "rr_draw.h"
#include "rr_cham_model.h"
#include "rr_body_joints.h"
#include "rr_vehicle_cham_model.h"
#include "rr_icons.h"
#include "rr_auth.h"

/* Determinism hook for the render digest (same pattern as the licence
 * bypass): the branding wave and licence heartbeat are wall-clock animated,
 * which would make every digest and golden image run-unique. The harness
 * pins the animation clock; shipping code never calls this and
 * GetTickCount drives the motion. */
static DWORD rr_anim_pinned_ms;
static int  rr_anim_pinned;
void draw_pin_anim_ms(unsigned ms) { rr_anim_pinned_ms = ms; rr_anim_pinned = 1; }
static DWORD rr_anim_ms(void) {
    return rr_anim_pinned ? rr_anim_pinned_ms : GetTickCount();
}

extern LONG g_aim_cx, g_aim_cy;   /* published by the aim worker */
extern volatile LONG g_aim_valid;

/* defined below; the radar draws before them */


#include "nexus_theme.h"
#include "rr_render.h"
#include "rr_friends.h"
#include "render/rr_render_internal.h"

/* Role gate: every role class has its own switch so a player can hide the
 * civilians they do not care about. Unknown roles pass.
 */
/* Per-role render distance in metres; 0 falls back to the global cap. */
int role_distance_cap(const char* role, const BR_Config* b) {
    int own = 0;
    if (strstr(role, "cop")) own = b->dist_cop;
    else if (strstr(role, "robber")) own = b->dist_robber;
    else if (strstr(role, "citizen") || strstr(role, "civilian") || strstr(role, "hubber"))
        own = b->dist_citizen;
    if (own > 0) return own;
    return b->max_distance;
}

int role_allowed(const char* role, const BR_Config* b) {
    if (strstr(role, "cop"))     return b->show_cop;
    if (strstr(role, "robber"))  return b->show_robber;
    if (strstr(role, "prisoner"))return b->show_prisoner;
    if (strstr(role, "soldier")) return b->show_soldier;
    if (strstr(role, "citizen") || strstr(role, "civilian") || strstr(role, "hubber"))
        return b->show_citizen;
    return 1;
}

/* Box. Four styles, all drawn from the same rectangle so the outline is
 * identical at any size:
 *   0 corner ticks only, 1 ticks plus a hairline frame, 2 frame only,
 *   3 side brackets. `fill` adds a faint interior wash for busy backdrops.
 */

static void fmt_num(char* out, size_t n, unsigned v, const char* suffix) {
    char tmp[16];
    int k = 0;
    size_t o = 0;
    if (!n) return;
    do { tmp[k++] = (char)('0' + (v % 10u)); v /= 10u; } while (v && k < 15);
    while (k > 0 && o + 1 < n) out[o++] = tmp[--k];
    while (suffix && *suffix && o + 1 < n) out[o++] = *suffix++;
    out[o] = 0;
}
static void fmt_copy(char* out, size_t n, const char* a, const char* b) {
    size_t o = 0;
    if (!n) return;
    if (a) while (*a && o + 1 < n) out[o++] = *a++;
    if (b) while (*b && o + 1 < n) out[o++] = *b++;
    out[o] = 0;
}

/* Kind to switch. Value 1/2 are carryables (loose loot, loot nodes); 3..6 are
 * the original prop families; 20+ are the classified world props.
 */
/* Entity id of the vehicle the local player occupies, or -1. Suppressing it is
 * what stops the ESP from drawing a hull around the camera.
 */
static int license_bypass;
void draw_set_license_bypass(int on) { license_bypass = on ? 1 : 0; }


/* ---- plot panel (WP-08) -------------------------------------------------
 * Drawn by the overlay itself so it does not depend on the menu being open.
 * Values come from game_plot_info(); an unreadable field shows "-" instead of
 * a guessed number.
 */
static void draw_plot_panel(int vw, int vh) {
    const RR_PLOT_INFO* p = rr_plot_current();
    BR_Config* b = br_get();
    if (!b->plot_panel || !p || !p->found) return;
    char lines[6][96];
    int n = 0;
    snprintf(lines[n++], sizeof lines[0], "PLOT %d  %.0f m", p->owner_id, p->dist);
    snprintf(lines[n++], sizeof lines[0], "main %s  wall %s  out %d",
             p->main_building ? "yes" : "-", p->wall ? "yes" : "-", p->outbuildings);
    if (p->vip_end_ts) {
        long now = (long)time(NULL);
        long end = p->vip_end_ts > 100000000000L ? (long)(p->vip_end_ts / 1000) : p->vip_end_ts;
        long left = end - now;
        if (left > 0 && left < 86400L * 30)
            snprintf(lines[n++], sizeof lines[0], "vip %ld min", left / 60);
    }
    if (p->expiring_amount)
        snprintf(lines[n++], sizeof lines[0], "expiring %d", p->expiring_amount);
    float x = (float)vw - 250.0f, y = 90.0f;
    gpu_font(12.0f);
    for (int i = 0; i < n; ++i)
        r_text(x, y + (float)i * 16.0f, lines[i], style_slot(6), RT_LEFT | RT_OUTLINE);
}

/* Rounded filled rectangle from one central cross plus four corner discs.
 * gpu.h has no rounded-rect primitive; this keeps the border continuous. */
static void rr_round_fill(float x, float y, float w, float h, float r, RGBA c) {
    if (r < 1.0f) r = 1.0f;
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    r_fill(x + r, y, w - 2.0f * r, h, c);
    r_fill(x, y + r, w, h - 2.0f * r, c);
    r_fill_ellipse(x + r, y + r, r, r, c);
    r_fill_ellipse(x + w - r, y + r, r, r, c);
    r_fill_ellipse(x + r, y + h - r, r, r, c);
    r_fill_ellipse(x + w - r, y + h - r, r, r, c);
}

/* Brand mark: compact capsule. Two rounded fills for body+rim, a 16-segment
 * RGB rail and glyphs only - about 70 quads per frame instead of ~400. */
static void draw_brand_mark(int vw, int vh)
{
    static const unsigned char palette[9][3] = {
        {  42, 245, 255 },
        {  65, 135, 255 },
        { 145,  80, 255 },
        { 255,  65, 210 },
        { 255,  72, 105 },
        { 255, 180,  45 },
        { 105, 255, 100 },
        {  35, 255, 185 },
        {  42, 245, 255 }
    };
    static const char brand[] = "THE NEXUS";
    uint32_t now, rgb[17], red, green, blue;
    float px, th, pad, gap, radius, w, h, x, y, cx, ty;
    float railX, railW, u, v2, t, f, phase, sweep, shine, d;
    int i, index;

    if (vw < 16 || vh < 10) return;

    now = rr_anim_ms();
    phase = (float)(now & 6143u) * (6.0f / 6144.0f);
    sweep = (float)(now & 2303u) * (1.0f / 1152.0f);
    if (sweep > 1.0f) sweep = 2.0f - sweep;
    sweep = sweep * sweep * (3.0f - 2.0f * sweep);

    px = (float)vh / 34.0f;
    if (px < 24.0f) px = 24.0f;
    if (px > 32.0f) px = 32.0f;
    px = (float)(int)(px + 0.5f);

    gpu_font(px);
    th = r_text_height();
    pad = (float)(int)(px * 0.62f + 0.5f);
    gap = (float)(int)(px * 0.55f + 0.5f);
    radius = 7.0f;

    w = 0.0f;
    for (i = 0; i < 9; ++i) {
        char g[2]; g[0] = brand[i]; g[1] = 0;
        w += r_text_width(g);
        if (brand[i] == ' ') w += px * 0.28f;
    }
    w += gap * 2.0f + r_text_width("N") + gap + pad * 2.0f;
    h = th + pad * 1.5f + 3.0f;
    w = (float)(int)(w + 0.99f);
    h = (float)(int)(h + 0.99f);

    x = 14.0f;
    y = 10.0f;
    if (x + w > (float)vw - 4.0f) x = (float)vw - w - 4.0f;
    if (x < 2.0f) x = 2.0f;

    for (i = 0; i <= 16; ++i) {
        u = (float)i * (1.0f / 16.0f);
        t = phase + (1.0f - u) * 3.65f;
        if (t >= 8.0f) t -= 8.0f;
        index = (int)t;
        if (index > 7) index = 7;
        f = t - (float)index;
        f = f * f * (3.0f - 2.0f * f);
        red = (uint32_t)((float)palette[index][0] +
              ((float)palette[index + 1][0] - (float)palette[index][0]) * f);
        green = (uint32_t)((float)palette[index][1] +
                ((float)palette[index + 1][1] - (float)palette[index][1]) * f);
        blue = (uint32_t)((float)palette[index][2] +
               ((float)palette[index + 1][2] - (float)palette[index][2]) * f);
        rgb[i] = (red << 16) | (green << 8) | blue;
    }

    /* Soft shadow, thin rim, dark glass body. */
    rr_round_fill(x + 1.5f, y + 2.0f, w, h, radius, RARGB(70, 0, 0, 0));
    rr_round_fill(x, y, w, h, radius, RARGB(150, 55, 210, 245));
    rr_round_fill(x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f,
                  radius - 1.0f, RARGB(238, 9, 13, 21));

    /* Crisp gradient rail with one travelling highlight. */
    railX = x + 7.0f;
    railW = w - 14.0f;
    for (i = 0; i < 16; ++i) {
        u = (float)i * (1.0f / 16.0f);
        v2 = (float)(i + 1) * (1.0f / 16.0f);
        float bx = (float)(int)(railX + railW * u + 0.5f);
        float bw = (float)(int)(railX + railW * v2 + 0.5f) - bx;
        if (bw <= 0.0f) continue;
        d = (u + v2) * 0.5f - sweep;
        if (d < 0.0f) d = -d;
        shine = 1.0f - d * 6.0f;
        if (shine < 0.0f) shine = 0.0f;
        shine = shine * shine * (3.0f - 2.0f * shine);
        r_fill(bx, y + h - 4.0f, bw, 2.0f,
               NX_RGBA((uint32_t)(190.0f + shine * 65.0f), rgb[i]));
        if (shine > 0.05f)
            r_fill(bx, y + h - 4.0f, bw, 1.0f,
                   RARGB((uint32_t)(shine * 200.0f), 255, 255, 255));
    }

    /* Monogram and wordmark share one font: crisp at any size, one draw. */
    gpu_font(px * 1.02f);
    th = r_text_height();
    ty = (float)(int)(y + (h - th) * 0.5f - 1.0f);
    cx = x + pad;
    r_text(cx + 1.0f, ty + 1.0f, "N", RARGB(170, 0, 0, 0), RT_LEFT);
    r_text(cx, ty, "N", NX_RGBA(255, rgb[4]), RT_LEFT);
    cx += r_text_width("N") + gap;

    r_fill(cx, y + h * 0.22f, 1.0f, h * 0.56f, RARGB(90, 120, 145, 175));
    cx += gap;

    gpu_font(px);
    th = r_text_height();
    ty = (float)(int)(y + (h - th) * 0.5f - 1.0f);
    for (i = 0; i < 9; ++i) {
        char g[2]; g[0] = brand[i]; g[1] = 0;
        float wc = r_text_width(g);
        if (brand[i] != ' ') {
            u = (cx - x) / w;
            if (u < 0.0f) u = 0.0f;
            if (u > 1.0f) u = 1.0f;
            index = (int)(u * 16.0f);
            if (index > 16) index = 16;
            r_text(cx + 1.0f, ty + 1.0f, g, RARGB(180, 0, 0, 0), RT_LEFT);
            r_text(cx, ty, g, NX_RGBA(255, rgb[index]), RT_LEFT);
        }
        cx += wc;
        if (brand[i] == ' ') cx += px * 0.28f;
    }
    gpu_mesh_flush();
}

/* Player counter pill: emerald rim, dark body, pulsing status dot and a
 * bright count. Label reads "Players". */
static void draw_counter_pill(int vw, int vh, int count) {
    char digits[11];
    char *number;
    float s, nw, nh, lw, lh, w, h, x, y, cx, cy, t, r;
    float fit, px;
    int pass;

    if (vw < 16 || vh < 10 || count < 2)
        return;

    number = digits + sizeof(digits) - 1;
    *number = '\0';

    do {
        *--number = (char)('0' + count % 10);
        count /= 10;
    } while (count != 0);

    s = 1.0f;

    for (pass = 0; pass < 3; ++pass) {
        gpu_font(19.0f * s);
        nw = r_text_width(number);
        nh = r_text_height();

        gpu_font(15.0f * s);
        lw = r_text_width("Players");
        lh = r_text_height();

        w = nw + lw + 58.0f * s;
        h = (nh > lh ? nh : lh) + 12.0f * s;

        if (w <= (float)vw && h <= (float)vh)
            break;

        fit = (float)vw / w;

        if ((float)vh / h < fit)
            fit = (float)vh / h;

        s *= 0.96f * fit;
    }

    if (pass == 3)
        return;

    x = ((float)vw - w) * 0.5f;
    y = 34.0f;

    if (y + h > (float)vh)
        y = (float)vh - h;

    cx = x + 18.0f * s;
    cy = y + h * 0.5f;
    px = x + 34.0f * s;

    /* Smooth expanding pulse. */
    t = (float)(rr_anim_ms() & 2047u) / 2048.0f;
    r = (4.0f + 6.0f * t) * s;

    /* Emerald rim and dark background. */
    rr_round_fill(x, y, w, h, h * 0.5f,
                  NX_RGBA(255u, 0x357568u));

    rr_round_fill(x + s, y + s,
                  w - 2.0f * s, h - 2.0f * s,
                  h * 0.5f - s,
                  NX_RGBA(255u, 0x0B151Cu));

    /* Animated status indicator. */
    r_fill_ellipse(cx, cy, r, r,
        NX_RGBA((uint32_t)(100.0f * (1.0f - t) * (1.0f - t)),
                0x45F8B5u));

    r_fill_ellipse(cx, cy, 6.0f * s, 6.0f * s,
                   NX_RGBA(37u, 0x45F8B5u));

    r_fill_ellipse(cx, cy, 3.5f * s, 3.5f * s,
                   NX_RGBA(255u, 0x55FFC1u));

    gpu_mesh_flush();

    /* Label and highlighted count. */
    r_text(px + nw + 7.0f * s, cy - lh * 0.5f,
           "Players", NX_RGBA(255u, 0xEDF5FAu), RT_LEFT);

    gpu_font(19.0f * s);

    r_text(px, cy - nh * 0.5f, number,
           NX_RGBA(255u, 0x64FFCAu), RT_LEFT);
}

void draw_esp(const RR_PLAYER* arr, int n, const RR_CAMERA* cam, int vw, int vh) {
    BR_Config* b = br_get();
    b->telem_cham_n=0;
    if (!b->enabled) return;
    /* The screen-space FOV circle does not depend on a player or camera. */
    if (!arr || !cam || !cam->valid || n < 0) n = 0;

    float line_w = (float)(b->line_w < 1 ? 1 : (b->line_w > 4 ? 4 : b->line_w));
    gpu_set_text_outline(b->text_outline8 ? 8 : 2);
    if (vw < 16 || vh < 16) return;
    if (n > RR_MAX_PLAYERS) n = RR_MAX_PLAYERS;

    /* Fight mode is the same decision as switching world, radar and look off,
     * applied once so no render path has to know about it. */
    /* No licence, no features. Everything below is gated on one flag, so an
     * unsigned session draws an empty frame instead of a partially working ESP.
     */
    /* The selftest runs without a licence cookie; it sets this to exercise the
     * real draw path. Shipping behaviour is unchanged: the flag is only set by
     * the digest selftest, which restores it afterwards.
     */
    int licensed = (license_bypass || rr_auth_live()) ? 1 : 0;
    if (!licensed) return;

    int fight = b->fight_mode;
    int m_player = b->master_player ? 1 : 0;
    int m_loot = b->master_loot && !fight;
    int m_world = b->master_world && !fight;
    int m_radar = b->master_radar && !fight;
    int m_look = b->master_look;

    if (m_look && (b->cham_on || b->vehicle_chams) && n > 0) {
        if (b->vehicle_chams) for (int i = 0; i < n; ++i) {
            const RR_PLAYER* p = &arr[i];
            if (!p->valid || !p->is_vehicle || !p->vehicle_cham_valid || !m_world ||
                (b->hide_local_vehicle && rr_is_local_vehicle(arr, n, p)) ||
                (b->max_distance > 0 && p->dist > (float)b->max_distance / 100.0f)) continue;
            draw_vehicle_cham(p, cam, vw, vh);
        }
        gpu_mesh_flush();
        for (int i = 0; i < n; ++i) {
            const RR_PLAYER* p = &arr[i];
            if (!p->valid || (p->local && !b->show_self) || p->is_loot ||
                (b->max_distance > 0 && p->dist > (float)b->max_distance / 100.0f)) continue;
            if (p->is_vehicle) continue;
            if (!b->cham_on || !p->cham_valid) continue;
            if (!rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
            float fx, fy, hx, hy;
            if (!game_w2s(cam, &p->pos, vw, vh, &fx, &fy) && !game_w2s(cam, &p->head, vw, vh, &hx, &hy)) continue;
            if (mesh_highlight(p, cam, vw, vh, style_player(p))) ++b->telem_cham_n;
        }
        gpu_mesh_flush();
    }

    draw_brand_mark(vw, vh);
    gpu_mesh_flush();
    /* Player counter: a green pill under the compass area, only when more
     * than one contact. The old bare white text sat at the very top edge
     * where the game's own compass strip lives and was thin enough to
     * vanish against the sky; the pill background keeps it readable over
     * any scene. */
    /* Count what the badge claims: real players the ESP can draw, not the
     * mixed snapshot rows (vehicles, loot and world markers were inflating
     * the number the user saw). */
    int n_players = 0;
    for (int i = 0; i < n; ++i) {
        const RR_PLAYER* p = &arr[i];
        if (!p->valid || p->is_loot || p->is_vehicle) continue;
        if (p->local && !b->show_self) continue;
        if (!rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
        if (!role_allowed(p->role, b)) continue;
        ++n_players;
    }
    if (n_players > 1) draw_counter_pill(vw, vh, n_players);
    int drawn = 0, plates_drawn = 0;
    labels_reset();
    for (int i = 0; i < n; i++) {
        /* Apply the player drawing budget while walking the mixed snapshot. */
        if (drawn >= RR_MAX_PLAYERS) continue;
        const RR_PLAYER* p = &arr[i];
        if (!p->valid || (p->local && !b->show_self)) continue;
        if (!rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
        if (!p->is_loot && !p->is_vehicle && !role_allowed(p->role, b)) continue;
        /* Menu settings are stored in centimetres; positions use metres. */
        {
            /* Per-role cap: police, robbers and civilians can be limited
             * independently without touching the global distance.
             */
            int cap = p->is_loot || p->is_vehicle ? b->max_distance : role_distance_cap(p->role, b);
            if (cap > 0 && p->dist > (float)cap / 100.0f) continue;
        }

        if (p->is_loot) {
            /* Carryables belong to the loot master, props to the world master. */
            if (p->is_loot <= 6 && p->is_loot >= 1) { if (!m_loot) continue; }
            else if (!m_world) continue;
            if (!world_marker_visible(p, b)) continue;
            if (b->world_range > 0 && p->dist > (float)b->world_range / 100.0f) continue;
            if (p->is_loot >= 5 && p->loot_value < b->loot_min_value) continue;
            draw_loot(p, cam, vw, vh);
            continue;
        }
        if (p->is_vehicle) {
            if (b->hide_local_vehicle && rr_is_local_vehicle(arr, n, p)) continue;
            if (b->world_range > 0 && p->dist > (float)b->world_range / 100.0f) continue;
            if (m_world && b->show_vehicle_markers) {
                float x, y;
                if (game_w2s(cam, &p->pos, vw, vh, &x, &y)) {
                    /* The kind is the vehicle class index (+1), so the glyph can
                     * follow it; `name` still carries the resolved model name. */
                    RGBA color = style_slot(10);
                    int mode = b->vehicle_label;
                    /* Body outline hugs the real hull; the glyph stays for
                     * distance reading when both are on.
                     */
                    int shape = b->vehicle_shape;
                    if (shape) draw_vehicle_outline(p, cam, vw, vh, color, 1.6f);
                    /* "Body silhouettes" is its own switch. It used to be
                     * suppressed whenever the shape cycle said Outline, so a
                     * user who turned silhouettes on saw nothing change. The
                     * shape cycle now only decides the outline; the glyph
                     * follows the silhouette switch.
                     */
                    int want_icon = b->vehicle_icons && mode != 0;
                    if (want_icon)
                        draw_vehicle_icon(x, y, p->is_vehicle, color, p->dist, p->name);
                    if (mode != 1) {
                        /* Priority 1 stacks car cards above player plates; 3
                         * keeps the anchors further apart still.
                         */
                        float card_dy = (b->esp_priority == 1) ? 8.0f
                                       : (b->esp_priority == 3) ? 36.0f : 24.0f;
                        gpu_font(11.0f);
                        char vdist[40];
                        snprintf(vdist, sizeof vdist, "%.0fm", p->dist);
                        float lw2 = r_text_width(vdist);
                        float lx2 = x;
                        float ly2 = label_place(x, y + (shape ? card_dy : 9.0f), lw2, 13.0f, &lx2);
                        r_text(lx2, ly2, vdist, style_slot(6), RT_CENTER | RT_OUTLINE);
                    }
                    /* Fallback dot: only when neither a glyph nor an outline
                     * is on screen, so a marker is never invisible. */
                    if (!want_icon && !shape)
                        r_fill_ellipse(x, y, 3.0f, 3.0f, color);
                    if (mode == 1) continue;
                    char label[RR_NAME_MAX + 24];
                    const char* name = p->name[0] ? p->name : (p->is_vehicle == 2 ? "Helicopter" : "Car");
                    {
                        /* Owner role and speed: both already read, so the label
                         * costs nothing extra.
                         */
                        char extra[96] = "";
                        int at = 0;
                        if (b->car_owner && p->role[0]) at += snprintf(extra + at, sizeof extra - (size_t)at,
                                                       "  %s", p->role);
                        if (p->vehicle_speed > 1.0f && at < (int)sizeof extra)
                            at += snprintf(extra + at, sizeof extra - (size_t)at,
                                           "  %.0fkm/h", p->vehicle_speed * 3.6f);
                        int crew_card = (b->esp_priority >= 5) && p->occupants_known && p->occupants >= 2;
                        if (b->show_vehicle_trunk) {
                            int trunk = game_vehicle_trunk_count(game_world_addr(), p->id);
                            if (trunk >= 0 && at < (int)sizeof extra - 24)
                                at += snprintf(extra + at, sizeof extra - (size_t)at, "  T%d", trunk);
                        }
                        if ((b->show_vehicle_occupants || crew_card) && p->occupants_known)
                            snprintf(label, sizeof label, "%s%s  %d", name, extra, p->occupants);
                        else snprintf(label, sizeof label, "%s%s", name, extra);
                    }
                    if (p->dist < 80.0f) {
                        char full[RR_NAME_MAX + 32];
                        snprintf(full, sizeof full, "%s  %.0fm", label, p->dist);
                        gpu_font(10.5f);
                        float vw2 = r_text_width(full);
                        float lx4 = x;
                        float ly = label_place(x, y + (mode == 0 ? 5.0f : 9.0f), vw2, 13.0f, &lx4);
                        r_text(lx4, ly, full, style_slot(6), RT_CENTER | RT_OUTLINE);
                    }
                }
            }
            continue;
        }

        RR_PLAYER visual;
        if (p->cham_valid && p->cham_rig && p->cham_sample_at && (!p->inveh || p->full_rig)) {
            const CHAM_VISUAL_POSE* pose = cham_visual_pose(p);
            visual = *p;
            visual.pos = pose->anchors[0];
            visual.head = pose->anchors[1];
            memcpy(visual.bone, &pose->anchors[2], sizeof(visual.bone));
            p = &visual;
        }

        float fx = NAN, fy = NAN, hx = NAN, hy = NAN;
        /* Without a usable rig, estimate a seated body at 1.45 m and widen the
         * box to match the vehicle marker.
         */
        RR_V3 top = p->head;
        /* Use the resolved head joint for seated players when available; the
         * fixed-height fallback can place the marker above the vehicle roof.
         */
        if (p->inveh && !p->mesh_bones) { top.x = p->pos.x; top.y = p->pos.y + 1.45f; top.z = p->pos.z; }
        int feet_ok = game_w2s(cam, &p->pos, vw, vh, &fx, &fy);
        int head_ok = game_w2s(cam, &top, vw, vh, &hx, &hy);
        if ((!feet_ok && !head_ok) || !isfinite(fx) || !isfinite(fy) || !isfinite(hx) || !isfinite(hy)) continue;

        float bh = fabsf(fy - hy);
        if (bh < 4.0f) bh = 4.0f;
        if (p->inveh && bh > 420.0f) bh = 420.0f;
        float bw = bh * (p->inveh ? 1.30f : 0.52f) + fabsf(hx - fx);
        float bx = (fx + hx) * 0.5f - bw * 0.5f;
        float by = fminf(hy, fy);
        if (bx < -200 || bx > vw + 200 || by < -200 || by > vh + 200) continue;

        RGBA col = style_player(p);
        if (b->friends_on && rr_friend_matches(p->name)) col = style_slot(19);
        /* Distance fade: full colour until fade_start, then down to 45 % alpha at
         * the far end of the ESP range.
         */
        if (b->box_fade) {
            float near_m = (float)b->fade_start / 100.0f;
            float far_m = b->max_distance > 0 ? (float)b->max_distance / 100.0f : near_m + 200.0f;
            if (far_m < near_m + 1.0f) far_m = near_m + 1.0f;
            if (p->dist > near_m) {
                float t = (p->dist - near_m) / (far_m - near_m);
                if (t > 1.0f) t = 1.0f;
                unsigned a = (unsigned)(255.0f - 140.0f * t);
                col = (col & 0x00FFFFFFu) | (a << 24);
            }
        }
        if (p->dead) {
            /* downed: dim, but still visible */
            int a = 255 * 60 / 100;
            col = (col & 0x00FFFFFFu) | ((uint32_t)a << 24);
        }

        CONTACT ct;
        ct.p = p; ct.b = b; ct.col = col;
        ct.fx = fx; ct.fy = fy; ct.hx = hx; ct.hy = hy;
        ct.bx = bx; ct.by = by; ct.bw = bw; ct.bh = bh;
        ct.line_w = line_w; ct.vw = vw; ct.vh = vh;
        boxes_draw(&ct, vw, vh);
        skin_draw_skeleton(&ct, cam, vw, vh, m_look);
        if (m_look && b->show_hitbox) hitboxes_draw(&ct, cam, vw, vh);
        plates_draw(&ct, &plates_drawn);
        drawn++;
    }

    /* Aim target line: centre to the picked joint. Drawn from the same pick the
     * mouse step uses, so it never points at a candidate the aim ignores.
     */
    if (b->master_aim && b->aa_on && b->show_aim_line) {
        for (int i = 0; i < n; ++i) {
            const RR_PLAYER* t = &arr[i];
            if (!t->valid || t->local) continue;
            float sx, sy;
            if (!game_w2s(cam, &t->head, vw, vh, &sx, &sy)) continue;
            float dx = sx - (float)vw * 0.5f, dy = sy - (float)vh * 0.5f;
            if (dx*dx + dy*dy > (float)b->aa_fov_px * (float)b->aa_fov_px) continue;
            gpu_pen(NX_RGBA(120, style_slot(14)), 1.0f);
            r_line((float)vw * 0.5f, (float)vh * 0.5f, sx, sy);
            break;
        }
    }
    /* Aim-assist FOV circle: same circle that defines the capture zone. */
    if (b->master_aim && b->aa_on && b->aa_show_fov) {
        int r = b->aa_fov_px;
        if (r < 10) r = 10;
        if (r > 1200) r = 1200;
        r_ellipse((float)vw * 0.5f, (float)vh * 0.5f, (float)r, (float)r,
                  style_slot(14), 1.0f);
    }
    /* Target line: crosshair to the point the aim is currently driving at. */
    if (b->show_target_line && InterlockedCompareExchange(&g_aim_valid, 0, 0)) {
        LONG ax = InterlockedCompareExchange(&g_aim_cx, 0, 0);
        LONG ay = InterlockedCompareExchange(&g_aim_cy, 0, 0);
        if (ax > 0 && ay > 0) {
            gpu_pen(NX_RGBA(150, style_slot(7)), 1.2f);
            r_line((float)vw * 0.5f, (float)vh * 0.5f, (float)ax, (float)ay);
        }
    }
    draw_plot_panel(vw, vh);
    if (m_player) draw_oof(arr, n, cam, vw, vh, b);
    if (m_radar && b->radar_on && n > 0) draw_radar(arr, n, cam, vw, vh, b);

    b->telem_targets = drawn;
}












