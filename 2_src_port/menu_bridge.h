/* menu_bridge.h - Shared integer settings, limits, colors and menu telemetry.
 * BR_SETTINGS is the schema used for declarations, defaults and validation.
 */
#ifndef MENU_BRIDGE_H
#define MENU_BRIDGE_H

#ifdef __cplusplus
extern "C" {
#endif

#define BR_MAGIC 0x57444D31u
#define BR_VERSION 17u
/* 0 default, 1 hostile, 2 police, 3 civilian, 4 self, 5 downed,
 * 6 name, 7 weapon, 8 distance, 9 armor, 10 vehicle, 11 loot,
 * 12 container/door, 13 skeleton, 14 reticle, 15 hp ok, 16 hp warn,
 * 17 hp low, 18 radar hostile, 19 radar friendly, 20 radar object,
 * 21 world accent (distance/rule), 22 card ink (world cards). */
#define BR_COLOR_COUNT 23

/* Shared schema for the WebView, defaults and on-disk settings.
 * Each entry is a field, default, minimum and maximum. */
#define BR_SETTINGS(X) \
    X(enabled, 1, 0, 1) \
    X(streamproof, 1, 0, 1) \
    X(show_box, 1, 0, 1) \
    X(show_skeleton, 1, 0, 1) \
    X(show_name, 1, 0, 1) \
    X(show_armor, 1, 0, 1) \
    X(show_distance, 1, 0, 1) \
    X(show_weapon, 1, 0, 1) \
    X(show_head, 1, 0, 1) \
    X(show_corpse_mark, 0, 0, 1) \
    X(show_knockout, 1, 0, 1) \
    X(show_self, 0, 0, 1) \
    X(show_clan, 1, 0, 1) \
    X(show_police, 1, 0, 1) \
    X(show_party, 1, 0, 1) \
    X(aa_target_party, 0, 0, 1) \
    X(cham_on, 1, 0, 1) \
    X(dist_cop, 0, 0, 2000) \
    X(dist_robber, 0, 0, 2000) \
    X(dist_citizen, 0, 0, 2000) \
    X(max_distance, 35000, 0, 200000) \
    X(skel_distance, 35000, 0, 200000) \
    X(line_w, 1, 1, 4) \
    X(esp_font, 11, 8, 18) \
    X(radar_on, 1, 0, 1) \
    X(radar_range, 150, 25, 500) \
    X(aa_on, 0, 0, 1) \
    X(aa_show_fov, 1, 0, 1) \
    X(aa_fov_px, 150, 30, 600) \
    X(fov_change, 0, 0, 160) \
    X(silent_aim, 0, 0, 1) \
    X(direct_aim, 0, 0, 1) \
    X(silent_hitchance, 80, 5, 100) \
    X(show_target_line, 0, 0, 1) \
    X(aa_key, 0x12, 1, 254) \
    X(hk_overlay, 0x2D, 1, 254) \
    X(hk_menu, 0x70, 1, 254) \
    X(hk_panic, 0x23, 1, 254) \
    X(aa_smooth, 5, 1, 10) \
    X(aa_aim_cal, 100, 10, 2000) \
    X(aa_dist, 0, 0, 1000) \
    X(aa_target_clan, 0, 0, 1) \
    X(aa_target_police, 0, 0, 1) \
    X(aa_multipoint, 0, 0, 1) \
    X(aa_multipoint_scale, 100, 20, 300) \
    X(aa_humanize, 60, 0, 100) \
    X(aa_reaction_ms, 150, 40, 400) \
    X(aa_skill, 60, 0, 100) \
    X(aa_packet_hz, 500, 100, 1000) \
    X(aa_bone, 0, 0, 9) \
    X(aa_los_on, 0, 0, 1) \
    X(aa_closest_first, 0, 0, 1) \
    X(show_loot, 1, 0, 1) \
    X(show_loot_nodes, 1, 0, 1) \
    X(loot_tier_none, 1, 0, 1) \
    X(loot_tier_common, 1, 0, 1) \
    X(loot_tier_uncommon, 1, 0, 1) \
    X(loot_tier_rare, 1, 0, 1) \
    X(loot_tier_epic, 1, 0, 1) \
    X(loot_tier_legendary, 1, 0, 1) \
    X(loot_tier_exotic, 1, 0, 1) \
    X(vehicle_chams, 0, 0, 1) \
    X(show_containers, 0, 0, 1) \
    X(show_doors, 0, 0, 1) \
    X(show_dropped_loot, 0, 0, 1) \
    X(show_vehicle_loot, 0, 0, 1) \
    X(radar_world, 0, 0, 1) \
    X(show_crouch, 0, 0, 1) \
    X(show_health, 1, 0, 1) \
    X(show_vehicle_markers, 1, 0, 1) \
    X(show_vehicle_occupants, 0, 0, 1) \
    X(show_vehicle_speed, 0, 0, 1) \
    /* 0 = text, 1 = icon, 2 = both. Applies to vehicles and ground loot, which
     * are the two categories where an icon carries more than the name alone. */ \
    X(vehicle_label, 1, 0, 2) \
    X(vehicle_icons, 1, 0, 1) \
    X(vehicle_shape, 0, 0, 2) \
    X(vehicle_name, 0, 0, 1) \
    X(vehicle_distance, 1, 0, 1) \
    X(vehicle_name_mode, 0, 0, 2) \
    X(vehicle_icon_size, 48, 16, 160) \
    X(vehicle_icon_opacity, 100, 0, 100) \
    X(vehicle_icon_tint, 0, 0, 2) \
    X(vehicle_icon_falloff, 45, 10, 200) \
    X(vehicle_range, 35000, 500, 100000) \
    X(vehicle_name_size, 16, 8, 24) \
    X(vehicle_name_weight, 2, 0, 2) \
    X(vehicle_distance_size, 15, 8, 24) \
    X(vehicle_distance_weight, 1, 0, 2) \
    X(vehicle_card, 1, 0, 2) \
    X(vehicle_card_alpha, 60, 0, 100) \
    X(vehicle_card_radius, 8, 0, 16) \
    X(vehicle_card_pad, 8, 0, 16) \
    X(vehicle_gap, 12, 0, 24) \
    X(vehicle_accent_bar, 1, 0, 2) \
    X(vehicle_accent_thickness, 2, 1, 4) \
    X(vehicle_accent_alpha, 60, 0, 100) \
    X(car_owner, 0, 0, 1) \
    X(hide_local_vehicle, 1, 0, 1) \
    X(freecam_on, 0, 0, 1) \
    X(freecam_key, 0x46, 1, 254) \
    X(freecam_speed, 40, 5, 400) \
    X(rcs_on, 0, 0, 1) \
    X(rcs_strength, 45, 5, 100) \
    X(loot_label, 0, 0, 2) \
    X(loot_distance, 1, 0, 1) \
    X(world_icon_size, 24, 8, 96) \
    X(world_icon_opacity, 100, 0, 100) \
    X(world_label_size, 12, 8, 20) \
    X(world_label_weight, 1, 0, 2) \
    X(weapon_icon_size, 18, 8, 40) \
    X(weapon_icon_opacity, 100, 0, 100) \
    X(text_shadow, 0, 0, 2) \
    X(image_filter, 0, 0, 1) \
    /* Quality and per-element toggles. Every visual the renderer draws that a
     * user may want gone has a switch here rather than a fixed decision. */ \
    X(box_style, 0, 0, 3) \
    /* Fade the box and name toward the far end of the range: near contacts stay
     * solid, distant ones recede, which is what makes a busy screen readable. */ \
    X(box_fade, 1, 0, 1) \
    /* Line from the bottom of the screen to each contact. */ \
    X(show_snapline, 0, 0, 1) \
    X(snapline_radius, 90, 0, 900) \
    /* Camera wedge on the radar, so the plot matches what the view sees. */ \
    X(radar_cone, 1, 0, 1) \
    X(fade_start, 2500, 0, 200000) \
    X(show_box_fill, 0, 0, 1) \
    X(name_plate, 1, 0, 1) \
    X(show_role_tag, 1, 0, 1) \
    X(show_radar_local, 1, 0, 1) \
    X(skel_style, 0, 0, 2) \
    X(skel_joints, 1, 0, 1) \
    X(health_style, 0, 0, 2) \
    X(health_numbers, 0, 0, 1) \
    X(bar_width, 6, 2, 10) \
    X(bar_opacity, 90, 10, 100) \
    X(show_fps_warn, 1, 0, 1) \
    X(name_distance, 35000, 0, 200000) \
    X(detail_distance, 35000, 0, 200000) \
    X(cham_alpha, 30, 5, 100) \
    /* Master switches. One off cancels the whole subsystem regardless of the
     * individual rows inside it. */ \
    X(master_player, 1, 0, 1) \
    X(master_loot, 1, 0, 1) \
    X(master_world, 1, 0, 1) \
    X(master_radar, 1, 0, 1) \
    X(master_look, 1, 0, 1) \
    X(master_aim, 0, 0, 1) \
    /* Fight mode: player ESP only, world and radar off. Toggled with F3. */ \
    X(fight_mode, 0, 0, 1) \
    X(hk_fight, 0x72, 1, 254) \
    /* 0 name only, 1 weapon only, 2 both. Weapon first when stacked. */ \
    X(weapon_label, 2, 0, 2) \
    X(weapon_icons, 1, 0, 1) \
    X(radar_rotate, 1, 0, 1) \
    X(radar_blips, 1, 0, 2) \
    X(radar_bg, 0, 0, 80) \
    X(radar_x, 0, -2000, 12000) \
    X(radar_y, 0, -2000, 12000) \
    X(radar_marker_size, 3, 1, 8) \
    X(loot_icons, 1, 0, 1) \
    X(show_marker_dot, 1, 0, 1) \
    /* Out-of-view arrows, aimed at the nearest off-screen contacts. */ \
    X(arrow_size, 24, 8, 64) \
    X(arrow_inset, 32, 0, 200) \
    X(show_oof, 1, 0, 1) \
    X(oof_range, 40000, 500, 200000) \
    X(oof_size, 14, 6, 40) \
    /* Role filter: who may be drawn at all. */ \
    X(show_soldier, 1, 0, 1) \
    X(show_prisoner, 1, 0, 1) \
    X(show_citizen, 1, 0, 1) \
    X(show_robber, 1, 0, 1) \
    X(show_cop, 1, 0, 1) \
    /* World marker kinds. */ \
    X(show_cameras, 0, 0, 1) \
    X(show_alarms, 0, 0, 1) \
    X(show_bases, 0, 0, 1) \
    X(show_workbenches, 0, 0, 1) \
    X(show_atms, 0, 0, 1) \
    X(show_bodybags, 0, 0, 1) \
    X(show_storage, 0, 0, 1) \
    X(show_defences, 0, 0, 1) \
    X(show_garages, 0, 0, 1) \
    X(show_growtables, 0, 0, 1) \
    X(show_crypto, 0, 0, 1) \
    X(world_range, 35000, 500, 200000) \
    X(loot_range, 15000, 500, 200000) \
    X(loot_min_value, 0, 0, 100000) \
    X(show_loot_value, 1, 0, 1) \
    X(show_player_list, 0, 0, 1) \
    X(player_list_key, 0x4C, 1, 254) \
    X(player_list_range, 200, 10, 2000) \
    X(instant_loot, 0, 0, 1) \
    X(show_misc_world, 1, 0, 1) \
    X(show_medkits, 1, 0, 1) \
    X(show_cop_boxes, 1, 0, 1) \
    X(show_cash_nodes, 1, 0, 1) \
    X(show_static_loot, 1, 0, 1) \
    X(show_cargo, 1, 0, 1) \
    X(show_buyers, 1, 0, 1) \
    X(show_points, 1, 0, 1) \
    X(hide_empty_containers, 0, 0, 1) \
    /* Aim behaviour beyond the existing smoothing. */ \
    /* 0 normal (moves the view), 1 instant lock, 2 silent (cursor snaps on fire
     * so the shot uses the target without the camera having to settle). */ \
    X(aa_mode, 0, 0, 2) \
    X(hk_silent, 0x71, 1, 254) \
    X(aa_deadzone, 2, 0, 40) \
    X(aa_prediction, 1, 0, 1) \
    X(pred_vehicle, 1, 0, 1) \
    X(pred_camera, 1, 0, 1) \
    X(pred_network_ms, 0, 0, 300) \
    X(pred_scale, 100, 10, 300) \
    X(esp_priority, 0, 0, 7) \
    X(show_hitbox, 0, 0, 1) \
    X(plot_panel, 0, 0, 1) \
    X(plot_key, 0x4B, 1, 254) \
    X(show_vehicle_trunk, 0, 0, 1) \
    X(show_buyer_cash, 1, 0, 1) \
    X(hitbox_style, 0, 0, 1) \
    X(text_outline8, 1, 0, 1) \
    X(no_shake, 0, 0, 1) \
    X(friends_on, 1, 0, 1) \
    X(triggerbot_on, 0, 0, 1) \
    X(trigger_key, 0x05, 1, 254) \
    X(trigger_delay_ms, 60, 0, 500) \
    X(trigger_fov_px, 60, 4, 800) \
    X(trigger_hit_chance, 100, 1, 100) \
    X(trigger_hold, 0, 0, 1) \
    X(aa_target_soldier, 1, 0, 1) \
    X(aa_target_prisoner, 1, 0, 1) \
    X(aa_target_citizen, 0, 0, 1) \
    X(aa_target_robber, 1, 0, 1) \
    X(aa_target_cop, 0, 0, 1) \
    X(show_aim_line, 1, 0, 1) \

typedef struct BR_Config {
    unsigned int magic, version;
#define BR_DECLARE(field, initial, minimum, maximum) int field;
    BR_SETTINGS(BR_DECLARE)
#undef BR_DECLARE
    struct { unsigned char rgb[3]; } color[BR_COLOR_COUNT];

    int menu_open;
    int telem_targets;
    int telem_game_pid;
    int telem_cham_n;
    int telem_los_state; /* 0 off, 1 loading/stale, 2 ready */

#ifdef RR_PORT_DIAGNOSTICS
    int show_vehicles;
#endif
} BR_Config;

/* Unrecognized values use the same no-rarity bucket as the loot renderer. */
static int br_loot_rarity_visible(const BR_Config* config, int rarity) {
    switch (rarity) {
        case 1: return config->loot_tier_common;
        case 2: return config->loot_tier_uncommon;
        case 3: return config->loot_tier_rare;
        case 4: return config->loot_tier_epic;
        case 5: return config->loot_tier_legendary;
        case 6: return config->loot_tier_exotic;
        default: return config->loot_tier_none;
    }
}

BR_Config* br_get(void);
void br_config_reset_defaults(BR_Config* config);
int br_config_set(BR_Config* config, const char* key, int value);
int br_config_save(void);
int br_config_load(void);

int br_config_get(const struct BR_Config* b, const char* key);

/* Table introspection (config_table.c): used by the save loop, the UI and the
 * offline config contract test.
 */
int         br_config_count(void);
const char* br_config_key(int index);
const char* br_config_key_for_offset(size_t offset);
int         br_config_range(const char* key, int* lo, int* hi);
void br_menu_post(const char* msg);
int br_start_menu(void);
int br_start_login(void);
void br_stop_menu(void);
void br_set_menu_visible(int visible);
void br_request_toggle(void);

#ifdef __cplusplus
}
#endif
#endif
