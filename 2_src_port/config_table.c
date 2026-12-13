/* config_table.c - the key -> field table, clamping and master propagation.
 *
 * Extracted from rr_esp.c so the offline harness can exercise every setting
 * without linking the whole Win32 application. Pure: no Windows calls, no
 * globals beyond the table.
 */
#include <stddef.h>
#include <string.h>
#include "menu_bridge.h"
#include "config_keys.h"

typedef struct {
    const char* key;
    size_t offset;
    int minimum, maximum;
} CFG_INT;

/* Key text is packed so no schema word is a plain literal in the image. The
 * decode runs once; the menu sends the same plain keys over the bridge. */
static char g_cfg_key_text[CFG_KEY_COUNT][32];
#define CFG_FIELD(field, initial, minimum, maximum) { 0, offsetof(BR_Config, field), minimum, maximum },
static CFG_INT g_cfg_ints[] = { BR_SETTINGS(CFG_FIELD) };
#undef CFG_FIELD
static int g_cfg_keys_ready;
static void cfg_keys_init(void) {
    if (g_cfg_keys_ready) return;
    for (size_t i = 0; i < CFG_KEY_COUNT; ++i) {
        for (size_t j = 0; j < cfg_key_len[i]; ++j)
            g_cfg_key_text[i][j] = (char)(cfg_key_data[i][j] ^ 0xA5u);
        g_cfg_key_text[i][cfg_key_len[i]] = 0;
        g_cfg_ints[i].key = g_cfg_key_text[i];
    }
    g_cfg_keys_ready = 1;
}
void br_config_reset_defaults(BR_Config* b) {
    if (!b) return;
#define BR_RESET(field, initial, minimum, maximum) b->field = (initial);
    BR_SETTINGS(BR_RESET)
#undef BR_RESET
}

