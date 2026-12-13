/* rr_loot.c - carryable and container markers.
 *
 * Loot uses the same card engine as vehicles: one sprite cell, one title, one
 * optional distance and the shared accent rule. The old per-row backplate and
 * category bar are gone; rarity still colours the icon and title.
 */
#include "rr_icon_pack.h"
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
#include "rr_world_card.h"

void draw_loot(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh) {
    if (!p || !cam) return;
    float x = 0.0f, y = 0.0f;
    if (!game_w2s(cam, &p->pos, vw, vh, &x, &y)) return;

    BR_Config* cfg = br_get();
    if (!cfg) return;
    RGBA color = (p->is_loot >= 20) ? style_world_kind(p->is_loot) : style_loot(p);
    const int prio = cfg->esp_priority;
    const int minimal = (prio == 7) && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;

    int mode = cfg->loot_label;
    int show_icon = cfg->loot_icons && mode != 0;
    if (mode == 1 && !show_icon) mode = 0;
    int show_text = mode != 1;
    int show_dist = cfg->loot_distance && p->dist >= 1.0f;
    if (!show_icon && !show_text) return;

    ICON_KIND gi = icon_loot(p->name, p->is_loot);
    void* image = NULL;
    float iw = 0.0f, ih = 0.0f;
    if (show_icon) {
        image = icon_pack_image(p->name, gi, &iw, &ih);
        if (!image) icon_pack_image("ui_LootMoney", gi, &iw, &ih);
    }

    if (mode == 1 || minimal) {
        float h = (float)cfg->world_icon_size / (1.0f + p->dist / 45.0f);
        if (h < 8.0f) h = 8.0f;
        float w = image && ih > 0.0f ? h * (iw / ih) : h;
        float alpha = (float)cfg->world_icon_opacity / 100.0f;
        if (image) {
            r_image_draw_ex(image, x - w * 0.5f, y - h * 0.5f, w, h, alpha,
                            0, cfg->image_filter);
        } else {
            icon_draw(gi, x, y, h * 0.42f, color, 1.3f);
        }
        if (show_dist && !minimal) {
            char val[24];
            snprintf(val, sizeof val, "%.0f m", p->dist);
            gpu_font_ex((float)cfg->world_label_size, cfg->world_label_weight);
            float tw = r_text_width(val);
            r_text(x - tw * 0.5f, y + h * 0.5f + 4.0f, val, style_slot(21), RT_OUTLINE);
        }
        return;
    }

    const char* name = p->name[0] ? p->name : "Loot";
    if (!strncmp(name, "Node:", 5)) name += 5;
    else if (!strncmp(name, "Container:", 10)) name += 10;
    while (*name == ' ') ++name;

    char title[RR_NAME_MAX + 40];
    char cash[24] = "";
    if (cfg->show_buyer_cash && p->is_loot == 38) {
        int amount = game_buyer_cash(game_world_addr(), p->id);
        if (amount > 0) snprintf(cash, sizeof cash, "$%d  ", amount);
    }
    if (cfg->show_loot_value && p->loot_value > 0)
        snprintf(title, sizeof title, "%s%.32s  $%d", cash, name, p->loot_value);
    else
        snprintf(title, sizeof title, "%s%.32s", cash, name);

    char value[24] = "";
    if (show_dist) snprintf(value, sizeof value, "%.0f m", p->dist);

    WORLD_CARD card;
    world_card_from_config(&card, cfg, cfg->world_label_size, cfg->world_label_weight,
                           cfg->world_label_size, cfg->world_label_weight);
    card.image = image;
    card.image_w = iw;
    card.image_h = ih;
    card.image_height = (float)cfg->world_icon_size / (1.0f + p->dist / 45.0f);
    if (card.image_height < 8.0f) card.image_height = 8.0f;
    card.image_opacity = (float)cfg->world_icon_opacity / 100.0f;
    card.image_tint = 0;
    card.vector_kind = show_icon ? gi : ICON_GENERIC;
    card.vector_color = color;
    card.title = title;
    card.value = value[0] ? value : NULL;
    card.title_color = style_contrast(color);
    card.value_color = style_slot(21);
    card.accent_color = color;
    card.accent_fill = 1.0f;
    float mw = 0.0f, mh = 0.0f;
    world_card_measure(&card, &mw, &mh);
    float cx = x, cy = y + 16.0f;
    if (mw > 0.0f && mh > 0.0f) {
        float left = x;
        float top = label_place(x, cy - mh * 0.5f, mw, mh, &left);
        cx = left + mw * 0.5f;
        cy = top + mh * 0.5f;
    }
    float ox = x, oy = y, ow = 0.0f, oh = 0.0f;
    world_card_draw(&card, cx, cy, &ox, &oy, &ow, &oh);
    (void)ox; (void)oy; (void)ow; (void)oh;
}
