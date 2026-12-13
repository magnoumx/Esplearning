/* rr_test_config.c - the one configuration the render tests run under.
 *
 * Both the offline harness and the shipped self-test draw a frame with this
 * configuration, so the recorded digests in render_digests.txt describe one
 * image rather than two. If this function changes, both producers change
 * together and the table must be regenerated once, not reconciled twice.
 */
#include <string.h>
#include <stdlib.h>
#include "menu_bridge.h"
#include "gpu.h"
#include "rr_game.h"
#include "rr_draw.h"
#include "rr_scene.h"
#include "rr_icon_pack.h"
#include "nx_str.h"

void br_render_test_defaults(BR_Config* b) {
    if (!b) return;
    /* Digests and goldens describe the vector glyph build. */
    icon_pack_enable(0);
    /* Opt-in for manual icon checks: NX_ICONS=1 keeps the pack on. */
    { const char* e = getenv("NX_ICONS"); if (e && *e && *e != '0') icon_pack_enable(1); }
    memset(b, 0, sizeof(*b));
    /* The overlay initializes its palette in menu_webview.cpp; the harness
     * links a stub instead, so it must seed the same values or every text
     * colour reads as black and the visual tests lie. */
    static const unsigned char pal[BR_COLOR_COUNT][3] = {
        { 96,176,255},{255, 86, 86},{ 86,160,255},{110,255,175},
        {255,213,102},{160,166,175},{255,255,255},{214,226,240},
        {178,192,208},{160,190,255},{190,170,255},{255,209,102},
        {205,214,224},{186,134,255},{197,167,255},
        {110,230,140},{255,196, 84},{255, 96, 96},
        {255, 86, 86},{120,255,140},{220,232,255},
        {  0,230,118},{ 11, 15, 20},
    };
    for (int i = 0; i < BR_COLOR_COUNT; ++i) {
        b->color[i].rgb[0] = pal[i][0];
        b->color[i].rgb[1] = pal[i][1];
        b->color[i].rgb[2] = pal[i][2];
    }
#define X(field, initial, minimum, maximum) b->field = (initial);
    BR_SETTINGS(X)
#undef X
    /* A representative frame: every layer on, at a distance that keeps the
     * scene's contacts inside the frustum.
     */
    b->enabled = 1;
    b->master_player = b->master_world = b->master_loot = 1;
    b->master_radar = b->master_look = 1;
    b->show_box = b->show_skeleton = b->show_name = 1;
    b->show_distance = b->show_weapon = b->show_armor = 1;
    b->show_health = b->show_head = b->radar_on = 1;
    b->show_loot = b->show_containers = b->show_doors = 1;
    b->show_vehicle_markers = 1;
    b->vehicle_shape = 0;
    b->vehicle_label = 2;
    b->vehicle_name = 1;
    b->vehicle_distance = 1;
    b->line_w = 1;
    b->max_distance = 30000;
    b->skel_distance = 15000;
    b->radar_range = 150;
    b->esp_font = 11;
    b->show_snapline = 0;
    b->show_oof = 1;
    b->show_corpse_mark = 1;
    b->show_knockout = 1;
}

