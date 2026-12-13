/* scene_test.c - offline renderer harness (Phase 1).
 *
 * Links the real renderer (rr_draw.c, rr_icons.c, gpu.cpp) and the real scene
 * library, with no game, no driver and no WebView. It walks a scene over N
 * ticks and reports frame statistics, so a visual change can be measured
 * instead of eyeballed.
 *
 * Usage:
 *   scene_test.exe --scene=<name> --ticks=120 --fps=60 --replay=<mode> [--csv=out.csv]
 *
 * Build: 2_src_port/build_scene_test.bat
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "gpu.h"
#include "rr_game.h"
#include "rr_draw.h"
#include "menu_bridge.h"
#include "rr_scene.h"
#include "rr_replay.h"
#include "rr_frame.h"
#include "rr_render.h"
#include "rr_icon_pack.h"
void br_render_test_defaults(BR_Config* b);

static int cmp_double(const void* a, const void* b) {
    double x = *(const double*)a, y = *(const double*)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

typedef struct {
    int frames;
    int dropped;
    int repeated;
    int out_of_order;
    double draw_ms_sum;
    double draw_ms_max;
    int projected;      /* entities that landed on screen */
    int culled;
    int dirty_frames;   /* frames whose content changed */
} STATS;

/* Projects one point with the same maths the renderer uses, so the harness can
 * count how many entities were visible without reaching into rr_draw internals.
 */
static int scene_world_to_screen(const RR_CAMERA* cam, RR_V3 p, int vw, int vh,
                                 float* sx, float* sy) {
    float dx = p.x - cam->pos.x, dy = p.y - cam->pos.y, dz = p.z - cam->pos.z;
    float cx = dx * cam->right.x + dy * cam->right.y + dz * cam->right.z;
    float cy = dx * cam->up.x + dy * cam->up.y + dz * cam->up.z;
    float cz = dx * cam->fwd.x + dy * cam->fwd.y + dz * cam->fwd.z;
    if (cz <= 0.05f) return 0;
    float f = (float)vh * 0.5f / tanf(cam->fov * 3.14159265f / 360.0f);
    *sx = (float)vw * 0.5f + cx * f / cz;
    *sy = (float)vh * 0.5f - cy * f / cz;
    return *sx >= 0 && *sy >= 0 && *sx < (float)vw && *sy < (float)vh;
}

static unsigned long long scene_signature(const RR_PLAYER* players, int n, const RR_CAMERA* cam) {
    unsigned long long h = 1469598103934665603ull;
    const unsigned char* p = (const unsigned char*)cam;
    for (size_t i = 0; i < sizeof(RR_CAMERA); ++i) { h ^= p[i]; h *= 1099511628211ull; }
    for (int i = 0; i < n; ++i) {
        const unsigned char* q = (const unsigned char*)&players[i].pos;
        for (size_t k = 0; k < sizeof(RR_V3); ++k) { h ^= q[k]; h *= 1099511628211ull; }
    }
    h ^= (unsigned)n; h *= 1099511628211ull;
    return h;
}

/* Wall-clock pacing: the scene content is a pure function of the tick, so
 * pacing changes when a frame arrives, never what it contains. Used to produce
 * the 30/60/120/144 Hz reference streams without a game.
 */
static void pace_wait(LARGE_INTEGER start, LARGE_INTEGER freq, int fps, int tick) {
    if (fps <= 0) return;
    double target = (double)(tick + 1) * (double)freq.QuadPart / (double)fps;
    LARGE_INTEGER now;
    for (;;) {
        QueryPerformanceCounter(&now);
        double elapsed = (double)(now.QuadPart - start.QuadPart);
        double left_ms = (target - elapsed) * 1000.0 / (double)freq.QuadPart;
        if (left_ms <= 0.0) break;
        /* Sleep only the coarse part. Sleep(0) was the first version and it
         * yields a full 15.6 ms timeslice on an idle machine, which made a
         * 120 Hz stream run at 65 Hz. The last millimetre is a spin.
         */
        if (left_ms > 2.0) Sleep((DWORD)(left_ms - 1.5));
        else YieldProcessor();
    }
}

static const char* default_icon_dir(const char* dir) {
    if (dir && *dir) return dir;
    if (GetFileAttributesA("icons") != INVALID_FILE_ATTRIBUTES) return "icons";
    return "2_src_port\\icons";
}

static int run_assets_test(const char* dir) {
    int fail = 0;
    icon_pack_enable(1);
    const char* use = (dir && !strcmp(dir, "home")) ? NULL : default_icon_dir(dir);
    int n = icon_pack_set_dir(use);
    printf("assets entries=%d dir=%s\n", n, use ? use : "home");
    if (n <= 0) { printf("RESULT FAIL\n"); return 1; }

    float w = 0.0f, h = 0.0f;
    void* car = icon_pack_image("Buletti Soltempra", ICON_SEDAN, &w, &h);
    printf("buletti image=%p size=%.0fx%.0f\n", car, w, h);
    if (!car || w <= 0.0f || h <= 0.0f || fabsf(w / h - 96.0f / 46.0f) > 0.02f) ++fail;

    void* money = icon_pack_image("NoSuchModel", ICON_MONEY, &w, &h);
    printf("category fallback image=%p\n", money);
    if (!money) ++fail;

    void* generic = icon_pack_image("NoSuchModel", ICON_GENERIC, &w, &h);
    printf("unknown no-category image=%p\n", generic);
    if (generic) ++fail;

    ICON_PACK_METRICS m;
    icon_pack_metrics(&m);
    printf("metrics decodes=%d hits=%d misses=%d bytes=%zu\n", m.decodes, m.hits, m.misses, m.bytes);
    if (m.decodes < 2 || m.bytes == 0) ++fail;

    /* A second lookup must come from the cache, not a new WIC decode. */
    int before = m.decodes;
    (void)icon_pack_image("Buletti Soltempra", ICON_SEDAN, &w, &h);
    icon_pack_metrics(&m);
    printf("cache second_lookup decodes=%d (was %d)\n", m.decodes, before);
    if (m.decodes != before) ++fail;

    /* Missing pack: no crash, no stale image. */
    icon_pack_shutdown();
    if (icon_pack_set_dir("Z:\\Nexus-no-such-icons") != 0) ++fail;
    if (icon_pack_image("Buletti Soltempra", ICON_SEDAN, &w, &h) != NULL) ++fail;
    printf("missing pack path ok\n");

    /* Invalid PNG bytes must be rejected by the WIC path. */
    unsigned char bad[16] = { 0x89, 'P', 'N', 'G', 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8 };
    void* broken = r_image_load_mem(bad, sizeof bad);
    printf("invalid png image=%p\n", broken);
    if (broken) { r_image_release(broken); ++fail; }

    /* Restore the real pack for any following draw. */
    icon_pack_enable(1);
    icon_pack_set_dir(use);
    printf("RESULT %s\n", fail == 0 ? "OK" : "FAIL");
    return fail == 0 ? 0 : 1;
}

