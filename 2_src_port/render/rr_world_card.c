/* rr_world_card.c - one clean badge for every world entity.
 *
 * Layout contract:
 *   [sprite]  TITLE   VALUE
 *             └──── accent rule ────┘
 *
 * The plate is optional and tight. The sprite keeps its native aspect and
 * colours; no box is drawn around it. Text is measured with the same DWrite
 * format the draw uses, so spacing is real rather than guessed.
 */
#include <windows.h>
#include <string.h>
#include <math.h>

#include "gpu.h"
#include "menu_bridge.h"
#include "rr_icons.h"
#include "rr_render.h"
#include "rr_world_card.h"

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static RGBA with_alpha(RGBA c, int alpha_pct) {
    int a = (int)(((c >> 24) & 0xFF) * clampf((float)alpha_pct / 100.0f, 0.0f, 1.0f));
    if (a <= 0) a = 0;
    if (a > 255) a = 255;
    return ((RGBA)a << 24) | (c & 0x00FFFFFFu);
}

static void draw_text(const char* s, float x, float y, RGBA c, int flags, int shadow) {
    if (!s || !*s) return;
    if (shadow >= 2) {
        r_text(x, y, s, c, flags | RT_OUTLINE);
    } else if (shadow == 1) {
        r_text(x + 1.0f, y + 1.0f, s, RARGB(170, 0, 0, 0), flags);
        r_text(x, y, s, c, flags);
    } else {
        r_text(x, y, s, c, flags);
    }
}

void world_card_draw(const WORLD_CARD* c, float cx, float cy,
                     float* out_x, float* out_y, float* out_w, float* out_h) {
    if (out_x) *out_x = cx;
    if (out_y) *out_y = cy;
    if (out_w) *out_w = 0.0f;
    if (out_h) *out_h = 0.0f;
    if (!c) return;

    const char* title = (c->title && c->title[0]) ? c->title : NULL;
    const char* value = (c->value && c->value[0]) ? c->value : NULL;
    int has_text = title || value;
    int has_image = c->image != NULL;
    int has_vector = !has_image && c->vector_kind != ICON_GENERIC;
    int has_icon = has_image || has_vector;

    float title_w = 0.0f, title_h = 0.0f;
    float value_w = 0.0f, value_h = 0.0f;
    if (title) {
        gpu_font_ex((float)c->title_size, c->title_weight);
        title_w = r_text_width(title);
        title_h = r_text_height();
    }
    if (value) {
        gpu_font_ex((float)c->value_size, c->value_weight);
        value_w = r_text_width(value);
        value_h = r_text_height();
    }

    float gap = (float)c->gap;
    if (gap < 0.0f) gap = 0.0f;
    float text_w = title_w + (title && value ? gap : 0.0f) + value_w;
    float text_h = title_h > value_h ? title_h : value_h;

    float icon_h = c->image_height;
    if (icon_h < 1.0f) icon_h = 1.0f;
    float icon_w = icon_h;
    if (has_image && c->image_w > 0.0f && c->image_h > 0.0f)
        icon_w = icon_h * (c->image_w / c->image_h);

    float content_w = (has_icon ? icon_w + (has_text ? gap : 0.0f) : 0.0f) + text_w;
    float content_h = icon_h > text_h ? icon_h : text_h;
    if (content_w <= 0.0f || content_h <= 0.0f) return;

    float pad = (float)c->card_pad;
    if (pad < 0.0f) pad = 0.0f;
    float radius = (float)c->card_radius;
    if (radius < 0.0f) radius = 0.0f;

    float left = cx - content_w * 0.5f;
    float top = cy - content_h * 0.5f;
    float ix = left;
    float iy = cy - icon_h * 0.5f;
    float tx = left + (has_icon ? icon_w + (has_text ? gap : 0.0f) : 0.0f);
    float title_y = cy - (title_h > 0.0f ? title_h * 0.5f : 0.0f);
    float value_y = cy - (value_h > 0.0f ? value_h * 0.5f : 0.0f);

    /* Plate. Tight mode covers the text block; full mode covers the sprite
     * too. Off mode leaves the scene and uses the text shadow/outline. */
    float card_x = left, card_y = top, card_w = content_w, card_h = content_h;
    int draw_card = (c->card_mode != 0) && (c->card_alpha > 0);
    if (draw_card) {
        if (c->card_mode == 1) {
            if (!has_text) draw_card = 0;
            else {
                card_x = tx - pad;
                card_y = cy - text_h * 0.5f - pad;
                card_w = text_w + pad * 2.0f;
                card_h = text_h + pad * 2.0f;
            }
        } else {
            card_x = left - pad;
            card_y = top - pad;
            card_w = content_w + pad * 2.0f;
            card_h = content_h + pad * 2.0f;
        }
    }
    if (draw_card) {
        RGBA plate = with_alpha(c->card_color, c->card_alpha);
        if ((plate >> 24) & 0xFF)
            r_fill_round(card_x, card_y, card_w, card_h, radius, plate);
    }

    float icon_draw_x = ix, icon_draw_y = iy;
    if (has_image) {
        float alpha = clampf(c->image_opacity, 0.0f, 1.0f);
        if (alpha > 0.0f)
            r_image_draw_ex((void*)c->image, ix, iy, icon_w, icon_h, alpha,
                            c->image_tint, c->image_filter);
    } else if (has_vector) {
        float stroke = icon_h > 24.0f ? 1.8f : 1.3f;
        RGBA vc = c->vector_color;
        if (!(vc >> 24)) vc = c->title_color;
        icon_draw(c->vector_kind, ix + icon_w * 0.5f, iy + icon_h * 0.5f,
                  icon_h * 0.42f, vc, stroke);
    }

    if (title) {
        gpu_font_ex((float)c->title_size, c->title_weight);
        draw_text(title, tx, title_y, c->title_color, RT_LEFT, c->text_shadow);
    }
    if (value) {
        gpu_font_ex((float)c->value_size, c->value_weight);
        float vx = tx + title_w + (title ? gap : 0.0f);
        draw_text(value, vx, value_y, c->value_color, RT_LEFT, c->text_shadow);
    }

    if (c->accent_mode != 0 && has_text && c->accent_thickness > 0) {
        float ax = tx;
        float aw = text_w;
        if (c->accent_mode == 2)
            aw *= clampf(c->accent_fill, 0.0f, 1.0f);
        if (aw > 0.0f) {
            float ay = cy + text_h * 0.5f - (float)c->accent_thickness;
            if (ay < top) ay = top;
            RGBA ac = with_alpha(c->accent_color, c->accent_alpha);
            if ((ac >> 24) & 0xFF)
                r_fill(ax, ay, aw, (float)c->accent_thickness, ac);
        }
    }

    /* The outer rect is the union of the plate and the sprite, so collision
     * handling never treats the icon as if it were not there. */
    float ox = draw_card ? card_x : left;
    float oy = draw_card ? card_y : top;
    float oright = draw_card ? card_x + card_w : left + content_w;
    float obottom = draw_card ? card_y + card_h : top + content_h;
    if (has_icon) {
        if (ix < ox) ox = ix;
        if (iy < oy) oy = iy;
        if (ix + icon_w > oright) oright = ix + icon_w;
        if (iy + icon_h > obottom) obottom = iy + icon_h;
    }
    if (out_x) *out_x = ox;
    if (out_y) *out_y = oy;
    if (out_w) *out_w = oright - ox;
    if (out_h) *out_h = obottom - oy;
}


