/* rr_loot.c - carryable and container markers.
 * Extracted from rr_draw.c.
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

void draw_loot(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh) {
    float x, y;
    if (!game_w2s(cam, &p->pos, vw, vh, &x, &y)) return;
    /* Rarity only escalates above Common; Common and Uncommon stay neutral so
     * the rare items are the ones that pull the eye.
     */
    /* Carryables use the rarity ramp; classified props use their category
     * colour so a container, a door and an ATM read differently at a glance.
     */
    RGBA color = (p->is_loot >= 20) ? style_world_kind(p->is_loot) : style_loot(p);
    /* Priority 7: while firing, world labels are noise; keep the marker only. */
    const int prio = br_get()->esp_priority;
    const int minimal = (prio == 7) && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    BR_Config* cfg = br_get();
    /* The glyph follows its own switch, not the label cycle. It used to be
     * suppressed whenever the cycle said "Name only", so turning on icons while
     * keeping names changed nothing on screen.
     */
    int mode = cfg->loot_label;
    int show_icon = cfg->loot_icons ? 1 : 0;
    if (show_icon) {
        /* Fixtures and carried items get their own glyph; a container should
         * not read as a soldier's loot dot.
         */
        ICON_KIND gi = icon_loot(p->name, p->is_loot);
        if (!icon_pack_draw(p->name, gi, x, y, 7.0f, color))
            icon_draw(gi, x, y, 6.0f, color, 1.3f);
    }
    if (mode == 1 && show_icon) return;   /* icon only */
    if (minimal) return;
    if (mode == 1) mode = 0;              /* icon-only but icons off: show the name */

    /* Label only what a player can act on: drop the "Node:" prefix and the
     * rarity word once the colour already says it.
     */
    const char* name = p->name[0] ? p->name : "Loot";
    if (!strncmp(name, "Node:", 5)) name += 5;
    else if (!strncmp(name, "Container:", 10)) name += 10;
    while (*name == ' ') ++name;
    char cashbuf[24] = "";
    if (cfg->show_buyer_cash && p->is_loot == 38) {
        int cash = game_buyer_cash(game_world_addr(), p->id);
        if (cash > 0) snprintf(cashbuf, sizeof cashbuf, "$%d  ", cash);
    }
    char label[RR_NAME_MAX + 32];
    char val[16] = "";
    if (cfg->show_loot_value && p->loot_value > 0)
        snprintf(val, sizeof val, "  $%d", p->loot_value);
    if (p->dist >= 1.0f) snprintf(label, sizeof label, "%s%.32s%s  %.0fm", cashbuf, name, val, p->dist);
    else snprintf(label, sizeof label, "%s%.32s%s", cashbuf, name, val);
    {
        BR_Config* cfg2 = br_get();
        gpu_font((float)(cfg2->esp_font > 0 ? cfg2->esp_font : 11));
    }
    float lw = r_text_width(label);
    float th = r_text_height();
    float lx3 = x;
    float ly = label_place(x, y + (mode == 0 ? 5.0f : 7.0f), lw + 10.0f, th + 4.0f, &lx3);
    r_fill(lx3 - 5.0f, ly - 2.0f, lw + 10.0f, th + 4.0f, RARGB(158, 8, 12, 16));
    r_fill(lx3 - 5.0f, ly - 2.0f, 2.0f, th + 4.0f, color);
    r_text(lx3, ly, label, style_contrast(style_slot(6)), RT_CENTER | RT_OUTLINE);
}

/* Off-screen arrows. Contacts outside the view get a chevron pinned to a
 * screen edge, aimed along their true bearing, so a target behind the camera is
 * still findable. Only the nearest few are drawn: a full ring is noise.
 */
/* Label de-confliction. Two contacts side by side otherwise print on top of each
 * other and neither can be read. Each placed label claims its rect; a later one
 * is pushed up in 15 px steps until it fits. Bounded and reset per frame.
 */