static int run_preview(HWND hwnd, SCENE_ID scene, const char* dir) {
    BR_Config* b = br_get();
    br_render_test_defaults(b);
    icon_pack_enable(1);
    icon_pack_set_dir((dir && !strcmp(dir, "home")) ? NULL : default_icon_dir(dir));
    b->enabled = 1;
    b->master_player = b->master_world = b->master_loot = 1;
    b->show_vehicle_markers = 1;
    b->vehicle_shape = 0;
    b->vehicle_label = 2;
    b->vehicle_name = 1;
    b->vehicle_distance = 1;
    b->vehicle_icon_size = 64;
    b->loot_label = 2;
    b->show_loot = 1;
    b->loot_distance = 1;
    b->show_containers = b->show_doors = 1;
    b->line_w = 1;
    ShowWindow(hwnd, SW_SHOW);
    SetWindowPos(hwnd, HWND_TOP, 60, 60, 1280, 720, SWP_SHOWWINDOW);
    printf("preview: V=content D=distance N=name +/-sprite [ ]opacity C=card A=accent S=png ESC\n");
    uint32_t tick = 0;
    for (;;) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            if (msg.message == WM_KEYDOWN) {
                int vk = (int)msg.wParam;
                if (vk == VK_ESCAPE) return 0;
                if (vk == 'V') b->vehicle_label = (b->vehicle_label + 1) % 3;
                if (vk == 'D') b->vehicle_distance = !b->vehicle_distance;
                if (vk == 'N') b->vehicle_name = !b->vehicle_name;
                if (vk == 'C') b->vehicle_card = (b->vehicle_card + 1) % 3;
                if (vk == 'A') b->vehicle_accent_bar = (b->vehicle_accent_bar + 1) % 3;
                if (vk == VK_OEM_PLUS || vk == VK_ADD) b->vehicle_icon_size += 4;
                if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT) b->vehicle_icon_size -= 4;
                if (b->vehicle_icon_size < 16) b->vehicle_icon_size = 16;
                if (b->vehicle_icon_size > 160) b->vehicle_icon_size = 160;
                if (vk == VK_OEM_4) b->vehicle_icon_opacity -= 10;
                if (vk == VK_OEM_6) b->vehicle_icon_opacity += 10;
                if (b->vehicle_icon_opacity < 0) b->vehicle_icon_opacity = 0;
                if (b->vehicle_icon_opacity > 100) b->vehicle_icon_opacity = 100;
                if (vk == 'S') {
                    char path[128];
                    snprintf(path, sizeof path, "preview-%u.png", tick);
                    gpu_capture(path);
                    printf("saved %s\n", path);
                }
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        RECT rc;
        GetClientRect(hwnd, &rc);
        int vw = rc.right - rc.left, vh = rc.bottom - rc.top;
        if (vw < 64 || vh < 64) { vw = 1280; vh = 720; }
        static RR_PLAYER players[RR_MAX_PLAYERS];
        RR_CAMERA cam;
        SCENE_INPUT in = { 0 };
        in.id = scene;
        in.tick = tick++;
        in.fps = 60;
        in.fov = 70.0f;
        in.width = vw;
        in.height = vh;
        int n = scene_build(&in, players, RR_MAX_PLAYERS, &cam);
        gpu_begin();
        draw_esp(players, n, &cam, vw, vh);
        gpu_present();
        Sleep(16);
    }
}