int br_config_set(BR_Config* b, const char* key, int value) {
    cfg_keys_init();
    for (size_t i = 0; i < sizeof(g_cfg_ints) / sizeof(g_cfg_ints[0]); ++i) {
        const CFG_INT* field = &g_cfg_ints[i];
        if (strcmp(key, field->key) != 0) continue;
        if (value < field->minimum) value = field->minimum;
        if (value > field->maximum) value = field->maximum;
        *(int*)((char*)b + field->offset) = value;

        /* Every subsystem has a master switch that gates its children. Turning a
         * child on while its master is off made the switch look dead, so enabling
         * one now enables the master it belongs to. Fight mode suppresses the
         * world, loot and radar groups, so it is cleared too.
         */
        if (value) {
            static const size_t world_children[] = {
                offsetof(BR_Config, show_cameras), offsetof(BR_Config, show_alarms),
                offsetof(BR_Config, show_bases), offsetof(BR_Config, show_workbenches),
                offsetof(BR_Config, show_atms), offsetof(BR_Config, show_bodybags),
                offsetof(BR_Config, show_storage), offsetof(BR_Config, show_defences),
                offsetof(BR_Config, show_garages), offsetof(BR_Config, show_growtables),
                offsetof(BR_Config, show_crypto),                 offsetof(BR_Config, show_vehicle_markers), offsetof(BR_Config, vehicle_chams),
                offsetof(BR_Config, show_vehicle_speed),
                offsetof(BR_Config, show_containers), offsetof(BR_Config, show_doors),
                offsetof(BR_Config, show_dropped_loot), offsetof(BR_Config, show_vehicle_loot),
                offsetof(BR_Config, vehicle_label), offsetof(BR_Config, vehicle_name),
                offsetof(BR_Config, vehicle_distance), offsetof(BR_Config, vehicle_name_mode),
                offsetof(BR_Config, vehicle_icon_size), offsetof(BR_Config, vehicle_icon_opacity),
                offsetof(BR_Config, vehicle_icon_falloff), offsetof(BR_Config, vehicle_range),
                offsetof(BR_Config, vehicle_name_size), offsetof(BR_Config, vehicle_name_weight),
                offsetof(BR_Config, vehicle_distance_size), offsetof(BR_Config, vehicle_distance_weight),
                offsetof(BR_Config, vehicle_card), offsetof(BR_Config, vehicle_card_alpha),
                offsetof(BR_Config, vehicle_card_radius), offsetof(BR_Config, vehicle_card_pad),
                offsetof(BR_Config, vehicle_gap), offsetof(BR_Config, vehicle_accent_bar),
                offsetof(BR_Config, vehicle_accent_thickness), offsetof(BR_Config, vehicle_accent_alpha),
                offsetof(BR_Config, world_range)
            };
            static const size_t loot_children[] = {
                offsetof(BR_Config, show_loot), offsetof(BR_Config, show_loot_nodes),
                offsetof(BR_Config, loot_label), offsetof(BR_Config, loot_min_value),
                offsetof(BR_Config, show_loot_value), offsetof(BR_Config, loot_distance),
                offsetof(BR_Config, world_icon_size), offsetof(BR_Config, world_icon_opacity),
                offsetof(BR_Config, world_label_size), offsetof(BR_Config, world_label_weight),
                offsetof(BR_Config, weapon_icon_size), offsetof(BR_Config, weapon_icon_opacity)
            };
            static const size_t look_children[] = {
                offsetof(BR_Config, show_skeleton), offsetof(BR_Config, cham_on),
                offsetof(BR_Config, cham_alpha)
            };
            static const size_t aim_children[] = {
                offsetof(BR_Config, aa_on), offsetof(BR_Config, aa_mode),
                offsetof(BR_Config, aa_smooth), offsetof(BR_Config, aa_deadzone),
                offsetof(BR_Config, aa_fov_px), offsetof(BR_Config, aa_bone),
                offsetof(BR_Config, aa_humanize), offsetof(BR_Config, aa_reaction_ms),
                offsetof(BR_Config, aa_skill), offsetof(BR_Config, aa_packet_hz)
            };
            static const size_t player_children[] = {
                offsetof(BR_Config, show_box), offsetof(BR_Config, show_box_fill),
                offsetof(BR_Config, show_cop_boxes), offsetof(BR_Config, show_name),
                offsetof(BR_Config, show_distance), offsetof(BR_Config, show_head),
                offsetof(BR_Config, show_health), offsetof(BR_Config, show_armor),
                offsetof(BR_Config, show_weapon), offsetof(BR_Config, show_oof)
            };
            for (size_t k = 0; k < sizeof world_children / sizeof world_children[0]; ++k)
                if (field->offset == world_children[k]) { b->master_world = 1; b->fight_mode = 0; }
            for (size_t k = 0; k < sizeof loot_children / sizeof loot_children[0]; ++k)
                if (field->offset == loot_children[k]) { b->master_loot = 1; b->fight_mode = 0; }
            for (size_t k = 0; k < sizeof look_children / sizeof look_children[0]; ++k)
                if (field->offset == look_children[k]) b->master_look = 1;
            for (size_t k = 0; k < sizeof aim_children / sizeof aim_children[0]; ++k)
                if (field->offset == aim_children[k]) b->master_aim = 1;
            for (size_t k = 0; k < sizeof player_children / sizeof player_children[0]; ++k)
                if (field->offset == player_children[k]) b->master_player = 1;
            if (field->offset == offsetof(BR_Config, radar_on)) { b->master_radar = 1; b->fight_mode = 0; }
        }
        return 1;
    }
    return 0;
}


int br_config_get(const BR_Config* b, const char* key) {
    cfg_keys_init();
    for (size_t i = 0; i < sizeof(g_cfg_ints) / sizeof(g_cfg_ints[0]); ++i)
        if (!strcmp(key, g_cfg_ints[i].key))
            return *(const int*)((const char*)b + g_cfg_ints[i].offset);
    return -1;
}

/* Range of a key, for tests and for the UI to size its controls. Returns 0 when
 * the key is unknown.
 */
int br_config_range(const char* key, int* lo, int* hi) {
    cfg_keys_init();
    for (size_t i = 0; i < sizeof(g_cfg_ints) / sizeof(g_cfg_ints[0]); ++i)
        if (!strcmp(key, g_cfg_ints[i].key)) {
            if (lo) *lo = g_cfg_ints[i].minimum;
            if (hi) *hi = g_cfg_ints[i].maximum;
            return 1;
        }
    return 0;
}

int br_config_count(void) {
    return (int)(sizeof(g_cfg_ints) / sizeof(g_cfg_ints[0]));
}
const char* br_config_key_for_offset(size_t offset) {
    cfg_keys_init();
    for (size_t i = 0; i < sizeof(g_cfg_ints) / sizeof(g_cfg_ints[0]); ++i)
        if (g_cfg_ints[i].offset == offset) return g_cfg_ints[i].key;
    return 0;
}

const char* br_config_key(int index) {
    cfg_keys_init();
    if (index < 0 || index >= br_config_count()) return NULL;
    return g_cfg_ints[index].key;
}
