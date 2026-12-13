/* rr_boxes.c - box, health, head marker, snapline and corpse cross.
 * Extracted from rr_draw.c. The contact is resolved by the orchestrator so
 * every layer shares one projection and one colour.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "gpu.h"
#include "menu_bridge.h"
#include "rr_game.h"
#include "rr_draw.h"
#include "nexus_theme.h"
#include "rr_render.h"
#include "render/rr_render_internal.h"

static void draw_box(float x, float y, float w, float h, RGBA col, float stroke,
                     int style, int fill) {
    float l = x, t = y, r = x + w, b = y + h;
    float cx = w * 0.24f;
    float cy = h * 0.20f;
    if (cx > 16.0f) cx = 16.0f;
    if (cy > 16.0f) cy = 16.0f;
    if (cx < 3) cx = 3;
    if (cy < 3) cy = 3;

    if (fill) r_fill(l, t, w, h, NX_RGBA(22, col));

    if (style == 2 || style == 1) {
        gpu_pen(NX_RGBA(style == 2 ? 200 : 110, col), style == 2 ? stroke : 1.0f);
        r_line(l, t, r, t);
        r_line(l, b, r, b);
        r_line(l, t, l, b);
        r_line(r, t, r, b);
    }
    if (style == 2) return;

    /* Design sheet: corner brackets read best at a consistent 2 px stroke;
     * thinner vanishes against bright skies, thicker blobs at distance. */
    float corner_stroke = stroke < 1.6f ? 2.0f : stroke;
    /* Two-tone corners: a translucent ink pass one pixel outside the
     * coloured brackets keeps them readable on snow, sand and neon. */
    if (style != 3) {
        gpu_pen(NX_RGBA(165, NX_INK), corner_stroke);
        float ol = l - 1.0f, ot = t - 1.0f, orr = r + 1.0f, ob = b + 1.0f;
        r_line(ol, ot, ol + cx, ot); r_line(ol, ot, ol, ot + cy);
        r_line(orr, ot, orr - cx, ot); r_line(orr, ot, orr, ot + cy);
        r_line(ol, ob, ol + cx, ob); r_line(ol, ob, ol, ob - cy);
        r_line(orr, ob, orr - cx, ob); r_line(orr, ob, orr, ob - cy);
    }
    gpu_pen(col, corner_stroke);
    if (style == 3) {
        /* Side brackets: two vertical runs per side, no horizontal ticks. */
        float seg = h * 0.34f;
        r_line(l, t, l, t + seg);
        r_line(l, b, l, b - seg);
        r_line(r, t, r, t + seg);
        r_line(r, b, r, b - seg);
        return;
    }
    r_line(l, t, l + cx, t);
    r_line(l, t, l, t + cy);
    r_line(r, t, r - cx, t);
    r_line(r, t, r, t + cy);
    r_line(l, b, l + cx, b);
    r_line(l, b, l, b - cy);
    r_line(r, b, r - cx, b);
    r_line(r, b, r, b - cy);
}