int main(int argc, char** argv) {
    SCENE_ID scene = SCENE_STAND;
    REPLAY_MODE mode = REPLAY_IDENTITY;
    int ticks = 120;
    int fps = 60;
    int width = 1920, height = 1080;
    const char* csv = NULL;
    const char* only = NULL;
    const char* png_dir = NULL;
    int proj_test = 0;
    int pose_test = 0;
    int digest = 0;
    int no_text_cache = 0;
    int paced = 0;
    int frame_test = 0;
    int proj_suite = 0;
    int motion_suite = 0;
    int ui_test = 0;
    int assets_test = 0;
    int perf_gate = 0;
    int preview = 0;
    int capture = 0;
    const char* icon_dir = NULL;
    char set_key[64] = "";
    int set_value = 0;
    int gen_switch = 0;
    uint64_t gen_val = 1;
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (!strncmp(a, "--scene=", 8)) scene = scene_from_name(a + 8);
        else if (!strncmp(a, "--replay=", 9)) mode = replay_mode_from_name(a + 9);
        else if (!strncmp(a, "--ticks=", 8)) ticks = atoi(a + 8);
        else if (!strncmp(a, "--fps=", 6)) fps = atoi(a + 6);
        else if (!strcmp(a, "--paced")) paced = 1;
        else if (!strcmp(a, "--frame-test")) frame_test = 1;
        else if (!strcmp(a, "--proj-suite")) proj_suite = 1;
        else if (!strcmp(a, "--motion-suite")) motion_suite = 1;
        else if (!strcmp(a, "--ui-test")) ui_test = 1;
        else if (!strcmp(a, "--assets-test")) assets_test = 1;
        else if (!strcmp(a, "--perf-gate")) perf_gate = 1;
        else if (!strcmp(a, "--preview")) preview = 1;
        else if (!strcmp(a, "--capture")) capture = 1;
        else if (!strncmp(a, "--icon-dir=", 11)) icon_dir = a + 11;
        else if (!strncmp(a, "--set=", 6)) {
            const char* eq = strchr(a + 6, '=');
            if (eq) {
                size_t n = (size_t)(eq - (a + 6));
                if (n >= sizeof set_key) n = sizeof set_key - 1;
                memcpy(set_key, a + 6, n); set_key[n] = 0;
                set_value = atoi(eq + 1);
            }
        }
        else if (!strncmp(a, "--png=", 6)) png_dir = a + 6;
        else if (!strncmp(a, "--gen-switch=", 13)) gen_switch = atoi(a + 13);
        else if (!strncmp(a, "--size=", 7)) sscanf(a + 7, "%dx%d", &width, &height);
        else if (!strncmp(a, "--csv=", 6)) csv = a + 6;
        else if (!strncmp(a, "--only=", 7)) only = a + 7;
        else if (!strcmp(a, "--proj-test")) proj_test = 1;
        else if (!strcmp(a, "--pose-test")) pose_test = 1;
        else if (!strcmp(a, "--digest")) digest = 1;
        else if (!strcmp(a, "--no-text-cache")) no_text_cache = 1;
        else if (!strcmp(a, "--list")) {
            for (int k = 0; scene_enumerate(k); ++k)
                printf("%s\n", scene_enumerate(k));
            return 0;
        }
    }
    if (ticks < 1) ticks = 1;
    if (width < 64) width = 1920;
    if (height < 64) height = 1080;

    /* A plain window: gpu_init needs one, but nothing is shown. */
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "SceneTestWnd";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "scene test",
                                WS_POPUP, 0, 0, width, height,
                                NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) { printf("FAIL: no window\n"); return 2; }
    if (!gpu_init(hwnd, width, height)) { printf("FAIL: gpu_init\n"); return 3; }
    if (set_key[0]) br_config_set(br_get(), set_key, set_value);
    if (capture) {
        BR_Config* b = br_get();
        br_render_test_defaults(b);
        if (set_key[0]) br_config_set(b, set_key, set_value);
        icon_pack_enable(1);
        icon_pack_set_dir(default_icon_dir(icon_dir));
        static RR_PLAYER cap_players[RR_MAX_PLAYERS];
        RR_CAMERA cap_cam;
        SCENE_INPUT in = { 0 };
        in.id = scene; in.tick = 0; in.fps = 60; in.fov = 70.0f;
        in.width = width; in.height = height;
        int n = scene_build(&in, cap_players, RR_MAX_PLAYERS, &cap_cam);
        gpu_begin();
        draw_esp(cap_players, n, &cap_cam, width, height);
        char path[512];
        snprintf(path, sizeof path, "%s/capture.png", png_dir && *png_dir ? png_dir : ".");
        gpu_capture(path);
        icon_pack_shutdown();
        gpu_shutdown();
        DestroyWindow(hwnd);
        return 0;
    }
    if (assets_test) {
        int rc = run_assets_test(icon_dir);
        icon_pack_shutdown();
        gpu_shutdown();
        DestroyWindow(hwnd);
        return rc;
    }
    if (preview) {
        int rc = run_preview(hwnd, scene, icon_dir);
        icon_pack_shutdown();
        gpu_shutdown();
        DestroyWindow(hwnd);
        return rc;
    }

    REPLAY_PLAN plan;
    replay_init(&plan, mode);
    REPLAY_STATS rs;
    memset(&rs, 0, sizeof rs);

    static RR_PLAYER players[RR_MAX_PLAYERS];
    static RR_PLAYER keep[RR_MAX_PLAYERS];
    int keep_n = 0;
    RR_CAMERA cam, keep_cam;
    memset(&cam, 0, sizeof cam);
    memset(&keep_cam, 0, sizeof keep_cam);

    STATS st;
    memset(&st, 0, sizeof st);
    double draw_samples[4096];
    int sample_count = 0;
    unsigned long long prev_sig = 0;
    double last_t_ms = 0.0;
    FILE* out = csv ? fopen(csv, "w") : NULL;
    if (out) fprintf(out, "tick,delivered,entities,visible,draw_ms,fov,t_ms,interval_ms\n");

    extern void rr_stub_isolation(const char* component);
    if (only) rr_stub_isolation(only);
    gpu_text_cache_enable(no_text_cache ? 0 : 1);




    /* Phase 06: the config contract every UI control depends on. Each of the
     * 161 keys must clamp to its declared range, read back what was written,
     * reject unknown names, and wake the master it belongs to.
     */
    if (ui_test) {
        extern int br_config_count(void);
        extern const char* br_config_key(int index);
        extern int br_config_range(const char* key, int* lo, int* hi);
        static struct BR_Config cfg;
        memset(&cfg, 0, sizeof cfg);
        int fail = 0, keys = 0, clamped = 0, roundtrip = 0, unknown_ok = 0;
        int propagated = 0, propagate_fail = 0;
        int n = br_config_count();
        for (int i = 0; i < n; ++i) {
            const char* key = br_config_key(i);
            int lo = 0, hi = 0;
            if (!key || !br_config_range(key, &lo, &hi)) { ++fail; continue; }
            ++keys;
            int mid = lo + (hi - lo) / 2;
            if (!br_config_set(&cfg, key, lo - 1000) || br_config_get(&cfg, key) != lo) ++fail; else ++clamped;
            if (!br_config_set(&cfg, key, hi + 1000) || br_config_get(&cfg, key) != hi) ++fail; else ++clamped;
            if (!br_config_set(&cfg, key, mid) || br_config_get(&cfg, key) != mid) ++fail; else ++roundtrip;
        }
        if (br_config_set(&cfg, "no_such_key", 1) == 0 && br_config_get(&cfg, "no_such_key") == -1) ++unknown_ok;
        else ++fail;

        /* Master propagation: a child switch must wake its group. */
        static const struct { const char* child; int* master; } gates[] = {
            { "show_box", &cfg.master_player }, { "show_containers", &cfg.master_world },
            { "show_loot", &cfg.master_loot }, { "radar_on", &cfg.master_radar },
            { "aa_on", &cfg.master_aim }, { "show_skeleton", &cfg.master_look },
        };
        for (int i = 0; i < (int)(sizeof gates / sizeof gates[0]); ++i) {
            *gates[i].master = 0;
            br_config_set(&cfg, gates[i].child, 1);
            if (*gates[i].master == 1) ++propagated; else ++propagate_fail;
        }
        fail += propagate_fail;

        /* Random sequence: a write must never leave the field outside range. */
        unsigned seed = 0xC0FFEEu;
        int drift = 0;
        for (int i = 0; i < 2000; ++i) {
            seed = seed * 1103515245u + 12345u; int k = (int)((seed >> 8) % (unsigned)n);
            seed = seed * 1103515245u + 12345u; int v = (int)((seed >> 8) % 20000) - 10000;
            const char* key = br_config_key(k);
            int lo = 0, hi = 0;
            br_config_range(key, &lo, &hi);
            br_config_set(&cfg, key, v);
            int got = br_config_get(&cfg, key);
            if (got < lo || got > hi || got != (v < lo ? lo : v > hi ? hi : v)) ++drift;
        }
        fail += drift;
        printf("keys=%d clamped_checks=%d roundtrip_checks=%d unknown=%d propagated=%d/%d drift=%d\n",
               keys, clamped, roundtrip, unknown_ok, propagated,
               (int)(sizeof gates / sizeof gates[0]), drift);
        printf("RESULT %s\n", fail == 0 ? "OK" : "FAIL");
        return fail == 0 ? 0 : 1;
    }

    /* Phase 04: motion continuity. Deterministic scenes must not produce NaN,
     * a body shorter than 0.5 m or taller than 2.5 m, or a bone that jumps more
     * than 1 m between ticks - except the teleport scene, where exactly one
     * jump is intended and must be detected rather than smoothed away.
     */
    if (motion_suite) {
        static const struct { SCENE_ID id; int expects_jump; } scenes[] = {
            { SCENE_STAND, 0 }, { SCENE_WALK, 0 }, { SCENE_RUN, 0 },
            { SCENE_JUMP, 0 }, { SCENE_CROUCH, 0 }, { SCENE_ROTATE, 0 },
            { SCENE_TELEPORT, 1 }, { SCENE_POSE_GAP, 1 },
        };
        int fail = 0;
        printf("%-9s %6s %10s %10s %8s %8s\n", "scene", "nan", "max_bone", "max_body", "jumps", "verdict");
        for (int si = 0; si < (int)(sizeof scenes / sizeof scenes[0]); ++si) {
            /* Static: RR_PLAYER[RR_MAX_PLAYERS] overflows a 1 MB stack. */
            static RR_PLAYER prev[RR_MAX_PLAYERS];
            int prev_n = 0;
            memset(prev, 0, sizeof prev);
            int nan = 0, jumps = 0;
            double max_bone = 0.0, max_body_err = 0.0;
            for (uint32_t tick = 0; tick < 120; ++tick) {
                static RR_PLAYER players[RR_MAX_PLAYERS];
                RR_CAMERA cam;
                SCENE_INPUT in = { 0 };
                in.id = scenes[si].id; in.tick = tick; in.fps = 60; in.fov = 70.0f;
                in.width = 1920; in.height = 1080;
                int n = scene_build(&in, players, RR_MAX_PLAYERS, &cam);
                for (int i = 0; i < n; ++i) {
                    const RR_PLAYER* p = &players[i];
                    if (!isfinite(p->pos.x) || !isfinite(p->pos.y) || !isfinite(p->pos.z) ||
                        !isfinite(p->head.x) || !isfinite(p->head.y) || !isfinite(p->head.z)) { ++nan; continue; }
                    double body = fabs((double)p->head.y - p->pos.y);
                    if (body < 0.5 || body > 2.5) { double e = body < 0.5 ? 0.5 - body : body - 2.5; if (e > max_body_err) max_body_err = e; }
                    if (tick > 0 && i < prev_n && prev[i].valid && p->valid) {
                        double d = sqrt(pow(p->pos.x - prev[i].pos.x, 2) + pow(p->pos.y - prev[i].pos.y, 2) + pow(p->pos.z - prev[i].pos.z, 2));
                        if (d > 1.0) ++jumps;
                        if (d > max_bone) max_bone = d;
                    }
                }
                memcpy(prev, players, sizeof(RR_PLAYER) * (size_t)n);
                prev_n = n;
            }
            int ok;
            if (scenes[si].expects_jump) ok = (nan == 0) && (max_body_err == 0.0) && (jumps >= 1);
            else ok = (nan == 0) && (max_body_err == 0.0) && (jumps == 0);
            if (!ok) ++fail;
            printf("%-9s %6d %10.4f %10.4f %8d %8s\n", scene_name(scenes[si].id), nan,
                   max_bone, max_body_err, jumps, ok ? "OK" : "FAIL");
        }
        printf("RESULT %s\n", fail == 0 ? "OK" : "FAIL");
        return fail == 0 ? 0 : 1;
    }

    /* Phase 03: projection against an independent double-precision reference.
     * The production function works in float; the reference works in double
     * from the same camera basis, so a wrong sign, wrong axis or wrong aspect
     * shows up as a large error rather than a small rounding one.
     */
    if (proj_suite) {
        static const struct { const char* name; int w, h; } sizes[] = {
            { "16:9 1080p", 1920, 1080 },
            { "21:9 1080p", 2560, 1080 },
            { "4:3 1080p",  1440, 1080 },
            { "16:9 720p",  1280,  720 },
        };
        static const struct { const char* name; double yaw, pitch, roll; } poses[] = {
            { "forward",   0.0,   0.0,  0.0 },
            { "yaw+30",   30.0,   0.0,  0.0 },
            { "yaw-45",  -45.0,   0.0,  0.0 },
            { "pitch+20",  0.0,  20.0,  0.0 },
            { "pitch-35",  0.0, -35.0,  0.0 },
            { "roll+15",   0.0,   0.0, 15.0 },
            { "roll-30",   0.0,   0.0,-30.0 },
            { "mixed",    25.0, -12.0, 8.0 },
        };
        int fail = 0;
        printf("%-10s %-9s %6s %8s %8s %8s\n", "pose", "size", "points", "max_px", "p95_px", "mismatch");
        for (int s = 0; s < (int)(sizeof sizes / sizeof sizes[0]); ++s) {
            for (int pi = 0; pi < (int)(sizeof poses / sizeof poses[0]); ++pi) {
                RR_CAMERA cam;
                memset(&cam, 0, sizeof cam);
                cam.valid = 1;
                cam.fov = 70.0f;
                const double d2r = 3.14159265358979323846 / 180.0;
                double yaw = poses[pi].yaw * d2r, pitch = poses[pi].pitch * d2r, roll = poses[pi].roll * d2r;
                double cy = cos(yaw), sy = sin(yaw), cp = cos(pitch), sp = sin(pitch);
                /* forward from yaw/pitch (x right, y up, z forward) */
                double fx = sy * cp, fy = sp, fz = cy * cp;
                /* right = normalize(cross(worldUp, fwd)) is wrong-handed when
                 * looking straight up; use cross(fwd, up) consistently. */
                double rx = cy, ry = 0.0, rz = -sy;              /* horizontal right */
                double ux = -sp * sy, uy = cp, uz = -sp * cy;    /* up from pitch */
                /* roll rotates right/up around fwd */
                double cr = cos(roll), sr = sin(roll);
                double r2x = rx * cr + ux * sr, r2y = ry * cr + uy * sr, r2z = rz * cr + uz * sr;
                double u2x = ux * cr - rx * sr, u2y = uy * cr - ry * sr, u2z = uz * cr - rz * sr;
                cam.pos = (RR_V3){ 12.0f, 1.7f, -40.0f };
                cam.fwd = (RR_V3){ (float)fx, (float)fy, (float)fz };
                cam.right = (RR_V3){ (float)r2x, (float)r2y, (float)r2z };
                cam.up = (RR_V3){ (float)u2x, (float)u2y, (float)u2z };

                const int W = sizes[s].w, H = sizes[s].h;
                const double aspect = (double)W / (double)H;
                const double tan_half = tan(70.0 * d2r * 0.5);
                double errors[600];
                int n = 0, mism = 0, behind = 0, culled = 0, bad_nan = 0;
                unsigned seed = 0x1234u;
                for (int i = 0; i < 600; ++i) {
                    seed = seed * 1103515245u + 12345u; float ox = (float)((seed >> 8) % 400) * 0.05f - 10.0f;
                    seed = seed * 1103515245u + 12345u; float oy = (float)((seed >> 8) % 200) * 0.02f - 2.0f;
                    seed = seed * 1103515245u + 12345u; float oz = (float)((seed >> 8) % 400) * 0.05f - 10.0f;
                    RR_V3 w = { cam.pos.x + ox, cam.pos.y + oy, cam.pos.z + oz };
                    double dx = (double)w.x - cam.pos.x, dy = (double)w.y - cam.pos.y, dz = (double)w.z - cam.pos.z;
                    double cxv = dx * r2x + dy * r2y + dz * r2z;
                    double cyv = dx * u2x + dy * u2y + dz * u2z;
                    double czv = dx * fx + dy * fy + dz * fz;
                    float ax = 0, ay = 0;
                    int got = rr_project(&cam, &w, W, H, &ax, &ay);
                    if (czv <= 0.05) { ++behind; if (got) ++mism; continue; }
                    double ndc_x = (cxv / czv) / (tan_half * aspect);
                    double ndc_y = (cyv / czv) / tan_half;
                    int want = (ndc_x > -1.2 && ndc_x < 1.2 && ndc_y > -1.2 && ndc_y < 1.2) ? 1 : 0;
                    if (fabs(ndc_x) > 1.2 || fabs(ndc_y) > 1.2) ++culled;
                    if (got != want) { ++mism; continue; }
                    if (!got) continue;
                    double ex = (ndc_x * 0.5 + 0.5) * W, ey = (0.5 - ndc_y * 0.5) * H;
                    double e = fmax(fabs(ax - ex), fabs(ay - ey));
                    if (isnan(ax) || isnan(ay)) { ++bad_nan; continue; }
                    if (n < 600) errors[n++] = e;
                }
                /* p95 over collected errors */
                double p95 = 0.0, mx = 0.0;
                for (int a = 0; a < n; ++a) { if (errors[a] > mx) mx = errors[a]; }
                for (int a = 0; a < n; ++a) for (int b = a + 1; b < n; ++b) if (errors[b] < errors[a]) { double t = errors[a]; errors[a] = errors[b]; errors[b] = t; }
                if (n) p95 = errors[(int)((n - 1) * 0.95)];
                int ok = (mism == 0) && (bad_nan == 0) && (mx <= 2.0);
                if (!ok) ++fail;
                printf("%-10s %-9s %6d %8.4f %8.4f %8d%s\n",
                       poses[pi].name, sizes[s].name, n, mx, p95, mism, ok ? "" : "  FAIL");
            }
        }
        printf("RESULT %s\n", fail == 0 ? "OK" : "FAIL");
        return fail == 0 ? 0 : 1;
    }

    /* Phase 02 acceptance: the frame contract must count a mixed generation,
     * a repeated, a missing and a reordered paint, and camera skew, exactly.
     */
    if (frame_test) {
        int fail = 0;
        FRAME_SNAPSHOT fs; FRAME_STATS st;
        memset(&fs, 0, sizeof fs);
        frame_stats_reset(&st);

        frame_publish(&fs, &st, 1, 0, 10, 1, 0xAAAA, 100);
        frame_publish(&fs, &st, 2, 0, 10, 1, 0xAAAA, 116);
        frame_publish(&fs, &st, 3, 0, 10, 1, 0xBBBB, 132);
        frame_publish(&fs, &st, 4, 0, 10, 1, 0,      148);
        int ok = 1;
        printf("generation_mismatch=%u want=1 %s\n", st.generation_mismatch,
               st.generation_mismatch == 1 ? "OK" : "FAIL");
        if (st.generation_mismatch != 1) ok = 0;

        frame_paint_seq(&fs, &st);
        frame_paint_seq(&fs, &st);
        printf("repeated=%u want=1 %s\n", st.repeated, st.repeated == 1 ? "OK" : "FAIL");
        if (st.repeated != 1) ok = 0;

        frame_publish(&fs, &st, 5, 0, 10, 1, 0, 164);
        frame_publish(&fs, &st, 6, 0, 10, 1, 0, 180);
        frame_paint_seq(&fs, &st);
        printf("missing=%u want=1 %s\n", st.missing, st.missing == 1 ? "OK" : "FAIL");
        if (st.missing != 1) ok = 0;

        fs.seq = 2;
        frame_paint_seq(&fs, &st);
        printf("reordered=%u want=1 %s\n", st.reordered, st.reordered == 1 ? "OK" : "FAIL");
        if (st.reordered != 1) ok = 0;

        fs.seq = 7; fs.tick = 20; fs.camera_tick = 15;
        frame_paint_seq(&fs, &st);
        printf("camera_skew=%u want=1 %s\n", st.camera_skew, st.camera_skew == 1 ? "OK" : "FAIL");
        if (st.camera_skew != 1) ok = 0;

        fs.camera_tick = 20;
        frame_paint_seq(&fs, &st);
        printf("camera_skew_after_match=%u want=1 %s\n", st.camera_skew,
               st.camera_skew == 1 ? "OK" : "FAIL");
        if (st.camera_skew != 1) ok = 0;

        printf("RESULT %s\n", ok ? "OK" : "FAIL");
        return ok ? 0 : 1;
    }

    /* --digest runs the same shared case the shipped self-test runs, so the
     * harness and the binary cannot disagree about what a case is.
     */
    if (digest) {
        extern void br_render_digest_set_png(const char* dir);
        if (png_dir) br_render_digest_set_png(png_dir);
        extern int br_render_digest_case(const char* component, int scene, int ticks,
                                         int w, int h, uint64_t* digest, uint32_t* cmds);
        uint64_t d = 0; uint32_t c = 0;
        int nn = br_render_digest_case(only ? only : "all", (int)scene, ticks, width, height, &d, &c);
        printf("digest=0x%016llx commands=%u entities=%d\n", (unsigned long long)d, c, nn);
        {
            extern uint64_t br_render_tick_digest(int tick);
            printf("ticks");
            for (int k = 0; k < ticks; ++k)
                printf(" %04llx", (unsigned long long)(br_render_tick_digest(k) & 0xFFFF));
            printf("\n");
            uint32_t tl[12]; gpu_digest_tally(tl, 12);
            printf("tally pen=%u line=%u linec=%u rect=%u fill=%u ell=%u fell=%u font=%u text=%u\n",
                   tl[1], tl[2], tl[3], tl[4], tl[5], tl[6], tl[7], tl[8], tl[9]);
        }
        return 0;
    }

    /* Phase 3 acceptance: the extracted projection must agree with the legacy
     * game_w2s() to within a hundredth of a pixel, or the split changed pixels.
     */
    /* Phase 4 acceptance: the reuse window must follow the simulation tick,
     * and the counters must equal a reference model of the same decisions.
     */
    if (pose_test) {
        int fail = 0;
        struct { uint32_t period, want; const char* why; } w[] = {
            { 0,    4, "clock unavailable keeps the old literal" },
            { 1,    2, "floor: never reuse for under 2 ms" },
            { 50,  50, "30 Hz tick: one full tick" },
            { 16,  16, "60 Hz tick" },
            { 200, 64, "cap: long ticks must not freeze animation" },
        };
        for (int i = 0; i < (int)(sizeof w / sizeof w[0]); ++i) {
            uint32_t got = pose_reuse_window(w[i].period);
            int ok = got == w[i].want;
            if (!ok) ++fail;
            printf("window period=%-3u -> %-3u want=%-3u %s  (%s)\n",
                   w[i].period, got, w[i].want, ok ? "OK" : "FAIL", w[i].why);
        }

        /* The clock guard: the conjunct that makes every window safe. Frames
         * arriving 8 ms apart inside a 50 ms window are reused - unless the
         * simulation tick advanced, in which case the pose is stale regardless
         * of its age. Modelled as a moving clock so the rule is exercised, not
         * assumed.
         */
        {
            int guard_fail = 0;
            const uint32_t win = pose_reuse_window(50);   /* 50 ms, 20 Hz tick */
            /* same tick, frames 8 ms apart: reuse allowed */
            if (!pose_reuse_allowed(8, win, 0)) ++guard_fail;
            /* clock advanced inside the window: reuse denied */
            if (pose_reuse_allowed(8, win, 1)) ++guard_fail;
            /* last frame of the window: still allowed */
            if (!pose_reuse_allowed(win - 1, win, 0)) ++guard_fail;
            /* first frame past the window, same tick: denied anyway */
            if (pose_reuse_allowed(win, win, 0)) ++guard_fail;
            /* clock advanced AND past the window: denied twice over */
            if (pose_reuse_allowed(win, win, 1)) ++guard_fail;
            if (guard_fail) ++fail;
            printf("clock_guard cases=5 failed=%d %s\n", guard_fail, guard_fail ? "FAIL" : "OK");
        }

        /* A moving clock with frames faster than the tick: the reuse count must
         * drop to zero whenever every frame sees an advanced clock.
         */
        {
            FRAME_STATS gs;
            frame_stats_reset(&gs);
            const uint32_t win = pose_reuse_window(8);
            uint32_t reused = 0;
            for (uint32_t f = 0; f < 100; ++f) {
                int clock_changed = 1;          /* 125 Hz frames, 125 Hz tick */
                if (pose_reuse_allowed(4, win, clock_changed)) ++reused;
                else frame_pose_fresh(&gs);
            }
            int ok = reused == 0 && gs.poses_fresh == 100;
            if (!ok) ++fail;
            printf("moving_clock reused=%u fresh=%u want=0/100 %s\n",
                   reused, gs.poses_fresh, ok ? "OK" : "FAIL");
        }

        /* Hold windows must reproduce the shipped literals at the tick this
         * machine actually runs, and tighten at faster ticks.
         */
        struct { uint32_t period, cham, mesh; const char* why; } hw[] = {
            { 0,   100, 150, "clock unavailable keeps the shipped values" },
            { 16,   32,  48, "60 Hz: 2 and 3 ticks" },
            { 50,  100, 150, "20 Hz: exactly the literals it replaces" },
            { 20,   40,  60, "50 Hz" },
            { 200, 200, 240, "cap: a long tick must not freeze a body" },
        };
        for (int i = 0; i < (int)(sizeof hw / sizeof hw[0]); ++i) {
            uint32_t c = pose_hold_window(hw[i].period);
            uint32_t m = pose_hold_window_mesh(hw[i].period);
            int ok = c == hw[i].cham && m == hw[i].mesh && c <= m;
            if (!ok) ++fail;
            printf("hold period=%-3u cham=%-3u mesh=%-3u want=%u/%u %s  (%s)\n",
                   hw[i].period, c, m, hw[i].cham, hw[i].mesh, ok ? "OK" : "FAIL", hw[i].why);
        }

        /* Reference model of the case the optimisation exists for: a 20 Hz
         * simulation tick (50 ms) with frames at 120 Hz (8 ms). Within one tick
         * the pose cannot change, so 6 of every 7 reads are redundant.
         * Recompute both counters and compare.
         */
        FRAME_STATS st;
        frame_stats_reset(&st);
        const uint32_t win = pose_reuse_window(50);
        uint32_t ref_fresh = 0, ref_reused = 0;
        int64_t last_read = -1000;
        for (uint32_t frame = 0; frame < 625; ++frame) {
            uint32_t now = frame * 8;
            if (now - (uint32_t)last_read < (int64_t)win) {
                ++ref_reused;
                frame_pose_reused(&st, now - (uint32_t)last_read);
            } else {
                ++ref_fresh;
                frame_pose_fresh(&st);
                last_read = now;
            }
        }
        int counters_ok = st.poses_fresh == ref_fresh && st.poses_reused == ref_reused;
        if (!counters_ok) ++fail;
        printf("poses fresh=%u want=%u reused=%u want=%u age_max=%u %s\n",
               st.poses_fresh, ref_fresh, st.poses_reused, ref_reused,
               st.pose_age_max, counters_ok ? "OK" : "FAIL");

        /* The saving the phase claims, stated as arithmetic rather than a vibe:
         * redundant reads eliminated as a share of all reads.
         */
        uint32_t total = ref_fresh + ref_reused;
        double saved = total ? 100.0 * ref_reused / (double)total : 0.0;
        int saving_ok = saved > 80.0 && saved < 90.0;
        if (!saving_ok) ++fail;
        printf("redundant_reads_eliminated=%.1f%% want=80..90%% %s\n",
               saved, saving_ok ? "OK" : "FAIL");

        /* Same frames with a 16 ms tick: the window shrinks to one tick, so the
         * saving must collapse - proof the window follows the measured period
         * instead of a literal.
         */
        frame_stats_reset(&st);
        const uint32_t win16 = pose_reuse_window(16);
        ref_fresh = ref_reused = 0;
        last_read = -1000;
        for (uint32_t frame = 0; frame < 625; ++frame) {
            uint32_t now = frame * 8;
            if (now - (uint32_t)last_read < (int64_t)win16) {
                ++ref_reused; frame_pose_reused(&st, now - (uint32_t)last_read);
            } else { ++ref_fresh; frame_pose_fresh(&st); last_read = now; }
        }
        double saved16 = (ref_fresh + ref_reused)
                       ? 100.0 * st.poses_reused / (double)(st.poses_fresh + st.poses_reused) : 0.0;
        /* Closed form: with frames every 8 ms and a window of W ms, one read
         * serves ceil(W/8) frames, so the saving is 1 - 1/ceil(W/8). Checking
         * the measured value against the formula is stronger than eyeballing a
         * direction.
         */
        double want16 = 100.0 * (1.0 - 1.0 / ceil(16.0 / 8.0));
        double want50 = 100.0 * (1.0 - 1.0 / ceil(50.0 / 8.0));
        int follows_ok = fabs(saved16 - want16) < 1.0 && fabs(saved - want50) < 1.0;
        if (!follows_ok) ++fail;
        printf("tick16_saving=%.1f%% want=%.1f%% | tick50_saving=%.1f%% want=%.1f%% %s\n",
               saved16, want16, saved, want50, follows_ok ? "OK" : "FAIL");

        printf("RESULT %s\n", fail == 0 ? "OK" : "FAIL");
        return fail == 0 ? 0 : 1;
    }

    if (proj_test) {
        extern int game_w2s(const RR_CAMERA* cam, const RR_V3* w, int vw, int vh, float* x, float* y);
        RR_CAMERA cam;
        memset(&cam, 0, sizeof cam);
        cam.valid = 1; cam.fov = 70.0f;
        cam.pos = (RR_V3){ 12.0f, 1.7f, -40.0f };
        cam.fwd = (RR_V3){ 0.0f, 0.0f, 1.0f };
        cam.right = (RR_V3){ 1.0f, 0.0f, 0.0f };
        cam.up = (RR_V3){ 0.0f, 1.0f, 0.0f };
        PROJECTION pj;
        projection_init(&pj, &cam, 1920, 1080);
        double worst = 0.0; int agree = 0, disagree = 0;
        unsigned seed = 12345u;
        for (int i = 0; i < 4000; ++i) {
            seed = seed * 1103515245u + 12345u;
            float wx = 12.0f + (float)((seed >> 9) % 2000) * 0.02f - 20.0f;
            seed = seed * 1103515245u + 12345u;
            float wy = 1.7f + (float)((seed >> 9) % 500) * 0.01f - 1.7f;
            seed = seed * 1103515245u + 12345u;
            float wz = -40.0f + (float)((seed >> 9) % 4000) * 0.02f - 20.0f;
            RR_V3 w = { wx, wy, wz };
            float ax = 0, ay = 0, bx = 0, by = 0;
            int a = game_w2s(&cam, &w, 1920, 1080, &ax, &ay);
            int b2 = projection_point(&pj, w, &bx, &by);
            if (a != b2) { ++disagree; continue; }
            if (!a) { ++agree; continue; }
            double dx = fabs((double)ax - bx), dy = fabs((double)ay - by);
            double e = dx > dy ? dx : dy;
            if (e > worst) worst = e;
            if (e > 0.01) ++disagree; else ++agree;
        }
        printf("projection_agree=%d disagree=%d worst_px=%.6f\n", agree, disagree, worst);
        printf("RESULT %s\n", disagree == 0 && worst <= 0.01 ? "OK" : "MISMATCH");
        return disagree == 0 ? 0 : 1;
    }

    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    LARGE_INTEGER pace_start;
    QueryPerformanceCounter(&pace_start);

    /* Phase 2: the same accounting the overlay uses, so the harness reports
     * acquisition / age / render / interval and the gap counters.
     */
    FRAME_SNAPSHOT fs;
    FRAME_STATS fst;
    memset(&fs, 0, sizeof fs);
    frame_stats_reset(&fst);
    uint32_t last_seq = 0;

    for (uint32_t tick = 0; tick < (uint32_t)ticks; ++tick) {
        uint32_t source = tick;
        int deliver = replay_frame(&plan, &rs, tick, &source);

        int n;
        if (!deliver) {
            if (keep_n > 0) memcpy(players, keep, sizeof(RR_PLAYER) * (size_t)keep_n);
            cam = keep_cam;
            n = keep_n;
            ++st.dropped;
        } else {
            SCENE_INPUT in = { 0 };
            in.id = scene; in.tick = source; in.fps = fps;
            in.width = width; in.height = height;
            n = scene_build(&in, players, RR_MAX_PLAYERS, &cam);
            if (n > 0) memcpy(keep, players, sizeof(RR_PLAYER) * (size_t)n);
            keep_cam = cam;
            keep_n = n;
        }
        if (rs.repeated && tick == rs.last_tick) (void)0;
        st.repeated = (int)rs.repeated;
        fst.repeated = rs.repeated;
        st.out_of_order = (int)rs.out_of_order;

        int visible = 0;
        for (int i = 0; i < n; ++i) {
            if (!players[i].valid) continue;
            float sx, sy;
            if (scene_world_to_screen(&cam, players[i].pos, width, height, &sx, &sy)) ++visible;
            else ++st.culled;
        }
        st.projected += visible;

        unsigned long long sig = scene_signature(players, n, &cam);
        if (tick && sig != prev_sig) ++st.dirty_frames;
        prev_sig = sig;

        uint32_t now_ms = (uint32_t)GetTickCount64();
        /* Publication accounting: acquisition is the scene build, which is the
         * analogue of reading the game.
         */
        if (deliver) frame_publish(&fs, &fst, source, 0, n,
                                   cam.valid ? 1 : 0, gen_val, now_ms);
        /* Sequence gap = a frame the renderer never saw. */
        if (deliver && last_seq && fs.seq > last_seq + 1) fst.missing += fs.seq - last_seq - 1;
        if (deliver) last_seq = fs.seq;
        if (deliver && fs.seq && fs.seq == last_seq) { /* repeated handled below */ }

        LARGE_INTEGER t0, t1;
        QueryPerformanceCounter(&t0);
        gpu_begin();
        draw_esp(players, n, &cam, width, height);
        gpu_present();
        QueryPerformanceCounter(&t1);
        double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
        double msd = ms;
        frame_render(&fs, &fst, (uint32_t)(msd < 0 ? 0 : (uint32_t)msd), 16, now_ms + 16, 90);
        st.draw_ms_sum += ms;
        if (ms > st.draw_ms_max) st.draw_ms_max = ms;
        if (tick > 0 && sample_count < (int)(sizeof draw_samples / sizeof draw_samples[0]))
            draw_samples[sample_count++] = ms;
        ++st.frames;

        LARGE_INTEGER after;
        QueryPerformanceCounter(&after);
        double t_ms = (double)(after.QuadPart - pace_start.QuadPart) * 1000.0 / (double)freq.QuadPart;
        double interval = (tick > 0) ? (t_ms - last_t_ms) : 0.0;
        last_t_ms = t_ms;
        if (out) fprintf(out, "%u,%d,%d,%d,%.3f,%.1f,%.2f,%.2f\n",
                         tick, deliver, n, visible, ms, cam.fov, t_ms, interval);
        if (paced) pace_wait(pace_start, freq, fps, tick);
    }

    if (out) fclose(out);
    icon_pack_shutdown();
    gpu_shutdown();

    double avg = st.frames ? st.draw_ms_sum / st.frames : 0.0;
    double p95 = 0.0;
    if (sample_count) {
        qsort(draw_samples, (size_t)sample_count, sizeof draw_samples[0], cmp_double);
        int at = (int)((sample_count - 1) * 0.95);
        p95 = draw_samples[at];
    }
    printf("scene=%s replay=%s fps=%d size=%dx%d ticks=%d\n",
           scene_name(scene), replay_mode_name(mode), fps, width, height, ticks);
    printf("frames=%d dropped=%d repeated=%d out_of_order=%d dirty=%d\n",
           st.frames, st.dropped, st.repeated, st.out_of_order, st.dirty_frames);
    printf("entities_projected=%d culled=%d\n", st.projected, st.culled);
    printf("draw_ms_avg=%.3f draw_ms_p95=%.3f draw_ms_max=%.3f\n", avg, p95, st.draw_ms_max);
    printf("published=%u rejected=%u stale=%u repeated=%u missing=%u\n",
           fst.published, fst.rejected, fst.stale, fst.repeated, fst.missing);
    printf("acquire=%u/%u age=%u/%u render=%u/%u interval=%u/%u (last/max ms)\n",
           fst.acquire_last, fst.acquire_max, fst.age_last, fst.age_max,
           fst.render_last, fst.render_max, fst.interval_last, fst.interval_max);
    printf("age_mean=%u render_mean=%u interval_mean=%u\n",
           frame_age_mean(&fst), frame_render_mean(&fst), frame_interval_mean(&fst));
    if (digest) {
        printf("digest=0x%016llx commands=%u\n",
               (unsigned long long)gpu_digest_value(), gpu_digest_commands());
        gpu_digest_off();
    }
    int result_ok = st.frames == ticks - st.dropped;
    if (perf_gate && p95 > 50.0) result_ok = 0;
    printf("RESULT %s\n", result_ok ? "OK" : "MISMATCH");
    return result_ok ? 0 : 1;
}
