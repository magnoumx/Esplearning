/* config_table.c - the key -> field table, clamping and master propagation.
 *
 * Extracted from rr_esp.c so the offline harness can exercise every setting
 * without linking the whole Win32 application. Pure: no Windows calls, no
 * globals beyond the table.
 */
#include <stddef.h>
#include <string.h>
#include "menu_bridge.h"

typedef struct {
    const char* key;
    size_t offset;
    int minimum, maximum;
} CFG_INT;

#define CFG_FIELD(field, initial, minimum, maximum) { #field, offsetof(BR_Config, field), minimum, maximum },
static const CFG_INT g_cfg_ints[] = { BR_SETTINGS(CFG_FIELD) };
#undef CFG_FIELD

int br_config_set(BR_Config* b, const char* key, int value) {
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
            static const char* const world_children[] = {
                "show_cameras", "show_alarms", "show_bases", "show_workbenches", "show_atms",
                "show_bodybags", "show_storage", "show_defences", "show_garages",
                "show_growtables", "show_crypto", "show_vehicle_markers", "vehicle_chams",
                "show_containers", "show_doors", "show_dropped_loot", "show_vehicle_loot",
                "vehicle_label", "world_range"
            };
            static const char* const loot_children[] = {
                "show_loot", "show_loot_nodes", "loot_label", "loot_min_value", "show_loot_value"
            };
            static const char* const look_children[] = { "show_skeleton", "cham_on", "cham_alpha" };
            static const char* const aim_children[] = {
                "aa_on", "aa_mode", "aa_smooth", "aa_deadzone", "aa_fov_px", "aa_bone"
            };
            int is_player = !strncmp(field->key, "show_", 5) && strstr(field->key, "box") ;
            for (size_t k = 0; k < sizeof world_children / sizeof world_children[0]; ++k)
                if (!strcmp(field->key, world_children[k])) { b->master_world = 1; b->fight_mode = 0; }
            for (size_t k = 0; k < sizeof loot_children / sizeof loot_children[0]; ++k)
                if (!strcmp(field->key, loot_children[k])) { b->master_loot = 1; b->fight_mode = 0; }
            for (size_t k = 0; k < sizeof look_children / sizeof look_children[0]; ++k)
                if (!strcmp(field->key, look_children[k])) b->master_look = 1;
            for (size_t k = 0; k < sizeof aim_children / sizeof aim_children[0]; ++k)
                if (!strcmp(field->key, aim_children[k])) b->master_aim = 1;
            if (!strcmp(field->key, "radar_on")) { b->master_radar = 1; b->fight_mode = 0; }
            if (is_player) b->master_player = 1;
            if (!strcmp(field->key, "show_box") || !strcmp(field->key, "show_name") ||
                !strcmp(field->key, "show_distance") || !strcmp(field->key, "show_head") ||
                !strcmp(field->key, "show_health") || !strcmp(field->key, "show_armor") ||
                !strcmp(field->key, "show_weapon") || !strcmp(field->key, "show_oof"))
                b->master_player = 1;
        }
        return 1;
    }
    return 0;
}


int br_config_get(const BR_Config* b, const char* key) {
    for (size_t i = 0; i < sizeof(g_cfg_ints) / sizeof(g_cfg_ints[0]); ++i)
        if (!strcmp(key, g_cfg_ints[i].key))
            return *(const int*)((const char*)b + g_cfg_ints[i].offset);
    return -1;
}

/* Range of a key, for tests and for the UI to size its controls. Returns 0 when
 * the key is unknown.
 */
int br_config_range(const char* key, int* lo, int* hi) {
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
const char* br_config_key(int index) {
    if (index < 0 || index >= br_config_count()) return NULL;
    return g_cfg_ints[index].key;
}
