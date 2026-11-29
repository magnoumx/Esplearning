/* rr_oof.c - off-screen chevrons for contacts outside the frame.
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

void draw_oof(const RR_PLAYER* arr, int n, const RR_CAMERA* cam,
                     int vw, int vh, const BR_Config* b) {
    if (!b->show_oof || !cam || !cam->valid) return;
    const float lim = b->oof_range > 0 ? (float)b->oof_range / 100.0f : 1e9f;
    const float half_w = (float)vw * 0.5f, half_h = (float)vh * 0.5f;
    const float inset = (float)(b->arrow_inset > 0 ? b->arrow_inset : 26);
    float cxs = half_w, cys = half_h;
    int drawn = 0;
    for (int i = 0; i < n && drawn < 8; ++i) {
        const RR_PLAYER* p = &arr[i];
        if (!p->valid || p->local || p->is_loot || p->is_vehicle) continue;
        if (p->dist > lim) continue;
        if (!role_allowed(p->role, b)) continue;
        if (!rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
        float sx, sy;
        int on = game_w2s(cam, &p->pos, vw, vh, &sx, &sy);
        if (on) continue;                        /* already visible */
        /* Bearing in camera space, then clip the ray onto the frame edge. */
        float dx = p->pos.x - cam->pos.x, dy = p->pos.y - cam->pos.y, dz = p->pos.z - cam->pos.z;
        float x = dx*cam->right.x + dy*cam->right.y + dz*cam->right.z;
        float y = dx*cam->up.x + dy*cam->up.y + dz*cam->up.z;
        float len = sqrtf(x*x + y*y);
        if (len < 1e-3f) continue;
        x /= len; y /= len;
        float scale = fminf((half_w - inset) / (fabsf(x) + 1e-3f),
                            (half_h - inset) / (fabsf(y) + 1e-3f));
        float ex = cxs + x * scale, ey = cys - y * scale;
        float ang = atan2f(y, x);
        float s = (float)(b->arrow_size > 0 ? b->arrow_size : b->oof_size) * 0.5f;
        /* Chevron: two strokes back from the tip along the bearing. */
        float c1x = ex - s * 1.15f * cosf(ang - 0.55f), c1y = ey + s * 1.15f * sinf(ang - 0.55f);
        float c2x = ex - s * 1.15f * cosf(ang + 0.55f), c2y = ey + s * 1.15f * sinf(ang + 0.55f);
        RGBA col = style_player(p);
        gpu_pen(col, 2.0f);
        r_line(c1x, c1y, ex, ey);
        r_line(c2x, c2y, ex, ey);
        char lab[40];
        snprintf(lab, sizeof lab, "%.0fm", p->dist);
        gpu_font((float)(b->esp_font - 2));
        r_text(ex, ey + (y > 0 ? 4.0f : -13.0f), lab, NX_RGBA(200, col), RT_CENTER | RT_OUTLINE);
        ++drawn;
    }
}

