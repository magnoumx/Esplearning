/* rr_esp_stub.c - the minimum of rr_esp.c the renderer needs.
 *
 * rr_draw.c depends on the config singleton, the auth gate and a handful of
 * globals that normally live in rr_esp.c. Pulling in rr_esp.c would drag the
 * reader, the threads and the WebView with it, so the harness links this file
 * instead: no game, no driver, no window loop.
 */
#include <windows.h>
#include <string.h>
#include <math.h>

#include <stdint.h>
#include "menu_bridge.h"
void br_render_test_defaults(BR_Config* b);
void br_render_test_isolate(BR_Config* b, const char* component);
int  br_render_digest_case(const char* component, int scene, int ticks,
                          int w, int h, uint64_t* digest, uint32_t* cmds);
#include "rr_game.h"
#include "rr_render.h"
#include "rr_draw.h"

/* One config, defaults, no file I/O: a test must not depend on CoreRR.cfg. */
static BR_Config g_cfg;

BR_Config* br_get(void) {
    static int once;
    if (!once) {
        once = 1;
        br_render_test_defaults(&g_cfg);
    }
    return &g_cfg;
}

/* Component isolation for the render tests: switch every layer off, then let
 * the caller re-enable exactly the one under test. This is what makes a visual
 * regression attributable - a diff in the box scenario cannot come from loot.
 */
void rr_stub_isolation(const char* component) {
    br_render_test_isolate(br_get(), component);
}

int br_config_load(void) { return 1; }
int  br_config_save(void) { return 1; }
void br_set_menu_visible(int v) { (void)v; }
int  br_start_menu(void) { return 1; }
void br_menu_post(const char* msg) { (void)msg; }


/* Licence gate: the harness is always "licensed", otherwise draw_esp returns
 * immediately and the test would measure an empty frame.
 */
static volatile LONG g_live = 1;

/* Globals the renderer reads for the camera and the aim overlay. */
RR_CAMERA g_rcam;
uint64_t  g_world;
volatile LONG g_aim_sx, g_aim_sy, g_aim_valid;
LONG g_aim_cx, g_aim_cy;

/* The renderer calls these for label placement and hit tests; the harness has no
 * game to ask, so the scene camera IS the camera.
 */
int game_refresh_render_camera(RR_CAMERA* out) { if (out) *out = g_rcam; return 1; }
int  game_snapshot(RR_PLAYER* out, int max, RR_CAMERA* cam) { (void)out; (void)max; (void)cam; return 0; }
uint64_t game_world_addr(void) { return 0; }
int  game_discovery_active(void) { return 0; }

/* Projection, copied from rr_game.c's contract: the harness must project with
 * the same maths the overlay uses, otherwise its "visible" count is fiction.
 */
/* The harness must not own a second projection: it calls the shipped one, so
 * the digest it records describes the pixels the overlay actually draws.
 */
int game_w2s(const RR_CAMERA* cam, const RR_V3* p, int vw, int vh, float* sx, float* sy) {
    return rr_project(cam, p, vw, vh, sx, sy);
}

void game_w2s_many(const RR_CAMERA* cam, const RR_V3* pts, int n, int vw, int vh, float* out) {
    if (!out) return;
    for (int i = 0; i < n; ++i) {
        float x = 0.0f, y = 0.0f;
        if (game_w2s(cam, &pts[i], vw, vh, &x, &y)) { out[2 * i] = x; out[2 * i + 1] = y; }
        else { out[2 * i] = -1e9f; out[2 * i + 1] = -1e9f; }
    }
}

/* The harness runs without a licence cookie, so the shipped gate in draw_esp
 * would return before drawing a single primitive. Returning 1 here is the only
 * way the render tests exercise the renderer instead of an early return; the
 * digest test caught exactly that (commands=0).
 */
int rr_auth_live(void) { return 1; }

/* Harness stubs for the sample-only readers: no game, so "unknown". */
int game_vehicle_trunk_count(uint64_t world, int vehicle_id) { (void)world; (void)vehicle_id; return -1; }
int game_buyer_cash(uint64_t world, int buyer_id) { (void)world; (void)buyer_id; return -1; }
const RR_PLOT_INFO* rr_plot_current(void) { static RR_PLOT_INFO none; return &none; }


void hklogf(const char* fmt, ...) { (void)fmt; }