void world_card_measure(const WORLD_CARD* c, float* out_w, float* out_h) {
    if (out_w) *out_w = 0.0f;
    if (out_h) *out_h = 0.0f;
    if (!c) return;
    const char* title = (c->title && c->title[0]) ? c->title : NULL;
    const char* value = (c->value && c->value[0]) ? c->value : NULL;
    int has_text = title || value;
    int has_image = c->image != NULL;
    int has_vector = !has_image && c->vector_kind != ICON_GENERIC;
    int has_icon = has_image || has_vector;
    float title_w = 0.0f, title_h = 0.0f, value_w = 0.0f, value_h = 0.0f;
    if (title) { gpu_font_ex((float)c->title_size, c->title_weight); title_w = r_text_width(title); title_h = r_text_height(); }
    if (value) { gpu_font_ex((float)c->value_size, c->value_weight); value_w = r_text_width(value); value_h = r_text_height(); }
    float gap = (float)c->gap; if (gap < 0.0f) gap = 0.0f;
    float text_w = title_w + (title && value ? gap : 0.0f) + value_w;
    float text_h = title_h > value_h ? title_h : value_h;
    float icon_h = c->image_height;
    if (icon_h < 1.0f) icon_h = 1.0f;
    float icon_w = icon_h;
    if (has_image && c->image_w > 0.0f && c->image_h > 0.0f) icon_w = icon_h * (c->image_w / c->image_h);
    float content_w = (has_icon ? icon_w + (has_text ? gap : 0.0f) : 0.0f) + text_w;
    float content_h = icon_h > text_h ? icon_h : text_h;
    if (content_w <= 0.0f || content_h <= 0.0f) return;
    float pad = (float)c->card_pad; if (pad < 0.0f) pad = 0.0f;
    if (c->card_mode != 0 && c->card_alpha > 0) {
        if (c->card_mode == 1 && has_text) {
            content_w = text_w;
            content_h = text_h;
        }
        content_w += pad * 2.0f;
        content_h += pad * 2.0f;
    }
    if (has_icon) {
        float icon_total = icon_h + (c->card_mode != 0 ? pad * 2.0f : 0.0f);
        if (icon_total > content_h) content_h = icon_total;
    }
    if (out_w) *out_w = content_w;
    if (out_h) *out_h = content_h;
}

void world_card_from_config(WORLD_CARD* c, const BR_Config* b,
                            int text_size, int text_weight,
                            int title_size, int title_weight) {
    if (!c) return;
    memset(c, 0, sizeof *c);
    if (!b) return;
    c->title_size = title_size > 0 ? title_size : text_size;
    c->title_weight = title_weight;
    c->value_size = text_size;
    c->value_weight = text_weight;
    c->title_color = style_contrast(style_slot(6));
    c->value_color = style_slot(21);
    c->accent_color = style_slot(21);
    c->card_color = style_slot(22);
    c->card_mode = b->vehicle_card;
    c->card_alpha = b->vehicle_card_alpha;
    c->card_radius = b->vehicle_card_radius;
    c->card_pad = b->vehicle_card_pad;
    c->gap = b->vehicle_gap;
    c->accent_mode = b->vehicle_accent_bar;
    c->accent_thickness = b->vehicle_accent_thickness;
    c->accent_alpha = b->vehicle_accent_alpha;
    c->accent_fill = 1.0f;
    c->text_shadow = b->text_shadow;
    c->image_filter = b->image_filter;
    c->image_opacity = 1.0f;
    c->vector_kind = ICON_GENERIC;
}
