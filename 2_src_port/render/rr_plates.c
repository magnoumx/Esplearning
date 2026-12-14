/* rr_plates.c - name plate, weapon, range and the state tags.
 * Extracted from rr_draw.c. Text is the most expensive thing the renderer
 * draws, so it lives in one module that can be measured and optimised alone.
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
#include "nexus_theme.h"
#include "rr_render.h"
#include "rr_icons.h"
#include "rr_icon_pack.h"
#include "render/rr_render_internal.h"

/* Small integer formatter used for the #id fallback. */
static void fmt_num(char* out, size_t n, unsigned v, const char* suffix) {
    if (!n) return;
    if (suffix) snprintf(out, n, "%u%s", v, suffix);
    else snprintf(out, n, "%u", v);
}

/* "PREFIXsuffix" without the compiler questioning the format string. */
static void fmt_copy(char* out, size_t n, const char* a, const char* b) {
    if (!n) return;
    if (b && *b) snprintf(out, n, "%s%s", a ? a : "", b);
    else snprintf(out, n, "%s", a ? a : "");
}

void plates_draw(const CONTACT* c, int* plates_drawn) {
    const RR_PLAYER* p = c->p;
    const BR_Config* b = c->b;
    RGBA col = c->col;
    float fx = c->fx, fy = c->fy, hx = c->hx, hy = c->hy;
    float by = c->by, bh = c->bh;
    int vw = c->vw, vh = c->vh;
    (void)fy; (void)vw; (void)vh;

    /* WP-09 priority modes that change what a plate may say. Each mode is a
     * whole-frame policy set from the ESP page, not a per-player flag.
     *   4 merge a lone occupant into the car card
     *   5 unified crew card for 2+ (the vehicle label prints the count)
     *   6 compact beyond 100 m: box only, no card
     *   7 minimal noise while firing: only the target keeps a plate
     */
    const int prio = b->esp_priority;
    if (prio == 4 && !p->local && p->inveh && p->occupants_known && p->occupants == 1) return;
    if (prio == 6 && p->dist > 100.0f) return;
    if (prio == 7 && !p->local && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return;
    const int plate_budget = (prio >= 2) ? 8 : 14;

    /* Plate. Name on the card above the box; range and weapon hang off their
     * own edges so the name never competes with them for width. Text is
     * outline-only, which stays legible over sky, walls and shopfront neon
     * without the old solid black slab.
     */
    /* Plate budget: names are the widest element, so a crowd at one depth
     * turns into a wall of text. Nearest contacts keep their plate, the rest
     * fall back to the box alone; 14 plates fits a 1080p frame.
     */
    if (b->show_name && *plates_drawn < plate_budget &&
        (b->max_distance <= 0 || p->dist <= (float)b->max_distance / 100.0f)) {
        const char* nm = p->local ? "YOU"
                       : p->name[0] ? p->name
                       : 0;
        char idbuf[16];
        if (!nm && p->id) {
            idbuf[0] = '#';
            fmt_num(idbuf + 1, sizeof(idbuf) - 1, (unsigned)p->id, 0);
            nm = idbuf;
        }
        if (nm) {
            const char* rt = 0;
            if (b->show_role_tag) {
                if (p->relationships == (RR_REL_CLAN | RR_REL_POLICE)) rt = "CLAN+PD";
                else if (p->relationships & RR_REL_CLAN) rt = "CLAN";
                else if (p->relationships & RR_REL_POLICE) rt = "POLICE";
                else if (strstr(p->role, "cop")) rt = "COP";
                else if (strstr(p->role, "robber")) rt = "ROBBER";
                else if (strstr(p->role, "hubber") || strstr(p->role, "citizen")) rt = "CIV";
            }
            char who[RR_NAME_MAX + 20];
            if (rt) snprintf(who, sizeof who, "%s  %s", rt, nm);
            else snprintf(who, sizeof who, "%s", nm);
            ++(*plates_drawn);

            /* Scale with distance, but start large: the name is the thing the
             * eye needs first, so far contacts still read. */
            float sz = p->dist > 45.0f ? 14.0f : p->dist > 20.0f ? 15.0f : 16.0f;
            gpu_font(sz);
            float tw = r_text_width(who);
            float th = sz + 3.0f;
            /* Name sits one row higher so the weapon line above the head has
             * room; the plate and weapon never overlap. */
            float lx = fx;
            float ty = label_place(fx, by - th - 4.0f, tw, th, &lx);
            /* Role bar only, no slab behind the text: an outline keeps the
             * glyphs readable and the scene stays visible through them. */
            if (b->name_plate) {
                /* Backplate: a soft ink slab keeps the name legible against
                 * bright walls; the role bar stays as the left accent. */
                r_fill(lx - tw * 0.5f - 5.0f, ty - 1.0f, tw + 10.0f, th + 1.0f,
                       NX_RGBA(150, NX_INK));
                r_fill(lx - tw * 0.5f - 5.0f, ty - 1.0f, 2.0f, th + 1.0f, col);
            }
            r_text(lx - tw * 0.5f, ty, who, style_slot(6), RT_LEFT | RT_OUTLINE);
            /* If the plate was pushed sideways off the box centre, a short
             * tick ties it back to the owner. */
            if (fabsf(lx - fx) > 6.0f) {
                gpu_pen(NX_RGBA(150, col), 1.0f);
                r_line(fx, ty + th, lx, ty + th);
            }
        }
    }
    /* Weapon above the head and range below the feet: both read as belonging
     * to this contact and neither pushes the name off its plate.
     */
    if (b->show_weapon && b->weapon_label >= 1 &&
        (b->max_distance <= 0 || p->dist <= (float)b->max_distance / 100.0f)) {
        if (b->weapon_icons) {
            /* A sprite reads faster than a weapon name. Keep it above the
             * head, but at a size that survives the distance fade. An empty
             * weapon slot is fists, not the generic rifle glyph. */
            /* Weapon glyphs follow the same distance rule as vehicles: a
             * rifle should not cover the target at 10 m nor vanish at 150 m.
             * 45 m falloff keeps the close icon readable and the far one small. */
            float wsize = (float)b->weapon_icon_size * 0.75f /
                          (1.0f + p->dist / 45.0f);
            if (wsize < 6.0f) wsize = 6.0f;
            if (wsize > (float)b->weapon_icon_size * 0.75f)
                wsize = (float)b->weapon_icon_size * 0.75f;
            float wx = fx, wy = label_place(fx, by - wsize * 2.0f - (b->show_name ? 20.0f : 4.0f),
                                            wsize * 2.0f + 8.0f, wsize * 2.0f + 6.0f, &wx);
            ICON_KIND wk = icon_weapon(p->weapon);
            RGBA wcol = style_contrast(style_slot(7));
            if (p->weapon[0]) {
                int drawn = icon_pack_draw(p->weapon, ICON_WEAPON, wx, wy + wsize, wsize, wcol);
                if (!drawn) {
                    /* Weapon ids carry a tier suffix (`cb45_m3`). Retry the
                     * base model, then the generic rifle sprite. */
                    char base[32];
                    size_t bl = 0;
                    while (p->weapon[bl] && bl + 1 < sizeof base) { base[bl] = p->weapon[bl]; ++bl; }
                    base[bl] = 0;
                    char* us = strrchr(base, '_');
                    if (us && us[1] == 'm' && isdigit((unsigned char)us[2])) *us = 0;
                    if (base[0]) drawn = icon_pack_draw(base, ICON_WEAPON, wx, wy + wsize, wsize, wcol);
                }
                if (!drawn) drawn = icon_pack_draw("ui_Rifle", ICON_WEAPON, wx, wy + wsize, wsize, wcol);
                if (!drawn)
                    icon_draw(wk == ICON_GENERIC ? ICON_WEAPON : wk, wx, wy + wsize, wsize, wcol, 1.15f);
            } else if (!icon_pack_draw("ui_MeleeAttack", ICON_MELEE, wx, wy + wsize, wsize, wcol)) {
                icon_draw(ICON_MELEE, wx, wy + wsize, wsize, wcol, 1.15f);
            }
        } else if (p->weapon[0]) {
            char wbuf[24] = "";
            size_t at = 0;
            for (const char* w = p->weapon; *w && *w != '_' && at + 1 < sizeof wbuf; ++w)
                wbuf[at++] = (char)toupper((unsigned char)*w);
            gpu_font(11.0f);
            float ww = r_text_width(wbuf);
            float wx = fx;
            float wy = label_place(fx, by - 15.0f, ww, 11.0f, &wx);
            r_text(wx, wy, wbuf, style_contrast(style_slot(7)), RT_CENTER | RT_OUTLINE);
        }
    }
    if (b->show_distance && p->dist >= 1.0f) {
        char dbuf[12];
        snprintf(dbuf, sizeof dbuf, "%.0fm", p->dist);
        /* Spec: 12 px distance text, muted so the name keeps the hierarchy. */
        gpu_font(12.0f);
        float dw = r_text_width(dbuf);
        float dx2 = fx;
        float dy2 = label_place(fx, by + bh + 3.0f, dw, 13.0f, &dx2);
        r_text(dx2, dy2, dbuf, style_contrast(style_slot(8)), RT_CENTER | RT_OUTLINE);
    }
    if (p->hidden_in_object) {
        gpu_font(11.0f);
        r_text(fx, by - 40.0f,
               p->hidden_in_object == 2 ? "POSSIBLY HIDING" : "HIDING",
               style_slot(12), RT_CENTER | RT_OUTLINE);
    }
    if (p->inveh) {
        char vbuf[32];
        if (p->veh[0]) fmt_copy(vbuf, sizeof(vbuf), "IN ", p->veh);
        else fmt_copy(vbuf, sizeof(vbuf), "IN VEHICLE", 0);
        gpu_font(11.0f);
        r_text(fx, by - 40.0f, vbuf, style_slot(10), RT_CENTER | RT_OUTLINE);
    }
    /* Crouch state rides with the weapon line; the weapon itself is drawn
     * above the head now, so only the state tag remains here. */
    if (b->show_crouch && p->crouch == 1 &&
        (b->max_distance <= 0 || p->dist <= (float)b->max_distance / 100.0f)) {
        gpu_font(9.5f);
        float cw2 = r_text_width("CRCH");
        float cx2 = fx;
        float cy2 = label_place(fx, by + bh + 15.0f, cw2, 11.0f, &cx2);
        r_text(cx2, cy2, "CRCH", style_slot(7), RT_CENTER | RT_OUTLINE);
    }
    if (p->dead) {
        gpu_font(10.0f);
        r_text(fx, by + bh * 0.5f, "DOWN", style_slot(5), RT_CENTER | RT_OUTLINE);
    }
}