void boxes_draw(const CONTACT* c, int vw, int vh) {
    const RR_PLAYER* p = c->p;
    const BR_Config* b = c->b;
    RGBA col = c->col;
    float bx = c->bx, by = c->by, bw = c->bw, bh = c->bh;
    float fx = c->fx, fy = c->fy, hx = c->hx, hy = c->hy;
    float line_w = c->line_w;

    if (p->dead && b->show_corpse_mark) {
        /* Corpse: a flat cross on the ground where the body lies, sized
         * by distance so it reads as a position rather than a marker in
         * the air.
         */
        float cs = fmaxf(6.0f, 26.0f - p->dist * 0.05f);
        gpu_pen(NX_RGBA(190, col), 1.4f);
        r_line(bx + bw * 0.5f - cs, by + bh, bx + bw * 0.5f + cs, by + bh + cs * 2.0f);
        r_line(bx + bw * 0.5f + cs, by + bh, bx + bw * 0.5f - cs, by + bh + cs * 2.0f);
    }
    if (b->show_snapline) {
        /* The line starts at the bottom edge, but is clamped into a circle
         * around the crosshair so a target dead ahead does not get a line
         * that crosses the whole screen.
         */
        float ox = (float)vw * 0.5f, oy = (float)vh;
        float dx = ox - (bx + bw * 0.5f), dy = oy - (by + bh);
        float dist = sqrtf(dx * dx + dy * dy);
        float limit = (float)(b->snapline_radius > 0 ? b->snapline_radius : 90);
        if (dist > limit && dist > 1.0f) {
            ox = bx + bw * 0.5f + dx / dist * limit;
            oy = by + bh + dy / dist * limit;
        }
        gpu_pen(NX_RGBA(120, col), line_w);
        r_line(ox, oy, bx + bw * 0.5f, by + bh);
    }
    if (b->show_box) {
        draw_box(bx, by, bw, bh, col, line_w, b->box_style, b->show_box_fill);
    }
    /* Health. Three readings of the same value:
     *   0 rail on the left edge, 1 bar under the box, 2 segmented pips.
     * The hue carries the state so the digits only confirm it.
     */
    int hp = rr_health_pct(p);
    if (b->show_health && hp >= 0 && bh > 6.0f) {
        RGBA fill = hp > 60 ? style_slot(15)
                  : hp > 30 ? style_slot(16)
                            : style_slot(17);
        if (b->health_style == 1) {
            float hbw = bw, hbh = 3.0f, hby = by + bh + 2.0f;
            r_fill(bx, hby, hbw, hbh, NX_RGBA(120, NX_INK));
            r_fill(bx, hby, hbw * (float)hp / 100.0f, hbh, fill);
        } else if (b->health_style == 2) {
            /* Pips: ten fixed segments, so a glance reads the tier without
             * comparing tick lengths. */
            const int pips = 10;
            float pw = bw / (float)pips;
            int lit = (hp * pips + 99) / 100;
            for (int k = 0; k < pips; ++k) {
                float px = bx + (float)k * pw;
                float wseg = pw > 2.0f ? pw - 1.4f : pw;
                r_fill(px, by + bh + 2.0f, wseg, 2.5f,
                       k < lit ? fill : NX_RGBA(120, NX_INK));
            }
        } else {
            /* Full-height left health rail and right armor rail, no numbers.
             * Both use the same width and bounding-box span so the pair reads
             * as one clean silhouette. */
            float barw = (float)b->bar_width;
            if (barw < 2.0f) barw = 2.0f;
            if (barw > 10.0f) barw = 10.0f;
            unsigned a = (unsigned)(b->bar_opacity * 255 / 100);
            RGBA track = NX_RGBA(a > 120 ? (a / 2) : 60, NX_INK);
            RGBA hfill = (fill & 0x00FFFFFFu) | (a << 24);
            float hx = bx - barw - 4.0f;
            float filled = bh * (float)hp / 100.0f;
            r_fill(hx, by, barw, bh, track);
            r_fill(hx, by + bh - filled, barw, filled, hfill);
            int ar = rr_armor_pct(p);
            if (b->show_armor && ar >= 0) {
                RGBA afill = style_slot(9);
                afill = (afill & 0x00FFFFFFu) | (a << 24);
                float ax = bx + bw + 4.0f;
                float afilled = bh * (float)ar / 100.0f;
                r_fill(ax, by, barw, bh, track);
                r_fill(ax, by + bh - afilled, barw, afilled, afill);
            }
            if (b->health_numbers && bw > 26.0f) {
                char hbuf[8];
                int shown = p->health;
                if (p->max_health > 0 && shown > p->max_health) shown = p->max_health;
                snprintf(hbuf, sizeof hbuf, "%d", shown);
                gpu_font(9.0f);
                r_text(hx - 2.0f, by + bh * 0.5f - 4.5f, hbuf, hfill, RT_RIGHT | RT_OUTLINE);
            }
        }
    }
    if (b->show_head) {
        /* Clamp the head-dot radius so nearby players do not produce oversized
         * markers.
         */
        float r = bw * 0.11f;
        if (r < 2.0f) r = 2.0f;
        if (r > 9.0f) r = 9.0f;
        if (b->show_marker_dot) r_fill_ellipse(hx, hy, r, r, col);
    }
}