void br_render_test_isolate(BR_Config* b, const char* component) {
    if (!b) return;
    b->master_player = b->master_world = b->master_loot = 0;
    b->master_radar = b->master_look = 0;
    b->show_box = b->show_skeleton = b->show_name = 0;
    b->show_distance = b->show_weapon = b->show_armor = b->show_health = 0;
    b->show_head = b->radar_on = b->show_loot = 0;
    b->show_containers = b->show_doors = b->show_vehicle_markers = 0;
    b->show_oof = 0;
    if (!component || !*component || strcmp(component, "all") == 0) {
        b->master_player = b->master_world = b->master_loot = 1;
        b->master_radar = b->master_look = 1;
        b->show_box = b->show_skeleton = b->show_name = 1;
        b->show_distance = b->show_weapon = b->show_armor = b->show_health = 1;
        b->show_head = b->radar_on = b->show_loot = 1;
        b->show_containers = b->show_doors = b->show_vehicle_markers = 1;
        return;
    }
    b->master_player = 1;
    if (!strcmp(component, "b0xes") || !strcmp(component, nx_join2("b","oxes"))) { b->show_box = 1; }
    else if (!strcmp(component, "skeleton"))  { b->master_look = 1; b->show_skeleton = 1; }
    else if (!strcmp(component, "labels"))    { b->show_name = b->show_distance = b->show_weapon = b->show_armor = b->show_health = 1; }
    else if (!strcmp(component, "head"))      { b->show_head = 1; }
    else if (!strcmp(component, "oof"))       { b->show_oof = 1; }
    else if (!strcmp(component, "r4dar") || !strcmp(component, nx_join2("r","adar"))) { b->master_radar = 1; b->radar_on = 1; }
    else if (!strcmp(component, "loot"))      { b->master_loot = 1; b->show_loot = 1; }
    else if (!strcmp(component, "world")) {
        /* Containers and doors (kinds 3 and 4) are props but live under the
         * loot master in the shipped gate, so both masters come on here. That
         * split is a finding, not a harness quirk: show_containers is a world
         * prop gated by master_loot.
         */
        b->master_world = 1; b->master_loot = 1;
        b->show_containers = b->show_doors = b->show_loot_nodes = 1;
        b->show_cameras = b->show_alarms = b->show_atms = b->show_storage = b->show_crypto = 1;
        b->world_range = 0;
    }
    else if (!strcmp(component, "vehicles"))  { b->master_world = 1; b->show_vehicle_markers = 1; }
}


/* One case, shared by the offline harness and the shipped self-test, so the
 * two cannot drift in ticks, size, camera or buffer reuse. Returns the number
 * of entities drawn on the last tick.
 */
/* Per-tick digests: when two binaries disagree, the first differing tick says
 * whether the difference is a threshold crossing or a constant factor.
 */
static uint64_t g_tick_digest[64];
static const char* g_dump_path;
static const char* g_png_dir;
static char g_dump_case_path[512];

void br_render_digest_set_dump(const char* path) { g_dump_path = path; }
void br_render_digest_set_png(const char* dir) { g_png_dir = dir; }

uint64_t br_render_tick_digest(int tick) {
    if (tick < 0 || tick >= 64) return 0;
    return g_tick_digest[tick];
}

int br_render_digest_case(const char* component, SCENE_ID scene, int ticks,
                          int w, int h, uint64_t* digest, uint32_t* cmds) {
    static RR_PLAYER players[RR_MAX_PLAYERS];
    static RR_CAMERA cam;
    BR_Config* b = br_get();
    if (!b || ticks <= 0) return 0;
    br_render_test_defaults(b);
    br_render_test_isolate(b, component);
    memset(players, 0, sizeof players);
    memset(&cam, 0, sizeof cam);
    /* Pin the wall-clock animations so the digest and the golden image are
     * properties of the code, not of the minute the test ran. */
    draw_pin_anim_ms(1000u);
    gpu_digest_reset();
    {
        /* Set RR_DIGEST_DUMP=<file> to write the command stream; used to diff
         * two binaries that disagree. The env var keeps it out of normal runs.
         */
        const char* dump = g_dump_path ? g_dump_path : getenv("RR_DIGEST_DUMP");
        if (dump && *dump) {
            /* One file per component, or the ten cases overwrite each other. */
            char path[512];
            snprintf(path, sizeof path, "%s-%s.txt", dump, component ? component : "all");
            gpu_digest_dump(path);
            snprintf(g_dump_case_path, sizeof g_dump_case_path, "%s", path);
        }
    }
    int n = 0;
    for (int tick = 0; tick < ticks; ++tick) {
        SCENE_INPUT in = { 0 };
        in.id = scene;
        in.tick = (uint32_t)tick;
        in.fps = 60;
        in.fov = 70.0f;
        in.width = w;
        in.height = h;
        n = scene_build(&in, players, RR_MAX_PLAYERS, &cam);
        gpu_begin();
        draw_esp(players, n, &cam, w, h);
        if (tick < 64) g_tick_digest[tick] = gpu_digest_value();
    }
    if (g_png_dir && g_png_dir[0]) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s-%s.png", g_png_dir,
                 component ? component : "all", scene == SCENE_WORLD ? "world" :
                 scene == SCENE_VEHICLES ? "vehicles" : "crowd");
        gpu_capture(path);
    }
    gpu_digest_dump(NULL);
    if (digest) *digest = gpu_digest_value();
    if (cmds) *cmds = gpu_digest_commands();
    gpu_digest_off();
    return n;
}
