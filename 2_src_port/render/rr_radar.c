/* rr_radar.c - minimap contacts and the world-prop visibility rules.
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

#include "nexus_theme.h"
#include "rr_render.h"
#include "rr_render_internal.h"

/* Thin alias so the module keeps its short call sites; the owner is
 * rr_render.c and is shared with boxes, chams and aim. */
int local_vehicle_id(const RR_PLAYER* arr, int n) { return rr_local_vehicle_id(arr, n); }

int world_marker_visible(const RR_PLAYER* p, const BR_Config* b) {
    /* value == -1 is the "empty" mark published by the scanner for containers. */
    if (b->hide_empty_containers && p->is_loot == 3 && p->loot_value < 0) return 0;
    switch (p->is_loot) {
        case 1: return b->show_loot && br_loot_rarity_visible(b, p->loot_rarity);
        case 2: return b->show_loot_nodes && br_loot_rarity_visible(b, p->loot_rarity);
        case 3: return b->show_containers;
        case 4: return b->show_doors;
        case 5: return b->show_dropped_loot;
        case 6: return b->show_vehicle_loot;
        case 20: return b->show_cameras;
        case 21: return b->show_alarms;
        case 22: return b->show_bases;
        case 23: return b->show_workbenches;
        case 24: return b->show_atms;
        case 25: return b->show_bodybags;
        case 26: return b->show_storage;
        case 27: return b->show_defences;
        case 28: return b->show_garages;
        case 29: return b->show_growtables;
        case 30: return b->show_crypto;
        case 31: return b->show_medkits;
        case 32: return b->show_cop_boxes;
        case 33: return b->show_cop_boxes;
        case 34: return b->show_cash_nodes;
        case 35: return b->show_static_loot;
        case 36: return b->show_vehicle_markers;
        case 37: return b->show_cargo;
        case 38: return b->show_buyers;
        case 39: return b->show_points;
        default: return b->show_misc_world;
    }
}

void draw_radar(const RR_PLAYER* arr, int n, const RR_CAMERA* cam,
                       int vw, int vh, const BR_Config* b) {
    const RR_PLAYER* local = NULL;
    for (int i = 0; i < n; ++i) {
        if (arr[i].valid && arr[i].local == RR_LOCAL_CONFIRMED) {
            local = &arr[i];
            break;
        }
    }
    /* Match the centre of ROB RUN's top-left minimap at 1920x1080; scale the
     * HUD coordinates with height so the overlay follows the game client. */
    float width = fminf((float)vh * (210.0f / 1080.0f), (float)vw * .25f);
    float height = fminf((float)vh * (180.0f / 1080.0f), (float)vw * .25f);
    if (!local || width < 70.0f || height < 70.0f || b->radar_range <= 0) return;
    float fx = cam->fwd.x, fz = cam->fwd.z;
    float length = hypotf(fx, fz);
    if (!(length > 0.01f) || !isfinite(length)) {
        fx = sinf(local->rot_yaw);
        fz = cosf(local->rot_yaw);
    } else {
        fx /= length;
        fz /= length;
    }
    /* Position: the game's own minimap centre by default; a non-zero
     * radar_x / radar_y moves the plot, which is how dragging persists (the page
     * writes the two settings).
     */
    float cx = (float)vh * (148.0f / 1080.0f);
    float cy = (float)vh * (130.0f / 1080.0f);
    if (b->radar_x || b->radar_y) {
        cx = (b->radar_x > 0) ? (float)b->radar_x : cx;
        cy = (b->radar_y > 0) ? (float)b->radar_y : cy;
    }
    float left = cx - width * .5f, top = cy - height * .5f;
    float plot_x = width * .5f - 6.0f, plot_y = height * .5f - 6.0f;
    float range = (float)b->radar_range;
    /* Faint wash first: 0 keeps the game's map visible, higher values make the
     * plot readable over bright terrain.
     */
    if (b->radar_bg > 0) {
        int alpha = b->radar_bg * 255 / 100;
        if (alpha > 230) alpha = 230;
        r_fill(left, top, width, height, NX_RGBA((unsigned)alpha, NX_BG));
    }
    r_rect(left, top, width, height, NX_RGBA(150, NX_LINE), 1.0f);
    if (b->show_radar_local) {
        /* Own triangle, always at the plot centre, pointing where the camera
         * looks so the orientation is readable at a glance. */
        float tri[6] = { cx, cy - 5.0f, cx - 3.6f, cy + 3.4f, cx + 3.6f, cy + 3.4f };
        r_polyline(tri, 3, style_slot(4), 1.3f);
    }
    if (b->radar_cone) {
        /* Two rays at half the vertical FOV, scaled by aspect, so the wedge is
         * the area the camera actually covers.
         */
        float half = b->aa_fov_px > 0 ? 0.0f : 0.0f;
        (void)half;
        float fov_v = 60.0f;
        if (cam && cam->valid && cam->fov > 5.0f && cam->fov < 170.0f) fov_v = cam->fov;
        float aspect = (vh > 0) ? (float)vw / (float)vh : 1.7778f;
        float half_h = atanf(tanf(fov_v * 3.14159265f / 360.0f) * aspect);
        for (int k = -1; k <= 1; k += 2) {
            float a = (float)k * half_h;
            float dxr = sinf(a), dyr = -cosf(a);
            gpu_pen(NX_RGBA(70, style_slot(4)), 1.0f);
            r_line(cx, cy, cx + dxr * plot_x, cy + dyr * plot_y);
        }
    }

    for (int i = 0; i < n; ++i) {
        const RR_PLAYER* p = &arr[i];
        if (!p->valid || p->local) continue;
        if (p->is_vehicle && (!b->radar_world || !b->show_vehicle_markers)) continue;
        if (p->is_loot) {
            if (!b->radar_world || !world_marker_visible(p, b)) continue;
        } else if (!p->is_vehicle && !rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
        float dx = p->pos.x - local->pos.x, dz = p->pos.z - local->pos.z;
        float lateral=dx*fz-dz*fx, forward=dx*fx+dz*fz;
        if (!(fabsf(lateral)<=range && fabsf(forward)<=range)) continue;
        /* radar_rotate 0 pins north up, 1 rotates the plot with the view. */
        float x, y;
        if (b->radar_rotate) { x = cx + lateral*(plot_x/range); y = cy - forward*(plot_y/range); }
        else { x = cx + dx*(plot_x/range); y = cy - dz*(plot_y/range); }
        if (p->is_vehicle) {
            if (b->radar_blips == 2) continue;
            if (b->radar_blips == 1) r_fill_ellipse(x, y, 1.9f, 1.9f, style_slot(20));
            else r_fill_ellipse(x, y, 2.6f, 2.6f, style_slot(20));
            continue;
        }
        if (p->is_loot) {
            /* Clutter keeps a dim version of its ESP colour, so a container and a
             * coin stack are still distinguishable on the plot.
             */
            if (b->radar_blips == 2) continue;
            RGBA wc = (p->is_loot >= 20) ? style_world_kind(p->is_loot) : style_loot(p);
            if (p->loot_value == -2) wc = RRGB(90, 90, 90);      /* camera broken  */
            else if (p->loot_value == -3) wc = RRGB(255, 240, 90);/* alarm hacked  */
            r_fill_ellipse(x, y, 1.8f, 1.8f, NX_RGBA(150, wc));
            continue;
        }
        /* Radar keeps two bands only: contacts hostile to the local crew read
         * red, everyone else green. The full role ramp is unreadable at 2 px.
         */
        RGBA color = (p->relationships & (RR_REL_CLAN | RR_REL_PARTY)) ||
                     strcmp(p->role, "robber") != 0 ? style_slot(19) : style_slot(18);
        if (b->hide_local_vehicle && rr_is_local_vehicle(arr, n, p)) continue;
        float ms = (float)(b->radar_marker_size > 0 ? b->radar_marker_size : 3);
        if (p->dead) r_ellipse(x, y, ms + 0.4f, ms + 0.4f, color, 1.2f);   /* knocked: hollow */
        else {
            r_fill_ellipse(x, y, ms + 1.4f, ms + 1.4f, NX_RGBA(220, NX_BG));
            r_fill_ellipse(x, y, ms, ms, color);
        }
    }
}

