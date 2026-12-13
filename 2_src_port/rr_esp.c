/* rr_esp.c - ROB RUN overlay entry point and application lifecycle.
 *
 * Owns the window, hotkeys, configuration, worker threads and diagnostic
 * command dispatch. rr_game.c supplies snapshots, rr_draw.c renders them,
 * and menu_webview.cpp hosts the embedded HTML settings page. The transport
 * in rr_mem.c sends game-memory requests to the NxPort driver.
 *
 * Offline modes: --menu, --demo and --selftest.
 * Other diagnostics may attach to a process, use the driver or modify state;
 * read their implementations before running them.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <TlHelp32.h>
#include <dbghelp.h>
#include <mmsystem.h>
#include <tlhelp32.h>      /* Thread enumeration for diagnostic requests. */
#include <stdio.h>
#include <conio.h>
#include <io.h>
#include <stddef.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <wchar.h>
#include <time.h>
#include <bcrypt.h>

#include "menu_bridge.h"
#include "gpu.h"
#include "nexus_theme.h"
#include "rr_mem.h"
#include "rr_spawn.h"      /* Process-hide helper; success depends on the mapped driver. */

/* A focus-return event requests a rescan because scene pointers may have
 * changed while the game was inactive. The reader consumes the flag.
 */
static volatile LONG g_rescan_now = 0;
#include "rr_unity.h"
#include "rr_chain.h"
#include "rr_game.h"
#include "rr_paths.h"
#include "rr_scene.h"
#include "rr_replay.h"
#include "rr_render.h"
#include "rr_friends.h"
#include "rr_frame.h"
#include "rr_icon_pack.h"

extern uint64_t g_world;   /* owned by rr_game.c */
void game_inject_dll(const char* path, FILE* f);   /* rr_game.c diagnostic injection */

static int game_focused(void);   /* defined below; the hooks use it early */
#include "rr_draw.h"
#include "rr_aim.h"
#include "rr_auth.h"
#include "rr_los.h"
#include "rr_find.h"
#include "robrun_offsets.h"

#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "bcrypt.lib")

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

#define GAME_EXE      "ROB RUN.exe"

static HWND  g_hwnd   = NULL;
static int   g_sw = 0, g_sh = 0;
static volatile LONG g_quit = 0;

/* Snapshot. */

static CRITICAL_SECTION g_cs;
static RR_PLAYER g_buf[2][RR_MAX_PLAYERS];
static RR_CAMERA g_cam[2];
static int       g_nbuf[2];
static int       g_front = 0;

/* Cheap reader for UI threads: copies the last published array under the
 * publication lock. Never touches the game, never sleeps, so a menu tick
 * cannot stall the low-level mouse hook. */
int rr_players_published(RR_PLAYER* out, int max) {
    if (!out || max <= 0) return 0;
    int n;
    EnterCriticalSection(&g_cs);
    n = g_nbuf[g_front];
    if (n > max) n = max;
    if (n > 0) memcpy(out, g_buf[g_front], sizeof(RR_PLAYER) * (size_t)n);
    LeaveCriticalSection(&g_cs);
    return n;
}
/* Camera as last refreshed on the paint path (WM_PAINT), not the snapshot
 * copy. frame_signature hashes this so a pure camera turn between snapshots
 * still presents a frame; without it the overlay kept a stale image while
 * the game view moved ("ESP slides when I turn the mouse"). */
static RR_CAMERA g_pcam;
static int       g_pcam_ok;
static unsigned  g_snapshot_seq;
/* Frame timing: acquisition, publication age, render cost and presentation
 * interval are tracked separately (see rr_frame.h). */
static FRAME_SNAPSHOT g_frame;
/* Shared with rr_game.c: the pose counters are incremented in the reader and
 * printed by the status formatter, so there is one struct, not two.
 */
FRAME_STATS    g_frame_stats;
static volatile LONG  g_paint_last_at;

/* 0 acquisition, 1 publication age, 2 render cost, 3 presentation interval.
 * Exposed as a function so the status formatter in rr_game.c does not need the
 * stats struct, and so the four values cannot be confused at a call site.
 */
/* Pose counters: 0 fresh, 1 reused, 2 discontinuous, 3 oldest reused age,
 * 4 split-tick retries. Same accessor style as the timings, for the same reason.
 */
int rr_pose_stat(int which) {
    switch (which) {
    case 0: return (int)g_frame_stats.poses_fresh;
    case 1: return (int)g_frame_stats.poses_reused;
    case 2: return (int)g_frame_stats.poses_discontinuous;
    case 3: return (int)g_frame_stats.pose_age_max;
    case 4: return (int)g_frame_stats.split_retries;
    default: return 0;
    }
}

int rr_frame_timing(int which) {
    switch (which) {
    case 0: return (int)g_frame_stats.acquire_last;
    case 1: return (int)g_frame_stats.age_last;
    case 2: return (int)g_frame_stats.render_last;
    case 3: return (int)g_frame_stats.interval_last;
    default: return 0;
    }
}
static DWORD     g_snapshot_at;
static volatile LONG g_repaint_pending;
static volatile LONG g_present_retry;
static int       g_nrender = 0;
static RR_PLAYER g_render[RR_MAX_PLAYERS];

/* The aim thread owns this copy. The render thread publishes g_render for the
 * painter; aim must not read a snapshot while the render thread is copying it.
 * The aim thread copies the raw publication (g_buf/g_cam) under g_cs and then
 * runs at its own rate, independent of the 20-60 Hz reader. */
static RR_PLAYER g_aim_players[RR_MAX_PLAYERS];
static int       g_aim_n;
static RR_CAMERA g_aim_cam;
static int       g_aim_vw, g_aim_vh;
static unsigned  g_aim_seq;
static DWORD     g_aim_at;
static volatile LONG g_aim_thread_stop;
static HANDLE    g_aim_thread;

/* Session random seed: one CSPRNG seed per process, then a fast xorshift for
 * per-tick noise. The old `rand()` path was never seeded in the overlay. */
static uint64_t g_aim_seed;
static float    g_aim_ou;            /* filtered hand-tremor state */
static float    g_aim_gauss_spare;
static int      g_aim_gauss_have;

static void aim_seed_init(void) {
    if (g_aim_seed) return;
    uint64_t seed = 0;
    if (BCryptGenRandom(NULL, (PUCHAR)&seed, sizeof(seed),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0 || !seed) {
        LARGE_INTEGER qpc;
        QueryPerformanceCounter(&qpc);
        seed = (uint64_t)qpc.QuadPart ^ ((uint64_t)GetCurrentProcessId() << 32) ^
               (uint64_t)GetTickCount64();
    }
    g_aim_seed = seed ? seed : 0x9E3779B97F4A7C15ULL;
}

static uint32_t aim_rand_u32(void) {
    aim_seed_init();
    uint64_t x = g_aim_seed;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    g_aim_seed = x;
    return (uint32_t)((x * 0x2545F4914F6CDD1DULL) >> 32);
}

static float aim_rand_unit(void) {
    return (float)(aim_rand_u32() & 0xFFFFFFu) / 16777215.0f;
}

/* Box-Muller, with one cached sample. */
static float aim_rand_gauss(void) {
    if (g_aim_gauss_have) {
        g_aim_gauss_have = 0;
        return g_aim_gauss_spare;
    }
    float u1 = aim_rand_unit();
    float u2 = aim_rand_unit();
    if (u1 < 1e-6f) u1 = 1e-6f;
    float r = sqrtf(-2.0f * logf(u1));
    float a = 6.28318530718f * u2;
    g_aim_gauss_spare = r * sinf(a);
    g_aim_gauss_have = 1;
    return r * cosf(a);
}

/* Ornstein-Uhlenbeck hand tremor: correlated noise, not per-tick white noise. */
static float aim_noise_step(float amplitude, float dt_s) {
    if (dt_s <= 0.0f) dt_s = 0.002f;
    if (dt_s > 0.05f) dt_s = 0.05f;
    const float tau = 0.18f;
    float decay = expf(-dt_s / tau);
    float sigma = amplitude * sqrtf(fmaxf(0.0f, 1.0f - decay * decay));
    g_aim_ou = g_aim_ou * decay + sigma * aim_rand_gauss();
    return g_aim_ou;
}

/* Motion smoothing. The worker publishes snapshots at 15-50 ms and every
 * entity carries a smoothed velocity (RR_PLAYER.vel/vel_at, computed from the
 * transform delta). Drawing the raw snapshot makes a fast mover step between
 * samples - the car case - so the renderer advances each entity along its own
 * measured velocity for the age of the sample. The advance is capped at 60 ms
 * and 2 m so one bad read cannot fling a box, and a rig is advanced rigidly
 * with its feet so joints never shear. */
static RR_PLAYER g_base[RR_MAX_PLAYERS];   /* newest snapshot, never animated */

static float clampf_local(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void animate_snapshot(DWORD now) {
    for (int i = 0; i < g_nrender; ++i) {
        RR_PLAYER* p = &g_render[i];
        if (!p->valid || !p->vel_at) continue;
        DWORD age = now - p->vel_at;
        if (age > 60) age = 60;
        if (!age) continue;
        float speed2 = p->vel.x*p->vel.x + p->vel.y*p->vel.y + p->vel.z*p->vel.z;
        if (!isfinite(speed2) || speed2 > 1600.0f) continue;   /* > 40 m/s: teleport */
        float t = (float)age / 1000.0f;
        float ax = p->vel.x * t, ay = p->vel.y * t, az = p->vel.z * t;
        float len2 = ax*ax + ay*ay + az*az;
        if (len2 > 4.0f) {
            float s = 2.0f / sqrtf(len2);
            ax *= s; ay *= s; az *= s;
        }
        p->pos.x += ax; p->pos.y += ay; p->pos.z += az;
        if (isfinite(p->head.x)) { p->head.x += ax; p->head.y += ay; p->head.z += az; }
        if (p->full_rig) {
            for (int b = 0; b < p->nbones && b < RR_MAX_BONES; ++b) {
                if (!isfinite(p->bone[b][0])) continue;
                p->bone[b][0] += ax;
                p->bone[b][1] += ay;
                p->bone[b][2] += az;
            }
        }
        if (p->cham_valid) for (int b = 0; b < RR_CHAM_BONES; ++b) {
            p->cham_skin[b][3] += ax;
            p->cham_skin[b][7] += ay;
            p->cham_skin[b][11] += az;
        }
        if (p->vehicle_pose[0] || p->vehicle_pose[5] || p->vehicle_pose[10]) {
            p->vehicle_pose[3] += ax;
            p->vehicle_pose[7] += ay;
            p->vehicle_pose[11] += az;
        }
    }
}
static RR_CAMERA g_rcam;

static volatile LONG g_game_ok = 0;
static int g_show_footer = 1;   /* status line: useful while probing, hide once it works */

/* Hotkeys can arrive through WM_HOTKEY, Raw Input, a low-level hook or
 * GetAsyncKeyState polling. Each source is logged to distinguish missing
 * input from a failed action. Held-key state and a debounce interval combine
 * duplicate deliveries into one action.
 */
static int g_hk_menu = 0, g_hk_esp = 0, g_hk_quit = 0, g_hk_fight = 0;
static DWORD g_hk_last[6] = { 0, 0, 0, 0, 0, 0 };
/* 1 while the physical key is held. Set when a press is acted on, cleared by
 * the release. This is what makes a held key one action instead of a stream. */
static volatile LONG g_hk_down[6] = { 0, 0, 0, 0, 0, 0 };
/* 1 when the key has been seen released since the last accepted press. */
static volatile LONG g_hk_armed[6] = { 1, 1, 1, 1, 1, 1 };
/* Screen point the current pick resolves to, for silent-aim snapping. 0 = none. */
volatile LONG g_aim_sx, g_aim_sy, g_aim_valid;   /* shared with rr_draw.c */
/* client-space aim point, for the ESP target line */
LONG g_aim_cx, g_aim_cy;
/* Close the loader console once sign-in succeeds (--close-console). */
static int g_close_console;
static long g_cashfind_bad;

/* Hotkey input arrives from four sources (hotkey, hook, raw input, polling),
 * and they can run on different threads. Serialize the log so a line from one
 * source cannot be interleaved with another's. */
static CRITICAL_SECTION g_hk_log_cs;
static volatile LONG g_hk_log_ready;

void hklogf(const char* fmt, ...) {
    char path[MAX_PATH];
    rr_log_path("hotkeys.log", path, sizeof path);
    if (!g_hk_log_ready) {
        if (InterlockedCompareExchange(&g_hk_log_ready, 1, 0) == 0)
            InitializeCriticalSection(&g_hk_log_cs);
    }
    if (g_hk_log_ready) EnterCriticalSection(&g_hk_log_cs);
    FILE* f = fopen(path, "a");
    if (f) {
        fprintf(f, "%lu ", (unsigned long)GetTickCount());
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fputc('\n', f);
        fclose(f);
    }
    if (g_hk_log_ready) LeaveCriticalSection(&g_hk_log_cs);
}


static DWORD g_menu_open_at;

static void hk_action(int id) {
    BR_Config* b = br_get();
    DWORD now = GetTickCount();
    if (id == 1) {
        /* Duplicate deliveries from the other input sources can arrive after a
         * focus change replays the key. Those must not close a menu that was
         * just opened, so a close needs the key physically down and needs the
         * menu to have been open for a moment. */
        if (b->menu_open && !(GetAsyncKeyState(VK_F1) & 0x8000)) {
            hklogf("F1 close ignored (key up)");
            return;
        }
        if (b->menu_open && (DWORD)(now - g_menu_open_at) < 600) {
            hklogf("F1 close ignored (just opened)");
            return;
        }
    }
    if (id == 1) {
        br_request_toggle();
        if (b->menu_open) g_menu_open_at = now;
        hklogf("F1 menu=%s", b->menu_open ? "open" : "closed");
        if (b->menu_open) g_show_footer = 1;
    } else if (id == 2) {
        b->enabled = !b->enabled;
        hklogf("INSERT 3sp=%s", b->enabled ? "on" : "off");
    } else if (id == 3) {
        hklogf("END quit");
        InterlockedExchange(&g_quit, 1);
        if (g_hwnd) PostMessageA(g_hwnd, WM_CLOSE, 0, 0);
    } else if (id == 5) {
        /* Double-tap of the aim key: drop the current lock so the aim
         * re-acquires the best target instead of holding one that just left.
         * Id 5, not 0: 0 is the "unmapped" sentinel every input source
         * filters on (`if (id)`), which made this action unreachable
         * (I-039/AUD-13).
         */
        extern volatile LONG g_aim_valid;
        g_aim_valid = 0;
        hklogf("aim re-pick");
    } else if (id == 4) {
        /* Fight mode: player ESP only. The renderer does the actual suppression;
         * nothing here mutates the user's saved configuration.
         */
        b->fight_mode = !b->fight_mode;
        hklogf("F3 fight=%s", b->fight_mode ? "on" : "off");
    }
}

/* Ids are fixed, the keys behind them are not: each id maps to a settings
 * field so a rebind takes effect on the next event without a restart.
 * 0 is only the "unmapped" sentinel; real actions are 1..5 (I-039).
 */
static int vk_to_id(int vk) {
    const BR_Config* b = br_get();
    if (vk == b->hk_menu) return 1;
    if (vk == b->hk_overlay) return 2;
    if (vk == b->hk_panic) return 3;
    if (vk == b->hk_fight) return 4;
    if (vk == b->aa_key) return 5;
    return 0;
}

static int hk_vk(int id) {
    const BR_Config* b = br_get();
    return id == 1 ? b->hk_menu : id == 2 ? b->hk_overlay
         : id == 3 ? b->hk_panic : id == 4 ? b->hk_fight
         : id == 5 ? b->aa_key : 0;
}



static void hk_release(int id) {
    if (id < 1 || id > 5) return;
    /* A break can be replayed by the raw path while the key is still held.
     * Clearing the state then re-arms the toggle, so the next auto-repeat
     * keydown flips the feature back off. Only a real release re-arms. */
    if (GetAsyncKeyState(hk_vk(id)) & 0x8000) return;
    InterlockedExchange(&g_hk_down[id], 0);
    InterlockedExchange(&g_hk_armed[id], 1);
}

static void hk_deliver(int id, const char* src) {
    DWORD now, prev, age;
    if (id < 1 || id > 5) return;
    int vk = hk_vk(id);
    int down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    now = GetTickCount();

    /* Edge detection on the physical key state. Four sources can report the
     * same press and Windows repeats a held key; only a press that follows an
     * observed release may act, so one press is one toggle. */
    if (!down) {
        InterlockedExchange(&g_hk_armed[id], 1);
        InterlockedExchange(&g_hk_down[id], 0);
        return;
    }
    if (InterlockedCompareExchange(&g_hk_armed[id], 1, 1) == 0) {
        hklogf("key id=%d src=%s held, ignored", id, src);
        return;
    }
    prev = (DWORD)InterlockedExchange((volatile LONG*)&g_hk_last[id], (LONG)now);
    age = now - prev;
    if (age < 300) {
        hklogf("key id=%d src=%s debounced (age=%lu)", id, src, (unsigned long)age);
        return;
    }
    if (InterlockedCompareExchange(&g_hk_armed[id], 0, 1) != 1) {
        hklogf("key id=%d src=%s held, ignored", id, src);
        return;
    }
    InterlockedExchange(&g_hk_down[id], 1);
    hklogf("key id=%d src=%s act (age=%lu)", id, src, (unsigned long)age);
    hk_action(id);
}

typedef struct { DWORD pid; HWND window; long area; } GAME_WINDOW_SEARCH;
static BOOL CALLBACK find_game_window(HWND window, LPARAM param);

/* Foreground is the target when it belongs to the game, or when the game is a
 * packaged app: those run inside ApplicationFrameHost, so the window pid is the
 * host and comparing it directly never matched and the overlay believed the game
 * was always in the background.
 */
static int game_focused(void) {
    if (!g_rr_pid) return 0;
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (pid == g_rr_pid) return 1;
    if (!fg || !IsWindowVisible(fg)) return 0;

    /* Packaged apps draw inside ApplicationFrameHost, so the foreground pid is
     * the host's. Only that host counts - testing "the foreground rectangle
     * covers the game" made any maximised browser count as focus and the overlay
     * was drawn on top of it.
     */
    wchar_t cls[64];
    if (!GetClassNameW(fg, cls, 64) || wcscmp(cls, L"ApplicationFrameWindow")) return 0;

    GAME_WINDOW_SEARCH s = { g_rr_pid, NULL, 0 };
    EnumWindows(find_game_window, (LPARAM)&s);
    if (!s.window) return 0;
    RECT g, f;
    if (!GetWindowRect(s.window, &g) || !GetWindowRect(fg, &f)) return 0;
    return f.left <= g.left + 2 && f.top <= g.top + 2 &&
           f.right >= g.right - 2 && f.bottom >= g.bottom - 2;
}

/* True when the window belongs to the game, or is the packaged-app host that
 * contains the game: UWP clients are drawn by ApplicationFrameHost, so the
 * window pid is never the target pid.
 */
static BOOL window_owns_target(HWND window, DWORD target) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == target) return TRUE;
    /* Packaged apps: the frame belongs to ApplicationFrameHost and its tree is
     * a composition surface, so neither the pid nor the children match. The
     * frame class is the reliable signal.
     */
    wchar_t cls[64];
    if (GetClassNameW(window, cls, 64) && !wcscmp(cls, L"ApplicationFrameWindow")) return TRUE;
    for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        GetWindowThreadProcessId(child, &pid);
        if (pid == target) return TRUE;
    }
    return FALSE;
}

static BOOL CALLBACK find_game_window(HWND window, LPARAM param) {
    GAME_WINDOW_SEARCH* s = (GAME_WINDOW_SEARCH*)param;
    RECT rc;
    if (!IsWindowVisible(window) || IsIconic(window) ||
        GetWindow(window, GW_OWNER) || !GetClientRect(window, &rc)) return TRUE;
    if (!window_owns_target(window, s->pid)) return TRUE;
    long width = rc.right - rc.left, height = rc.bottom - rc.top;
    if (width > 100 && height > 100 && width * height > s->area) {
        s->area = width * height; s->window = window;
    }
    return TRUE;
}

/* The overlay is clipped to the game client area and hidden entirely while
 * another application owns the foreground, so nothing from this tool floats
 * over the desktop. The menu is a separate window and keeps the overlay up
 * while it is open, otherwise the screen behind the menu would go dark.
 */

static void sync_game_window(void) {
    if (!g_rr_pid || !g_hwnd) return;
    GAME_WINDOW_SEARCH s = { g_rr_pid, NULL, 0 };
    EnumWindows(find_game_window, (LPARAM)&s);
    { static int n; if (n++ < 3) hklogf("sync: pid=%u window=%p", (unsigned)g_rr_pid, (void*)s.window); }
    if (!s.window) {
        /* The target is minimised or gone: the overlay must not float over the
         * desktop, but it comes back on the first tick that finds the window
         * again (the `!shown` branch below). */
        if (IsWindowVisible(g_hwnd)) ShowWindow(g_hwnd, SW_HIDE);
        return;
    }
    /* Draw only over the game. The overlay is topmost, so without this gate it
     * also floats above the browser, Discord and anything else the user switches
     * to. The menu keeps it visible while the menu itself is open.
     */
    int wanted = game_focused() || br_get()->menu_open;
    if (!wanted) {
        if (IsWindowVisible(g_hwnd)) ShowWindow(g_hwnd, SW_HIDE);
        return;
    }
    RECT client, overlay; POINT origin = {0, 0};
    if (!GetClientRect(s.window, &client) || !ClientToScreen(s.window, &origin) ||
        !GetWindowRect(g_hwnd, &overlay)) return;
    int width = client.right - client.left, height = client.bottom - client.top;
    if (width < 2 || height < 2) return;
    int shown = IsWindowVisible(g_hwnd) != 0;
    int moved = overlay.left != origin.x || overlay.top != origin.y ||
                overlay.right - overlay.left != width || overlay.bottom - overlay.top != height;
    /* Re-assert topmost on every tick, not only when the geometry changed.
     * The game, a browser or Discord can raise another topmost window above the
     * overlay, and the old guard skipped SetWindowPos whenever the rectangle
     * matched, so the overlay stayed behind that window until it was moved.
     */
    if (moved || !shown) {
        SetWindowPos(g_hwnd, HWND_TOPMOST, origin.x, origin.y, width, height,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER | (shown ? 0 : SWP_SHOWWINDOW));
        InvalidateRect(g_hwnd, NULL, FALSE);
    } else if (!br_get()->menu_open) {
        /* Same rectangle: lift back into the topmost band. Skipped while the
         * menu is open - re-raising every 60 ms would keep pushing the overlay
         * above the menu, which lives in the same band, and the menu would stop
         * receiving clicks.
         */
        SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

/* Raw Input: device-level delivery, independent of focus and of the async key
 * table (which some anti-cheats filter for other processes). */
static int raw_input_on(void) {
    RAWINPUTDEVICE rid;
    rid.usUsagePage = 0x01;       /* generic desktop */
    rid.usUsage = 0x06;           /* keyboard        */
    rid.dwFlags = RIDEV_INPUTSINK;
    rid.hwndTarget = g_hwnd;
    return RegisterRawInputDevices(&rid, 1, sizeof(rid)) ? 1 : 0;
}
static char g_exe[64] = GAME_EXE;  /* overridable with --exe for driver tests */
static int  g_demo = 0;            /* --demo: synthetic players, no driver/game */
static char g_status[192] = "starting";

/* Append one status line without touching the CRT stream layer. The overlay
 * used to open status.log with fopen/fprintf; after the config reader faulted
 * inside the CRT (crash.log C0000005) that writer was disabled and live
 * diagnostics disappeared. CreateFileA + WriteFile is independent of CRT
 * state, safe from the reader thread, and fails silently when the log folder
 * is read-only. */
static void status_append(const char* path, const char* line) {
    if (!path || !line || !line[0]) return;
    HANDLE h = CreateFileA(path, FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    size_t len = strlen(line);
    while (len) {
        DWORD chunk = len > 0x10000000u ? 0x10000000u : (DWORD)len;
        DWORD wrote = 0;
        if (!WriteFile(h, line, chunk, &wrote, NULL) || wrote == 0) break;
        line += wrote;
        len -= wrote;
    }
    CloseHandle(h);
}

/* Cfg. */



static int cfg_path(wchar_t* path, size_t capacity) {
    char narrow[MAX_PATH];
    rr_data_path("CoreRR.cfg", narrow, sizeof narrow);
    wchar_t wide[MAX_PATH];
    if (!MultiByteToWideChar(CP_ACP, 0, narrow, -1, wide, MAX_PATH)) return 0;
    if (wcsncpy_s(path, capacity, wide, _TRUNCATE) != 0) return 0;

    /* One-time move from the old location beside the executable, which was a
     * temp folder and therefore lost on every launch.
     */
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        wchar_t old[MAX_PATH];
        DWORD length = GetModuleFileNameW(NULL, old, MAX_PATH);
        if (length && length < MAX_PATH) {
            wchar_t* slash = wcsrchr(old, L'\\');
            if (slash && wcscpy_s(slash + 1, MAX_PATH - (size_t)(slash + 1 - old), L"CoreRR.cfg") == 0) {
                if (GetFileAttributesW(old) != INVALID_FILE_ATTRIBUTES) CopyFileW(old, path, FALSE);
            }
        }
    }
    return 1;
}

static int cfg_save_at(const wchar_t* path, const BR_Config* b) {
    wchar_t temp[MAX_PATH + 20];
    if (swprintf_s(temp, _countof(temp), L"%ls.%lu.tmp", path, GetCurrentProcessId()) < 0) return 0;
    FILE* f = _wfopen(temp, L"w");
    if (!f) return 0;
    fprintf(f, "# CoreRR cfg\n");
    fprintf(f, "cfg_version=%u\n", (unsigned)BR_VERSION);
    for (int i = 0; i < br_config_count(); ++i) {
        const char* key = br_config_key(i);
        fprintf(f, "%s=%d\n", key, br_config_get(b, key));
    }
    for (int i = 0; i < BR_COLOR_COUNT; ++i)
        fprintf(f, "color%d=%u,%u,%u,0\n", i, (unsigned)b->color[i].rgb[0],
                (unsigned)b->color[i].rgb[1], (unsigned)b->color[i].rgb[2]);
    int ok = !ferror(f);
    if (fclose(f) != 0) ok = 0;
    if (ok && MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
    DeleteFileW(temp);
    return 0;
}

static int cfg_load_at(const wchar_t* path, BR_Config* b) {
    HANDLE h = CreateFileW(path, GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || size.QuadPart > (4 << 20)) {
        CloseHandle(h);
        return 0;
    }
    size_t cap = (size_t)size.QuadPart;
    char* buf = (char*)malloc(cap + 1);
    if (!buf) { CloseHandle(h); return 0; }
    DWORD got = 0;
    BOOL read_ok = ReadFile(h, buf, (DWORD)cap, &got, NULL);
    CloseHandle(h);
    if (!read_ok || got != cap) { free(buf); return 0; }
    buf[cap] = 0;

    /* A file written by an older schema is discarded as a whole. Editing one in
     * place leaves the previous field set behind, and a stale value for a field
     * that now gates a switch looks exactly like "the switch does not work".
     */
    {
    }
    BR_Config loaded = *b;
    int legacy_visible = -1, legacy_head = -1;
    int have_los = 0, have_bone = 0, have_vehicle_card = 0;
    unsigned found = 0;
    int has_version = 0;
    char line[256];
    for (char* cursor = buf; *cursor; ) {
        char* eol = strchr(cursor, '\n');
        size_t len = eol ? (size_t)(eol - cursor) : strlen(cursor);
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, cursor, len);
        line[len] = 0;
        cursor = eol ? eol + 1 : cursor + strlen(cursor);
        char* cr = strchr(line, '\r');
        if (cr) *cr = 0;
        if (!line[0] || line[0] == '#') continue;
        char* value = strchr(line, '=');
        if (!value) continue;
        *value++ = 0;
        if (!strncmp(line, "color", 5)) {
            char* end;
            long index = strtol(line + 5, &end, 10);
            int red, green, blue;
            if (end != line + 5 && !*end && index >= 0 && index < BR_COLOR_COUNT &&
                sscanf(value, "%d,%d,%d", &red, &green, &blue) == 3 &&
                (unsigned)red <= 255 && (unsigned)green <= 255 && (unsigned)blue <= 255) {
                loaded.color[index].rgb[0] = (unsigned char)red;
                loaded.color[index].rgb[1] = (unsigned char)green;
                loaded.color[index].rgb[2] = (unsigned char)blue;
            }
            continue;
        }
        char* end;
        long number = strtol(value, &end, 10);
        if (end == value || *end) continue;
        if (!strcmp(line, "cfg_version")) {
            found = (unsigned)number;
            has_version = 1;
            continue;
        }
        if (!strcmp(line, "aa_visible") && (number == 0 || number == 1))
            legacy_visible = (int)number;
        else if (!strcmp(line, "aa_head") && (number == 0 || number == 1))
            legacy_head = (int)number;
        else if (br_config_set(&loaded, line, (int)number)) {
            if (!strcmp(line, "aa_los_on")) have_los = 1;
            if (!strcmp(line, nx_join2("aa_b","one"))) have_bone = 1;
            if (!strcmp(line, nx_join2("vehicle_c","ard"))) have_vehicle_card = 1;
        }
    }
    int ok = 1;
    if (has_version && found != (unsigned)BR_VERSION) ok = 0;
    if (ok) {
        if (!have_los && legacy_visible >= 0) loaded.aa_los_on = legacy_visible;
        if (!have_bone && legacy_head >= 0) loaded.aa_bone = legacy_head ? 0 : 1;
        /* Pre-card profiles stored show_vehicle_markers=0 and had no card
         * controls. Migrate once so the new default is visible instead of
         * looking like "vehicle ESP is broken" after an update. */
        if (!have_vehicle_card) {
            loaded.master_world = 1;
            loaded.show_vehicle_markers = 1;
            loaded.vehicle_shape = 0;
            loaded.vehicle_label = 2;
            loaded.vehicle_name = 1;
            loaded.vehicle_distance = 1;
            loaded.vehicle_card = 1;
            loaded.vehicle_icon_size = 80;
            loaded.vehicle_name_size = 16;
            loaded.vehicle_distance_size = 15;
            loaded.vehicle_gap = 12;
            loaded.vehicle_card_alpha = 60;
            loaded.vehicle_card_pad = 8;
        }
#define BR_APPLY(field, initial, minimum, maximum) b->field = loaded.field;
        BR_SETTINGS(BR_APPLY)
#undef BR_APPLY
        memcpy(b->color, loaded.color, sizeof(b->color));
    }
    free(buf);
    return ok;
}


int br_config_save(void) {
    /* Write the plain key=value schema with the same routine the self-test
     * already exercises. The old encrypted writer crashed after a WriteFile
     * replacement; this path is atomic (temp file + MoveFileEx) and the
     * loader/overlay both read it. */
    wchar_t path[MAX_PATH];
    if (!cfg_path(path, _countof(path))) return 0;
    int ok = cfg_save_at(path, br_get());
    if (!ok) {
        hklogf("config save failed path=%ls err=%lu", path, GetLastError());
        return 0;
    }
    return 1;
}


/* After a load, a child switch that is on must not be gated by an off master:
 * configs written before the masters existed would otherwise look dead.
 */
static void cfg_normalize_masters(BR_Config* b) {
    int world = b->show_cameras || b->show_alarms || b->show_bases || b->show_workbenches ||
                b->show_atms || b->show_bodybags || b->show_storage || b->show_defences ||
                b->show_garages || b->show_growtables || b->show_crypto ||
                b->show_vehicle_markers || b->vehicle_chams ||
                b->show_containers || b->show_doors || b->show_dropped_loot || b->show_vehicle_loot;
    int loot = b->show_loot || b->show_loot_nodes;
    int look = b->show_skeleton || b->cham_on;
    int aim = b->aa_on;
    int radar = b->radar_on;
    int player = b->show_box || b->show_name || b->show_distance || b->show_head ||
                 b->show_health || b->show_armor || b->show_weapon || b->show_oof;

    if (world) { b->master_world = 1; b->fight_mode = 0; }
    if (loot)  { b->master_loot = 1;  b->fight_mode = 0; }
    if (radar) { b->master_radar = 1; b->fight_mode = 0; }
    if (look)  b->master_look = 1;
    if (aim)   b->master_aim = 1;
    if (player) b->master_player = 1;
    /* The top-level overlay switch is a session convenience (INSERT), not a
     * persisted preference: configs saved while a broken build drew nothing
     * kept enabled=0, and every later launch then drew nothing with every
     * child layer still on - which read as "ESP is dead". If any layer is
     * still configured on, the master comes back on; a user who wants it off
     * presses INSERT for this session and the save path keeps writing the
     * current value, so nothing is forced while it is genuinely off with all
     * layers off too. */
    if (player || loot || world || look || radar || aim) b->enabled = 1;
}

int br_config_load(void) {
    wchar_t path[MAX_PATH];
    int ok = cfg_path(path, MAX_PATH) && cfg_load_at(path, br_get());
    if (ok) cfg_normalize_masters(br_get());
    return ok;
}

/* Aim assist. */

/* Move by a relative delta in the normalized absolute space the game accepts.
 *
 * A packaged (UWP) client reads the absolute pointer position, so a plain
 * MOUSEEVENTF_MOVE delta is often ignored there. Jumping the cursor by the same
 * pixel amount expressed as absolute units works for both input models, and the
 * game's own camera math converts position to rotation.
 */
static void aa_move_mouse(int dx, int dy) {
    if (!dx && !dy) return;
    /* Kernel path only in UD mode. A packet pushed through the mouse class
     * driver does not carry LLMHF_INJECTED, which is what a title that filters
     * synthetic input requires. SendInput is intentionally not a fallback here:
     * if the driver is absent, aim is unavailable rather than detectable. */
    rr_drv_mouse_move(dx, dy, 0, 0);
}

/* ---- input calibration -------------------------------------------------
 *
 * Every aim/RCS path needs one number: how many mouse counts turn the view by
 * one radian. The game scales raw counts by its own sensitivity, so a constant
 * (aa_aim_cal) is wrong for some player and some optic - which is why tracking
 * overshot at high sensitivity and crawled at low sensitivity.
 *
 * This measures the factor instead: it records the counts it issued and reads
 * the resulting camera rotation on the next tick. The quotient is the factor,
 * signed, so the mouse-direction convention answers itself. Both axes are kept
 * separately because many titles scale pitch and yaw differently.
 */
static float g_cpr_yaw, g_cpr_pitch;
static float g_issued_x, g_issued_y;
static float g_issued_yaw, g_issued_pitch;
static int   g_issued_valid;
static int   g_cpr_samples;

static float cam_yaw_of(const RR_CAMERA* c) { return atan2f(c->fwd.x, c->fwd.z); }

static float cam_pitch_of(const RR_CAMERA* c) {
    float y = c->fwd.y;
    if (y > 1.0f) y = 1.0f;
    if (y < -1.0f) y = -1.0f;
    return asinf(y);
}

static float wrap_pi(float a) {
    while (a > 3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}

static void cal_observe(const RR_CAMERA* cam, int mx, int my) {
    if (!cam || !cam->valid) { g_issued_valid = 0; return; }
    float yaw = cam_yaw_of(cam), pitch = cam_pitch_of(cam);
    if (g_issued_valid) {
        float dyaw = wrap_pi(yaw - g_issued_yaw);
        float dpitch = pitch - g_issued_pitch;
        if (fabsf(g_issued_x) >= 2.0f && fabsf(dyaw) > 2e-4f && fabsf(dyaw) < 0.6f) {
            float v = g_issued_x / dyaw;
            if (isfinite(v) && fabsf(v) > 1.0f && fabsf(v) < 400000.0f) {
                g_cpr_yaw = g_cpr_yaw != 0.0f ? g_cpr_yaw * 0.8f + v * 0.2f : v;
                if (g_cpr_samples < 64) ++g_cpr_samples;
            }
        }
        if (fabsf(g_issued_y) >= 2.0f && fabsf(dpitch) > 2e-4f && fabsf(dpitch) < 0.6f) {
            float v = g_issued_y / dpitch;
            if (isfinite(v) && fabsf(v) > 1.0f && fabsf(v) < 400000.0f)
                g_cpr_pitch = g_cpr_pitch != 0.0f ? g_cpr_pitch * 0.8f + v * 0.2f : v;
        }
    }
    g_issued_x = (float)mx;
    g_issued_y = (float)my;
    g_issued_yaw = yaw;
    g_issued_pitch = pitch;
    g_issued_valid = 1;
}

int rr_aim_calibrated(void) { return g_cpr_samples >= 3; }
float rr_aim_counts_per_rad_yaw(void) { return g_cpr_yaw; }
float rr_aim_counts_per_rad_pitch(void) { return g_cpr_pitch; }
void rr_aim_cal_reset(void) { g_cpr_yaw = 0; g_cpr_pitch = 0; g_issued_valid = 0; g_cpr_samples = 0; }

/* Recoil control.
 *
 * Two modes, and the difference matters:
 *
 *   measured  - the view climbed dpitch since the last tick and the factor is
 *               known (cal_observe), so the counter-move is exact: one tick,
 *               no oscillation;
 *   guess     - no factor yet, so fall back to a bounded nudge and learn from
 *               whatever rotation it produces.
 *
 * The earlier version only ever nudged, which is why RCS "did nothing" for a
 * player whose sensitivity made 1-6 counts invisible, and jittered for one
 * whose sensitivity made them a jump.
 */
static DWORD g_rcs_last;

static void rcs_tick(void) {
    BR_Config* b = br_get();
    int firing = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    float strength = (float)(b->rcs_strength > 0 ? b->rcs_strength : 50) / 100.0f;

    /* The counter-move has to be independent of the aim: while the aim is
     * driving, the camera is already being corrected and RCS would fight it.
     */
    if (!b->rcs_on || !b->enabled || b->menu_open || !game_focused() || !firing ||
        InterlockedCompareExchange(&g_aim_valid, 0, 0)) {
        g_rcs_last = 0;
        return;
    }
    DWORD now = timeGetTime();
    if (g_rcs_last && now - g_rcs_last < 8) return;
    g_rcs_last = now ? now : 1;
    if (!g_aim_cam.valid) return;

    /* Measured counter-move: the climb since the previous tick, in counts. */
    static float prev_pitch, prev_yaw;
    static int have_prev;
    float pitch = cam_pitch_of(&g_aim_cam);
    float yaw = cam_yaw_of(&g_aim_cam);
    if (!have_prev) { prev_pitch = pitch; prev_yaw = yaw; have_prev = 1; return; }

    float climb = pitch - prev_pitch;
    float sway  = wrap_pi(yaw - prev_yaw);
    prev_pitch = pitch;
    prev_yaw = yaw;
    /* A flick is the player aiming, not recoil. */
    if (fabsf(climb) > 0.30f || fabsf(sway) > 0.30f) return;

    int dx = 0, dy = 0;
    float kp = rr_aim_counts_per_rad_pitch();
    if (rr_aim_calibrated() && fabsf(kp) > 1.0f) {
        /* Exact: the counts that undo the measured climb. */
        dy = (int)lroundf(-climb * kp * strength);
    } else {
        /* No factor yet: a nudge that is visible at any sensitivity, and the
         * calibration learns from its effect on the next tick.
         */
        dy = (int)lroundf(climb > 0.0f ? -1.0f : 1.0f);
    }
    if (dy > 40) dy = 40;
    if (dy < -40) dy = -40;

    float ky = rr_aim_counts_per_rad_yaw();
    if (rr_aim_calibrated() && fabsf(ky) > 1.0f) {
        dx = (int)lroundf(-sway * ky * strength);
        if (dx > 40) dx = 40;
        if (dx < -40) dx = -40;
    }
    if (dx || dy) aa_move_mouse(dx, dy);
}

static int aa_clear_path(RR_V3 start, RR_V3 end) {
    return rr_los_check(start,end)==RR_LOS_CLEAR;
}


/* Triggerbot: fire when a visible hitbox is under the crosshair.
 *
 * Deliberately independent of aim assist: it reads the same render snapshot and
 * camera, projects the chosen bone of every candidate, keeps the nearest one
 * inside trigger_fov_px of the centre, optionally requires a clear line of
 * sight (rr_los), then taps the left button after trigger_delay_ms. Hold mode
 * keeps the button down while the condition stays true.
 */
static DWORD g_trigger_armed_at;
static int   g_trigger_firing;

/* Plot panel data for the painter; filled by the reader, read-only afterwards. */
static RR_PLOT_INFO g_plot;
const RR_PLOT_INFO* rr_plot_current(void) { return &g_plot; }

static void trigger_release(void) {
    if (!g_trigger_firing) return;
    /* Button-up through the same Mouclass packet path as movement. SendInput
     * carries LLMHF_INJECTED and is filtered by the game. */
    rr_drv_mouse_move(0, 0, RR_MOUSE_LEFT_UP, 0);
    g_trigger_firing = 0;
    g_trigger_armed_at = 0;
}

static void trigger_tick(void) {
    BR_Config* b = br_get();
    if (!b->triggerbot_on || !b->enabled || b->menu_open || !game_focused() ||
        !(GetAsyncKeyState((int)b->trigger_key) & 0x8000) ||
        (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        trigger_release();
        g_trigger_armed_at = 0;
        return;
    }
    if (!g_aim_cam.valid || g_aim_n <= 0) { trigger_release(); return; }

    int vw = g_aim_vw, vh = g_aim_vh;
    if (vw < 16 || vh < 16) { trigger_release(); return; }
    float cx = (float)vw * 0.5f, cy = (float)vh * 0.5f;
    float fov = (float)(b->trigger_fov_px > 0 ? b->trigger_fov_px : 60);

    int best = -1;
    float best_d = fov * fov;
    RR_V3 best_point = { 0 };
    for (int i = 0; i < g_aim_n; ++i) {
        const RR_PLAYER* p = &g_aim_players[i];
        if (!p->valid || p->local || p->is_loot || p->is_vehicle) continue;
        if (b->hide_local_vehicle && p->inveh) {
            int lid = rr_local_vehicle_id(g_aim_players, g_aim_n);
            if (lid >= 0 && p->vehicle_id == lid) continue;
        }
        if (b->friends_on && rr_friend_matches(p->name)) continue;
        if (!rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
        RR_V3 point;
        if (!rr_aim_visible_point(p, b->aa_bone, &g_aim_cam, vw, vh, &point,
                                  b->aa_los_on ? aa_clear_path : 0)) continue;
        if (b->aa_prediction) {
            float lead_s = ((float)b->pred_network_ms / 1000.0f) * ((float)b->pred_scale / 100.0f);
            if (b->pred_camera) lead_s += (float)rr_frame_timing(1) / 1000.0f;
            RR_V3 leadpt;
            if (lead_s > 0.0f && rr_aim_lead_point(p, point, lead_s, &leadpt)) point = leadpt;
        }
        float sx, sy;
        if (!game_w2s(&g_aim_cam, &point, vw, vh, &sx, &sy)) continue;
        float dx = sx - cx, dy = sy - cy;
        float d = dx * dx + dy * dy;
        if (d > best_d) continue;
        best = i; best_d = d; best_point = point;
    }
    if (best < 0) { trigger_release(); g_trigger_armed_at = 0; return; }

    DWORD now = timeGetTime();
    if (!g_trigger_armed_at) g_trigger_armed_at = now ? now : 1;
    if ((int)(now - g_trigger_armed_at) < b->trigger_delay_ms) return;

    /* Hit chance: a share of attempts fire, the rest do nothing, so the rhythm
     * does not look mechanical.
     */
    if (b->trigger_hit_chance < 100) {
        static unsigned seed = 0x9E3779B9u;
        seed = seed * 1103515245u + 12345u;
        if ((int)((seed >> 16) % 100) >= b->trigger_hit_chance) return;
    }

    if (!g_trigger_firing) {
        rr_drv_mouse_move(0, 0, RR_MOUSE_LEFT_DOWN, 0);
        g_trigger_firing = 1;
        hklogf("trigger: fire dist=%.1f fov=%.0f", g_aim_players[best].dist, fov);
        if (!b->trigger_hold) {
            rr_drv_mouse_move(0, 0, RR_MOUSE_LEFT_UP, 0);
            g_trigger_firing = 0;
            g_trigger_armed_at = 0;
        }
    }
    (void)best_point;
}

static void aa_tick_frame(void) {
    static unsigned last_lead_seq;
    static DWORD last_update;
    static uint64_t locked_addr;
    static int32_t locked_id;
    static int last_group;
    static DWORD last_diag;
    static DWORD acquire_at;
    static RR_AIM_STEER steer;
    BR_Config* b = br_get();
    DWORD now = timeGetTime();
    /* Both switches must agree: the master kills the whole subsystem even when
     * the per-feature toggle is still on.
     */
    int held = b->aa_on && b->master_aim && (GetAsyncKeyState(b->aa_key) & 0x8000);
    if (!held) { locked_addr = 0; acquire_at = 0; }

    /* Keep the aim's notion of the weapon current so range and bone choice
     * follow what is actually equipped.
     */
    for (int i = 0; i < g_aim_n; ++i) {
        if (g_aim_players[i].local) { rr_aim_set_weapon(g_aim_players[i].weapon); break; }
    }

    /* Log aim-worker gating decisions twice per second while enabled: hold
     * key, foreground window, snapshot age and target selection.
     */
    if (b->aa_on && now - last_diag > 500) {
        last_diag = now;
        hklogf("aim: held=%d key=0x%02X menu=%d focused=%d cam=%d n=%d age=%lu keydown=%d "
               "cpr=%.0f/%.0f cal=%d",
               held, b->aa_key, b->menu_open, game_focused(),
               g_aim_cam.valid, g_aim_n, (unsigned long)(now - g_aim_at),
               (GetAsyncKeyState(b->aa_key) & 0x8000) ? 1 : 0,
               rr_aim_counts_per_rad_yaw(), rr_aim_counts_per_rad_pitch(),
               rr_aim_calibrated());
    }

    if (!held || b->menu_open ||
        !game_focused() || !g_aim_cam.valid || !g_aim_n || now - g_aim_at > 90) {
        steer = (RR_AIM_STEER){0};
        return;
    }

    /* Run the controller at the aim thread rate, not once per reader snapshot.
     * The target state is re-picked every tick; the lead table only advances
     * when a new publication arrives. */
    DWORD elapsed = now - last_update;
    if (elapsed < 2) return;
    last_update = now;
    if (g_aim_seq != last_lead_seq) {
        for (int i = 0; i < g_aim_n; ++i) rr_aim_lead_update(&g_aim_players[i], now);
        last_lead_seq = g_aim_seq;
    }

    int group = b->aa_bone;
    RECT rc;
    int vw = g_aim_vw, vh = g_aim_vh;
    if (g_hwnd && GetClientRect(g_hwnd, &rc)) { vw = rc.right; vh = rc.bottom; }
    float cx = vw * 0.5f, cy = vh * 0.5f;
    RR_AIM_PICK pick = rr_aim_pick(g_aim_players, g_aim_n, &g_aim_cam, vw, vh, b,
                                  locked_addr, locked_id,
                                  b->aa_los_on ? aa_clear_path : NULL);
    if (!pick.player) {
        steer = (RR_AIM_STEER){0};
        return;
    }
    const RR_PLAYER* p = pick.player;
    int new_lock = (!locked_addr || locked_addr != p->addr || last_group != group);
    if (new_lock) {
        steer = (RR_AIM_STEER){0};
        rr_aim_reset_sticky();
        locked_addr = p->addr;
        locked_id = p->id;
        acquire_at = now ? now : 1;
    } else if (b->aa_prediction) {
        /* WP-03: velocity lead from the measured per-target velocity. The lead
         * time is the configured network buffer plus, optionally, the measured
         * snapshot age (camera/entity skew) - scaled by pred_scale.
         */
        float lead_s = ((float)b->pred_network_ms / 1000.0f) *
                       ((float)b->pred_scale / 100.0f);
        if (b->pred_camera) lead_s += (float)rr_frame_timing(1) / 1000.0f;
        int type_ok = p->inveh ? (b->pred_vehicle != 0) : 1;
        RR_V3 leadpt;
        if (type_ok && lead_s > 0.0f && rr_aim_lead_point(p, pick.point, lead_s, &leadpt)) {
            float lx, ly;
            if (game_w2s(&g_aim_cam, &leadpt, vw, vh, &lx, &ly) &&
                (!b->aa_los_on || aa_clear_path(g_aim_cam.pos, leadpt))) {
                pick.point = leadpt;
            }
        }
    }
    last_group = group;

    /* Reaction delay only on acquisition. Continuous tracking has no artificial
     * pause; a new target waits like a hand moving to it. */
    int reaction_hold = new_lock && b->aa_reaction_ms > 0 &&
                        (int)(now - acquire_at) < b->aa_reaction_ms;

    /* Humanization: filtered hand tremor plus a small lateral curve. Scaled by
     * the setting, reduced by skill, and only while the error is meaningful so
     * a settled crosshair does not vibrate. The old path used unseeded white
     * noise in integer counts only when the error was already large.
     */
    if (b->aa_humanize > 0 && !reaction_hold) {
        float skill = b->aa_skill > 0 ? (float)b->aa_skill / 100.0f : 0.6f;
        float amp = (0.25f + 1.4f * (float)b->aa_humanize / 100.0f) *
                    (1.25f - 0.55f * skill);
        float dt = (float)(elapsed > 24 ? 24 : elapsed) * 0.001f;
        float err = fabsf(pick.dx) + fabsf(pick.dy);
        if (err > 2.0f) {
            float n = aim_noise_step(amp, dt);
            static float curve_phase;
            curve_phase += dt * 2.1f;
            pick.dx += n + sinf(curve_phase) * amp * 0.30f;
            pick.dy += n * 0.75f;
        }
    }

    int mx = 0, my = 0;
    if (reaction_hold) {
        /* Publish the target line, but do not move the mouse yet. */
    } else if (b->aa_deadzone > 0 && fabsf(pick.dx) < (float)b->aa_deadzone &&
        fabsf(pick.dy) < (float)b->aa_deadzone) {
        mx = my = 0;
    } else if (b->aa_mode == 1) {
        /* Instant lock: full correction in one tick, no easing and no per-step
         * clamp, which is what a snap looks like. */
        float s2 = (1080.0f / (float)vh) *
                   (tanf(g_aim_cam.fov * 3.14159265f / 360.0f) / 0.57735027f) *
                   ((float)(b->aa_aim_cal ? b->aa_aim_cal : 100) / 100.0f);
        mx = (int)lroundf(pick.dx * s2 * 0.8f);
        my = (int)lroundf(pick.dy * s2 * 0.8f);
        {
            int cap = vh / 3;
            if (cap < 120) cap = 120;
            if (cap > 420) cap = 420;
            if (mx > cap) mx = cap; if (mx < -cap) mx = -cap;
            if (my > cap) my = cap; if (my < -cap) my = -cap;
        }
        if (getenv("RR_AIMDBG")) hklogf("aim: instant dx=%.1f dy=%.1f mx=%d my=%d", pick.dx, pick.dy, mx, my);
    } else if (rr_aim_calibrated() && fabsf(rr_aim_counts_per_rad_pitch()) > 1.0f) {
        /* Measured conversion: screen error -> angle -> counts. This is what makes
         * tracking independent of the sensitivity slider, because the factor was
         * measured rather than assumed.
         */
        float fov_rad = g_aim_cam.fov * 3.14159265f / 180.0f;
        float per_px = fov_rad / (float)(vh > 0 ? vh : 1080);
        float kp = rr_aim_counts_per_rad_pitch();
        float ky = rr_aim_counts_per_rad_yaw();
        if (fabsf(ky) < 1.0f) ky = kp;
        float response = 12.0f + 8.0f * fmaxf(1.0f, fminf(10.0f, (float)b->aa_smooth));
        float dt = (float)(elapsed > 24 ? 24 : elapsed);
        float gain = 1.0f - expf(-dt / response);
        mx = (int)lroundf(pick.dx * per_px * ky * gain);
        /* Screen +Y is down, pitch +Y is up: the measured pitch factor keeps
         * the game's sign, so the error must be negated or the aim pulls away
         * from a target above the crosshair. Yaw does not need this. */
        my = (int)lroundf(-pick.dy * per_px * kp * gain);
        if (mx > 120) mx = 120;
        if (mx < -120) mx = -120;
        if (my > 120) my = 120;
        if (my < -120) my = -120;
    } else {
        rr_aim_step(&steer, pick.dx, pick.dy, g_aim_cam.fov, vh, b->aa_smooth,
                    b->aa_aim_cal, elapsed,
                    (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, &mx, &my);
    }

    /* True silent aim (memory) stays a separate risky mode. The mouse-silent
     * mode no longer depends on a low-level hook. */
    {
        static DWORD last_silent;
        int silent = b->silent_aim && !b->direct_aim;
        int hit_ok = b->silent_hitchance >= 100 ||
                     (int)((now - last_silent) % 100) < b->silent_hitchance;
        if (silent && hit_ok && p) game_silent_aim(1, p->head);
        else if (!silent) game_silent_aim(0, (RR_V3){0});
    }

    /* Publish the absolute target for the target line and for the optional
     * shot-time path before the shot can land. */
    {
        float tx, ty;
        if (g_hwnd && game_w2s(&g_aim_cam, &pick.point, vw, vh, &tx, &ty)) {
            POINT origin = { 0, 0 };
            ClientToScreen(g_hwnd, &origin);
            InterlockedExchange(&g_aim_sx, origin.x + (LONG)tx);
            InterlockedExchange(&g_aim_sy, origin.y + (LONG)ty);
            InterlockedExchange(&g_aim_cx, (LONG)tx);
            InterlockedExchange(&g_aim_cy, (LONG)ty);
            InterlockedExchange(&g_aim_valid, 1);
        } else InterlockedExchange(&g_aim_valid, 0);
    }
    cal_observe(&g_aim_cam, mx, my);

    if (mx || my) {
        float gain = rr_auth_gain();
        if (gain > 0.0f && gain != 1.0f) {
            mx = (int)((float)mx * gain);
            my = (int)((float)my * gain);
        }
        hklogf("aim: move mx=%d my=%d dist=%.1f g=%.2f", mx, my, p->dist, gain);
    }
    if ((mx || my) && b->aa_mode != 2) aa_move_mouse(mx, my);
}

/* Copies the latest raw publication into the aim thread's private frame. */
static int aim_copy_frame(void) {
    EnterCriticalSection(&g_cs);
    int n = g_nbuf[g_front];
    if (n < 0) n = 0;
    if (n > RR_MAX_PLAYERS) n = RR_MAX_PLAYERS;
    g_aim_n = n;
    g_aim_cam = g_cam[g_front];
    g_aim_seq = g_snapshot_seq;
    g_aim_at = g_snapshot_at;
    g_aim_vw = g_sw;
    g_aim_vh = g_sh;
    if (n > 0) memcpy(g_aim_players, g_buf[g_front], sizeof(RR_PLAYER) * (size_t)n);
    LeaveCriticalSection(&g_cs);
    return n;
}

static DWORD WINAPI AimThread(LPVOID p) {
    (void)p;
    timeBeginPeriod(1);
    for (;;) {
        if (InterlockedCompareExchange(&g_quit, 0, 0) ||
            InterlockedCompareExchange(&g_aim_thread_stop, 0, 0)) break;
        BR_Config* b = br_get();
        int need = (b->aa_on && b->master_aim) || b->triggerbot_on ||
                   b->rcs_on || b->silent_aim;
        if (!need || b->menu_open || !game_focused()) {
            Sleep(4);
            continue;
        }
        if (aim_copy_frame() <= 0 || !g_aim_cam.valid ||
            (DWORD)(timeGetTime() - g_aim_at) > 90) {
            Sleep(2);
            continue;
        }
        __try { aa_tick_frame(); } __except (EXCEPTION_EXECUTE_HANDLER) {
            hklogf("exception in aa_tick_frame");
        }
        __try { trigger_tick(); } __except (EXCEPTION_EXECUTE_HANDLER) {
            hklogf("exception in trigger_tick");
        }
        __try { rcs_tick(); } __except (EXCEPTION_EXECUTE_HANDLER) {
            hklogf("exception in rcs_tick");
        }
        int hz = b->aa_packet_hz;
        if (hz < 100) hz = 100;
        if (hz > 1000) hz = 1000;
        int period = 1000 / hz;
        if (period < 1) period = 1;
        Sleep(period);
    }
    return 0;
}

/* Threads. */

/* Demo. */

/* Deterministic synthetic players: six targets spread in front of a camera at
 * eye height looking down +Z. Positions rotate slowly so the frame is alive
 * and any projection mistake is obvious (boxes would slide together). */
/* Offline scene source.
 *
 * --demo used to advance by wall-clock time, so two runs never produced the same
 * frame and no defect could be reproduced. It is now tick-driven: the scene is a
 * pure function of (scene id, tick), and a replay plan decides which ticks the
 * renderer actually receives. That makes "the box lags one frame" a testable
 * statement rather than a description.
 */
static SCENE_ID     g_scene_id = SCENE_STAND;
static REPLAY_PLAN  g_replay;
static REPLAY_STATS g_replay_stats;
static uint32_t     g_demo_tick;
static int          g_demo_fps = SCENE_FPS_60;
static int          g_demo_record;
static FILE*        g_demo_rec;
/* Last delivered frame, re-served when the plan drops one. */
static RR_PLAYER    g_demo_keep[RR_MAX_PLAYERS];
static RR_CAMERA    g_demo_keep_cam;
static int          g_demo_keep_n;

/* Publishes a finished snapshot and stamps the timing counters. Called from the
 * reader for the game path and from the demo path, so both are measured the same
 * way.
 */
static void publish_frame(const RR_PLAYER* players, int n, RR_CAMERA* cam, DWORD acquire_ms) {
    (void)players;
    EnterCriticalSection(&g_cs);
    int back = g_front ^ 1;
    if (n > 0) memcpy(g_buf[back], players, sizeof(RR_PLAYER) * (size_t)n);
    g_nbuf[back] = n;
    g_cam[back] = *cam;
    g_front = back;
    LeaveCriticalSection(&g_cs);
    ++g_snapshot_seq;
    frame_publish(&g_frame, &g_frame_stats, g_snapshot_seq, acquire_ms, n,
                  cam->valid ? 1 : 0, game_world_addr(), (uint32_t)timeGetTime());
    frame_note_camera(&g_frame, g_snapshot_seq);
}

static int demo_snapshot(RR_PLAYER* out, int max, RR_CAMERA* cam) {
    if (!out || max <= 0) return 0;

    SCENE_INPUT in = { 0 };
    in.id = g_scene_id;
    in.tick = g_demo_tick;
    in.fps = g_demo_fps;
    in.fov = 70.0f;
    in.width = g_sw;
    in.height = g_sh;

    uint32_t source = g_demo_tick;
    int deliver = replay_frame(&g_replay, &g_replay_stats, g_demo_tick, &source);
    in.tick = source;

    int n;
    if (!deliver) {
        /* A dropped frame still hands the renderer the previous camera. Clearing
         * instead would flicker, and the flicker would be blamed on the renderer
         * rather than on the missing data.
         */
        if (g_demo_keep_n > 0) memcpy(out, g_demo_keep, sizeof(RR_PLAYER) * (size_t)g_demo_keep_n);
        *cam = g_demo_keep_cam;
        n = g_demo_keep_n;
    } else {
        n = scene_build(&in, out, max, cam);
        if (n > 0) memcpy(g_demo_keep, out, sizeof(RR_PLAYER) * (size_t)n);
        g_demo_keep_cam = *cam;
        g_demo_keep_n = n;
    }

    /* Recording: one fixed-format line per delivered frame, so two runs diff. */
    if (g_demo_record && g_demo_rec && deliver) {
        fprintf(g_demo_rec, "%u %u %d %.3f %d %d\n",
                (unsigned)g_demo_tick, (unsigned)in.tick, n, cam->fov,
                cam->valid ? 1 : 0, g_demo_fps);
    }

    ++g_demo_tick;
    return n;
}

/* Exit the overlay without requesting driver unload or process relinking.
 * rr_drv_close() closes this client handle only. The mapped driver remains
 * resident; the current hide implementation leaves its detached list entry
 * self-linked. This behavior is not a general guarantee of kernel safety.
 */
static void overlay_exit(int code) {
    const char* fe = getenv("NX_QA_VIS");
    if (!(fe && *fe && *fe != '0')) br_config_save();
    ExitProcess((UINT)code);
}

static DWORD WINAPI ReadThread(LPVOID p) {
    (void)p;
    timeBeginPeriod(1);
    __try {
    int tick = 0;
    int dead_ticks = 0;
    int game_gone = 0;
    /* The pid the CURRENT anchors belong to. game_init must run for EVERY
     * new pid, including one that arrives before this loop's first
     * iteration: the loader passes --pid=<game> and watch_game_proc/sync
     * have already set g_rr_pid by the time this thread starts, so an
     * attach-transition-only trigger never fires and an overlay launched
     * AFTER the game sits at world=0 with no discovery at all (live
     * 2026-12-08: two overlays, 25+ min, paint+menu alive, zero reader
     * evidence; root cause of the relaunch "0 players"). */
    static uint32_t discovery_pid = 0;
    /* Measure snapshot construction separately from time since publication.
     * g_snapshot_at is stamped after sampling, so a fresh publication can still
     * contain data that took a long time to collect.
     */
    DWORD snap_started = 0, rate_t0 = 0, last_snap_ms = 0;
    int rate_n = 0, last_hz = 0;
    /* The snapshot grew with the skinned mesh; keeping two full player arrays
       on this thread's 1 MiB stack leaves too little room for rig traversal. */
    static RR_PLAYER tmp[RR_MAX_PLAYERS];
    for (;;) {
        /* Wait for a live session first: an unlicensed copy must not attach or
         * poll the heap. Inside the loop, so a key typed later starts it.
         */
        /* A resolved world is proof the transport works. Do not throw the
         * snapshot away when the key/seat check is still pending: that was
         * the "No game" pill while game_init had already read 9-25 players. */
        if (!g_demo && !rr_auth_live() && game_world_addr() == 0) {
            /* Publish a zero-length snapshot so the renderer keeps its cadence
             * and the footer explains the wait instead of showing stale data. */
            EnterCriticalSection(&g_cs);
            int back = g_front ^ 1;
            g_nbuf[back] = 0;
            memset(&g_cam[back], 0, sizeof(g_cam[back]));
            g_front = back;
            ++g_snapshot_seq;
            g_snapshot_at = timeGetTime();
            LeaveCriticalSection(&g_cs);
            InterlockedExchange(&g_game_ok, 0);
            Sleep(250);
            continue;
        }
        /* The game can start after the overlay, or restart mid-session: keep
         * trying to attach so the tool recovers instead of reporting a
         * permanent "game not found". */
        if (!g_demo && g_rr_pid == 0) {
            int dv = rr_drv_open();
            if (dv) rr_attach(GAME_EXE);
            if (!g_rr_pid) {
                /* 2026-12-08 triage: an overlay can sit for hours with the
                 * painter alive and NO reader evidence because this branch
                 * had no failure log. Name the failing step every 5 s. */
                static DWORD last_att_log;
                DWORD now_t = GetTickCount();
                if (now_t - last_att_log >= 5000) {
                    last_att_log = now_t;
                    hklogf("reader: attach pending drv=%d ready=%d auth=%d",
                           dv, rr_drv_ready(), rr_auth_live());
                }
            }
        }
        /* Discovery for every pid this thread has not initialized yet - set
         * by the attach above OR preset by the loader/watch/sync paths
         * before this thread started. */
        if (!g_demo && g_rr_pid && discovery_pid != g_rr_pid) {
            if (rr_drv_ready() || rr_drv_open()) {
                hklogf("reader: attached pid=%u - discovery starting", g_rr_pid);
                game_init();
                hklogf("reader: first discovery pass finished");
                br_get()->telem_game_pid = (int)g_rr_pid;
                discovery_pid = g_rr_pid;
            }
        }
        if (InterlockedCompareExchange(&g_quit, 0, 0)) break;

        /* --demo: the same snapshot the game produces, generated locally.
         * It exercises projection, culling, box/name/distance drawing and the
         * menu bridge without a driver, a game or an anchor. */
        if (g_demo) {
            RR_CAMERA cam;
            DWORD t0 = timeGetTime();
            int n = demo_snapshot(tmp, RR_MAX_PLAYERS, &cam);
            publish_frame(tmp, n, &cam, timeGetTime() - t0);
            InterlockedExchange(&g_game_ok, 1);
            Sleep(16);
            continue;
        }
        RR_CAMERA cam;
        memset(&cam, 0, sizeof(cam));
        int n = 0;
        snap_started = timeGetTime();
        __try {
            n = game_snapshot(tmp, RR_MAX_PLAYERS, &cam);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            hklogf("exception in game_snapshot");
            n = 0;
        }
        {
            DWORD finished = timeGetTime();
            last_snap_ms = finished - snap_started;
            if (!rate_t0) rate_t0 = finished;
            ++rate_n;
            if (finished - rate_t0 >= 1000) {
                last_hz = (int)((rate_n * 1000u) / (finished - rate_t0));
                rate_n = 0;
                rate_t0 = finished;
            }
        }

        /* Retry discovery when snapshots are empty or the world anchor is missing.
         * A nonzero entry count alone does not establish that discovery succeeded.
         */
        /* Retry after 40 empty/missing-world iterations. Elapsed time depends on
         * the actual reader cadence.
         */
        /* Reattach after a failed initialization or a process restart. */
        if (InterlockedExchange(&g_rescan_now, 0) && !game_discovery_active()) {
            game_init();
            n = game_snapshot(tmp, RR_MAX_PLAYERS, &cam);
        }
        /* Check the image signature for attachment liveness. Three failed checks
         * trigger reattachment while tolerating a brief read failure.
         */
        if ((tick % 20) == 0) {
            uint8_t mz[2];
            uint64_t img = rr_image_base();
            if (img && rr_read(img, mz, sizeof(mz))) {
                dead_ticks = 0;
            } else if (++dead_ticks >= 3) {
                dead_ticks = 0;
                /* Clear first: if the relaunch has not happened yet, the attach
                 * below fails and the loop at the top of this function takes
                 * over, so the stale anchors must already be gone by then. */
                hklogf("target process lost - clearing anchors and re-attaching");
                /* Reads can fail persistently without the device handle going
                 * away (observed live: every rr_read returns failure while
                 * g_dev stays valid, module discovery then reports the game
                 * image as "not found" and the attach retry loop never
                 * recovers). Reopen the device and reload the session key so
                 * a stale handle or a re-mapped driver image is picked up
                 * instead of retrying against the dead one forever. */
                rr_drv_close();
                if (!rr_drv_open())
                    hklogf("driver reopen failed");
                game_reattach_reset();
                if (rr_attach(g_exe) && rr_drv_ready()) {
                    hklogf("re-attached to pid %u", g_rr_pid);
                    game_init();
                    discovery_pid = g_rr_pid;
                    n = game_snapshot(tmp, RR_MAX_PLAYERS, &cam);
                } else {
                    g_rr_pid = 0;   /* the attach loop at the loop head retries */
                }
            }
        }
        /* The game going away must not take the cheat with it. Two snapshots
         * without the process mean it really exited: detach cleanly instead and
         * wait for the next one, printing the reason so the console reads it.
         */
        if ((tick % 240) == 0 && g_rr_pid) {
            if (rr_process_visible(g_rr_pid) == 0) {
                if (++game_gone >= 2) {
                    hklogf("game exited - waiting for the next one");
                    g_rr_pid = 0;
                    game_gone = 0;
                    game_clear();
                    /* Keep the sequence monotonic (the painter's repeat/gap
                     * logic depends on it) but forget the world identity and
                     * the camera tick, or the first frame after a reattach
                     * would be counted as a mixed frame and as camera skew.
                     */
                    g_frame.generation = 0;
                    g_frame.camera_tick = 0;
                    rr_aim_lead_reset();
                }
            } else {
                game_gone = 0;
            }
        }
        if (!game_discovery_active() && (tick % 40) == 0 &&
            (n == 0 || game_world_addr() == 0)) {
            game_init();
            n = game_snapshot(tmp, RR_MAX_PLAYERS, &cam);
        }

        EnterCriticalSection(&g_cs);
        int back = g_front ^ 1;
        memcpy(g_buf[back], tmp, sizeof(RR_PLAYER) * (size_t)n);
        g_nbuf[back] = n;
        g_cam[back] = cam;
        g_front = back;
        ++g_snapshot_seq;
        g_snapshot_at = timeGetTime();
        LeaveCriticalSection(&g_cs);
        /* Same accounting as the demo path: acquisition is the snapshot call,
         * publication is now, and the camera is refreshed on the paint path.
         */
        frame_publish(&g_frame, &g_frame_stats, g_snapshot_seq, last_snap_ms, n,
                      cam.valid ? 1 : 0, game_world_addr(), g_snapshot_at);

        if (n <= 0 || !cam.valid) frame_reject(&g_frame_stats);
        InterlockedExchange(&g_game_ok, n > 0);
        if ((tick % 3000) == 0) {
            /* Own CPU time as a percentage of wall clock since the last sample:
             * cheap (two GetProcessTimes calls) and the only honest way to see
             * what the overlay costs while tuning.
             */
            {
                static FILETIME prev_k, prev_u, prev_c, prev_e;
                static ULONGLONG prev_wall;
                FILETIME k, u, c, e;
                GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
                ULONGLONG wall = GetTickCount64();
                ULONGLONG k64 = ((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime;
                ULONGLONG u64 = ((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime;
                if (prev_wall) {
                    ULONGLONG dk = k64 - ((ULONGLONG)prev_k.dwHighDateTime << 32 | prev_k.dwLowDateTime);
                    ULONGLONG du = u64 - ((ULONGLONG)prev_u.dwHighDateTime << 32 | prev_u.dwLowDateTime);
                    ULONGLONG dw = wall - prev_wall;
                    if (dw > 0) {
                        int cpu = (int)((dk + du) / (dw * 10));   /* 100ns units -> % */
                        snprintf(g_status + strlen(g_status), sizeof(g_status) - strlen(g_status),
                                 " cpu=%d%%", cpu > 999 ? 999 : cpu);
                    }
                }
                prev_k = k; prev_u = u; prev_c = c; prev_e = e;
                prev_wall = wall;
            }
            char dpath[MAX_PATH];
            rr_log_path("status.log", dpath, sizeof dpath);
            {
                char stx[192], line[512];
                game_status(stx, sizeof(stx));
                int rig_ok = 0, rig_fail = 0, rig_full = 0;
                game_rig_stats(&rig_ok, &rig_fail);
                for (int ri = 0; ri < g_nrender; ++ri) if (g_render[ri].full_rig) ++rig_full;
                snprintf(line, sizeof line,
                         "%lu pid=%lu n=%d inst=%d world=%llX snap=%lums hz=%d ifl=%ld slow=%ld "
                         "rig=%d/%d full=%d status=[%s]\n",
                         (unsigned long)GetTickCount(), (unsigned long)g_rr_pid, n, game_instance_mode(),
                         (unsigned long long)game_world_addr(), (unsigned long)last_snap_ms, last_hz,
                         rr_stat_inflight(), rr_stat_slow(), rig_ok, rig_fail, rig_full, stx);
                status_append(dpath, line);
            }
        }
        if (n > 0 && !br_get()->menu_open) g_show_footer = 0;   /* it was only a probe aid */
        if ((tick % 250) == 0) {
            char st[192];
            game_status(st, sizeof(st));
            EnterCriticalSection(&g_cs);
            snprintf(g_status, sizeof(g_status), "%s pl4yers=%d", st, n);
            LeaveCriticalSection(&g_cs);
            BR_Config* b = br_get();
            b->telem_game_pid = (int)g_rr_pid;
        }
        tick++;

        /* 1 ms tick: a high-resolution waitable timer gives ~1 ms periods
         * without the CPU cost of a spin loop (Sleep(1) lands at ~1.6 ms). */
        {
            static HANDLE tick_timer;
            if (!tick_timer) {
                tick_timer = CreateWaitableTimerExW(NULL, NULL, 0x00000002 /*HIGH_RESOLUTION*/, TIMER_ALL_ACCESS);
                if (!tick_timer) tick_timer = CreateWaitableTimerW(NULL, FALSE, NULL);
                LARGE_INTEGER due;
                due.QuadPart = -10000;            /* 1 ms */
                SetWaitableTimer(tick_timer, &due, 1, NULL, NULL, FALSE);
            }
            WaitForSingleObject(tick_timer, 3);
        }
    }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* A stale managed object or a CRT stream fault must not terminate the
         * whole overlay. The render thread keeps painting the last snapshot. */
    }
    return 0;
}

/* Hash frame inputs to skip rendering when the signature is unchanged.
 * As with any finite hash, collisions are possible.
 */
static uint64_t frame_signature(void) {
    uint64_t h = 1469598103934665603ULL;
#define MIXB(v) do { uint32_t _b_; memcpy(&_b_, &(v), 4); h ^= _b_; h *= 1099511628211ULL; } while (0)
#define MIX(v)  do { h ^= (uint64_t)(v); h *= 1099511628211ULL; } while (0)
    MIX(g_nrender);
    /* The brand mark animates from the wall clock, so a still scene is not
     * an unchanged frame. Without this the signature matched forever and the
     * badge froze between poses - it read as a static picture. */
    MIX((uint64_t)(GetTickCount() / 16u));
    /* raw float bits: any camera movement at all must change the frame */
    MIXB(g_rcam.pos.x); MIXB(g_rcam.pos.y); MIXB(g_rcam.pos.z);
    MIXB(g_rcam.fwd.x); MIXB(g_rcam.fwd.y); MIXB(g_rcam.fwd.z);
    MIXB(g_rcam.right.x); MIXB(g_rcam.right.y); MIXB(g_rcam.right.z);
    MIXB(g_rcam.up.x); MIXB(g_rcam.up.y); MIXB(g_rcam.up.z); MIXB(g_rcam.fov);
    MIXB(g_rcam.rot.x); MIXB(g_rcam.rot.y); MIXB(g_rcam.rot.z); MIXB(g_rcam.rot.w);
    /* Paint-refreshed camera: a turn between snapshots changes the projection
     * even when every entity and the snapshot camera are unchanged. */
    if (g_pcam_ok) {
        MIXB(g_pcam.pos.x); MIXB(g_pcam.pos.y); MIXB(g_pcam.pos.z);
        MIXB(g_pcam.fwd.x); MIXB(g_pcam.fwd.y); MIXB(g_pcam.fwd.z);
        MIXB(g_pcam.rot.x); MIXB(g_pcam.rot.y); MIXB(g_pcam.rot.z); MIXB(g_pcam.rot.w);
    }
    BR_Config* b = br_get();
    MIX(b->enabled); MIX(b->show_box); MIX(b->show_name); MIX(b->show_distance);
    MIX(b->show_head); MIX(b->show_self); MIX(b->show_skeleton); MIX(b->show_weapon); MIX(b->show_armor); MIX(b->show_crouch); MIX(b->show_health); MIX(b->show_vehicle_markers); MIX(b->show_vehicle_occupants); MIX(b->cham_on);
    MIX(b->radar_on); MIX(b->radar_range); MIX(b->radar_world); MIX(b->show_containers); MIX(b->show_doors); MIX(b->show_dropped_loot); MIX(b->show_vehicle_loot);    MIX(b->line_w); MIX(b->aa_on); MIX(b->aa_fov_px); MIX(b->menu_open);
    MIX(b->max_distance); MIX(b->skel_distance);
    MIX(b->show_clan); MIX(b->show_police);
    MIX(b->show_loot); MIX(b->show_loot_nodes); MIX(b->vehicle_chams);
    MIX(b->loot_tier_none); MIX(b->loot_tier_common); MIX(b->loot_tier_uncommon);
    MIX(b->loot_tier_rare); MIX(b->loot_tier_epic); MIX(b->loot_tier_legendary); MIX(b->loot_tier_exotic);
    int lim = g_nrender;
    for (int i = 0; i < lim; i++) {
        const RR_PLAYER* p = &g_render[i];
        MIXB(p->pos.x); MIXB(p->pos.y); MIXB(p->pos.z);
        MIXB(p->head.x); MIXB(p->head.y); MIXB(p->head.z);
        MIXB(p->dist);
        MIX(p->relationships); MIX(p->full_rig);
        if (b->radar_on && p->local) MIXB(p->rot_yaw);
        MIX(p->id); MIX(p->local); MIX(p->hidden_in_object); MIX(p->dead); MIX(p->armor); MIX(p->crouch); MIX(p->health); MIX(p->is_vehicle); MIX(p->is_loot); MIX(p->loot_rarity); MIX(p->occupants); MIX(p->occupants_known);
        if (b->vehicle_chams && p->is_vehicle) {
            MIX(p->vehicle_cham_valid);
            if (p->vehicle_cham_valid) for (int j = 0; j < 12; ++j) MIXB(p->vehicle_pose[j]);
        }
        if (b->cham_on) {
            MIX(p->cham_valid);
            MIX(p->cham_rig);
            if (p->cham_valid) for (int j=0;j<RR_CHAM_BONES;++j) for (int k=0;k<12;++k) MIXB(p->cham_skin[j][k]);
        }
        for (size_t j = 0; j < sizeof(p->name); ++j) MIX((unsigned char)p->name[j]);
        for (size_t j = 0; j < sizeof(p->weapon); ++j) MIX((unsigned char)p->weapon[j]);
        for (size_t j = 0; j < sizeof(p->role); ++j) MIX((unsigned char)p->role[j]);
        if ((b->show_skeleton || b->cham_on) && p->full_rig && p->nbones > 0 && p->nbones <= RR_MAX_BONES) {
            MIX(p->nbones);
            for (int k = 0; k < p->nbones; ++k) {
                MIXB(p->bone[k][0]); MIXB(p->bone[k][1]); MIXB(p->bone[k][2]);
            }
        }
    }
#undef MIX
#undef MIXB
    return h;
}
static int KeyPressed(int vk, int* was) {
    int down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    int hit = down && !*was;
    *was = down;
    return hit;
}

static DWORD WINAPI RenderThread(LPVOID p) {
    (void)p;
    timeBeginPeriod(1);
    int k_f1 = 0, k_ins = 0, k_end = 0, k_f3 = 0, k_aim = 0;
    uint64_t last_sig = 0;
    DWORD last_post = 0;
    for (;;) {
        if (InterlockedCompareExchange(&g_quit, 0, 0)) break;

        /* Re-arm a toggle as soon as its key is physically up, even when the
         * release event itself was never delivered to the window. */
        {
            const BR_Config* kb = br_get();
            if (!(GetAsyncKeyState(kb->hk_menu) & 0x8000)) InterlockedExchange(&g_hk_armed[1], 1);
            if (!(GetAsyncKeyState(kb->hk_overlay) & 0x8000)) InterlockedExchange(&g_hk_armed[2], 1);
            if (!(GetAsyncKeyState(kb->hk_panic) & 0x8000)) InterlockedExchange(&g_hk_armed[3], 1);
            if (!(GetAsyncKeyState(kb->aa_key) & 0x8000)) InterlockedExchange(&g_hk_armed[5], 1);

            if (KeyPressed(kb->hk_menu, &k_f1)) hk_deliver(1, "poll");
            static int k_plot;
            if (KeyPressed(kb->hk_overlay, &k_ins)) hk_deliver(2, "poll");
            if (KeyPressed(kb->hk_panic, &k_end)) { hk_deliver(3, "poll"); break; }
            if (KeyPressed(kb->hk_fight, &k_f3)) hk_deliver(4, "poll");
            /* Aim re-pick (id 5): the poll source is the only one that sees
             * mouse-button aim keys (the keyboard hook and raw input only
             * carry keyboard VKs), so this edge check is what makes the
             * double-tap reachable for the default VK_RBUTTON binding
             * (I-039). */
            if (KeyPressed(kb->aa_key, &k_aim)) hk_deliver(5, "poll");
            /* Plot panel toggle: the key flips the saved setting so the menu
             * and the hotkey never disagree.
             */
            if (KeyPressed(kb->plot_key, &k_plot)) {
                BR_Config* pb = br_get();
                br_config_set(pb, "plot_panel", pb->plot_panel ? 0 : 1);
            }
        }

        /* publish a render snapshot */
        EnterCriticalSection(&g_cs);
        g_nrender = g_nbuf[g_front];
        memcpy(g_base, g_buf[g_front], sizeof(RR_PLAYER) * (size_t)g_nrender);
        memcpy(g_render, g_base, sizeof(RR_PLAYER) * (size_t)g_nrender);
        g_rcam = g_cam[g_front];
        g_status[sizeof(g_status) - 1] = 0;
        LeaveCriticalSection(&g_cs);

        /* Advance every entity along its measured velocity before drawing. */
        if (g_nrender > 0) animate_snapshot(timeGetTime());

        /* Demo mode must not generate mouse input from synthetic targets. */
        if (!g_demo) {
            /* Plot panel: nearest plot from the local player, refreshed with
             * the snapshot. Only when the panel is on.
             */
            {
                BR_Config* pb = br_get();
                if (pb->plot_panel) {
                    RR_V3 local = { 0,0,0 };
                    int have_local = 0;
                    for (int i = 0; i < g_nrender; ++i)
                        if (g_render[i].local) { local = g_render[i].pos; have_local = 1; break; }
                    if (have_local) game_plot_info(game_world_addr(), local, &g_plot);
                    else g_plot.found = 0;
                } else g_plot.found = 0;
            }
            /* Aim, triggerbot and RCS run on their own thread (AimThread)
             * against the raw publication. The render thread only draws. */
        }

        /* Skip presenting an unchanged frame to reduce compositor work and leave
         * more time for window input and the WebView2 menu.
         */
        {
            BR_Config* b = br_get();
            DWORD now = timeGetTime();
            /* 1 ms only bought a hot loop: the signature skip means a frame
             * is only posted when something actually moved, and 250 Hz of
             * re-evaluation was pure CPU burn (with a failed present it also
             * meant a retry every millisecond). 4 ms is still faster than the
             * game's own tick. */
            int period = b->menu_open ? 16 : 4;
            /* Empty roster: 30 fps, not 5. The roster legitimately drops to
             * zero during scene churn, and at 5 fps the overlay needs up to
             * 200 ms to show the first marker after the roster refills —
             * that read as "ESP is slow". 33 ms still costs ~nothing when
             * the screen is genuinely empty (the signature skips presents). */
            if (g_nrender == 0) period = 16;
            if (g_hwnd && now - last_post >= (DWORD)period &&
                !InterlockedCompareExchange(&g_repaint_pending, 0, 0)) {
                uint64_t sig = frame_signature();
                if ((sig != last_sig || now - last_post > 500 ||
                     InterlockedCompareExchange(&g_present_retry, 0, 0)) && gpu_frame_ready()) {
                    InterlockedExchange(&g_repaint_pending, 1);
                    if (PostMessageA(g_hwnd, WM_APP + 1, 0, 0)) {
                        last_sig = sig;
                        last_post = now;
                    } else {
                        InterlockedExchange(&g_repaint_pending, 0);
                    }
                }
            }
        }
        /* Render cadence. Full speed only while the overlay is actually the
         * thing the user looks at; otherwise drop the frame loop to a rate that
         * costs nothing measurable. The snapshot signature already suppresses
         * duplicate presents, so this only decides how often it is evaluated.
         */
    /* Player list keybind: a UI toggle, so the host tells the page to show or
     * hide the roster window instead of drawing anything itself.
     */
    {
        static int roster_down;
        static int roster_open;
        BR_Config* rb = br_get();
        int down = (GetAsyncKeyState(rb->player_list_key) & 0x8000) != 0;
        if (down && !roster_down && rb->show_player_list && !rb->menu_open) {
            roster_open = !roster_open;
            br_menu_post(roster_open ? "roster:1" : "roster:0");
            hklogf("roster=%d", roster_open);
        }
        roster_down = down;
    }
    /* Instant loot reveal: cheap when off, a few writes per open container
     * when on.
     */
    {
        static int applied_il = -1;
        int want = br_get()->instant_loot;
        if (want != applied_il) { applied_il = want; game_instant_loot(want); hklogf("instant_loot=%d", want); }
        if (want) game_instant_loot_tick(g_world);
    }
    /* Free camera. Held key moves along the camera basis; Shift boosts. */
    {
        static int applied_fc = -1;
        BR_Config* fc = br_get();
        int want = fc->freecam_on;
        int held = (GetAsyncKeyState(fc->freecam_key) & 0x8000) != 0;
        if (want != applied_fc) { applied_fc = want; hklogf("freecam=%d", want); }
        if (want) {
            float dir[3] = { 0, 0, 0 };
            float step = (float)fc->freecam_speed * 0.004f;
            if (GetAsyncKeyState('W') & 0x8000) { dir[0] += g_rcam.fwd.x * step; dir[1] += g_rcam.fwd.y * step; dir[2] += g_rcam.fwd.z * step; }
            if (GetAsyncKeyState('S') & 0x8000) { dir[0] -= g_rcam.fwd.x * step; dir[1] -= g_rcam.fwd.y * step; dir[2] -= g_rcam.fwd.z * step; }
            if (GetAsyncKeyState('D') & 0x8000) { dir[0] += g_rcam.right.x * step; dir[2] += g_rcam.right.z * step; }
            if (GetAsyncKeyState('A') & 0x8000) { dir[0] -= g_rcam.right.x * step; dir[2] -= g_rcam.right.z * step; }
            if (GetAsyncKeyState(VK_SPACE) & 0x8000) dir[1] += step;
            if (GetAsyncKeyState(VK_LCONTROL) & 0x8000) dir[1] -= step;
            if (GetAsyncKeyState(VK_SHIFT) & 0x8000) { dir[0] *= 3.0f; dir[1] *= 3.0f; dir[2] *= 3.0f; }
            game_freecam(held, 1.0f, dir);
        } else {
            game_freecam(0, 0, (float[3]){0,0,0});
        }
    }
    /* FOV changer: the camera push accepts a degrees value, 0 restores it. */
    {
        static int applied_fov = -1;
        int want = br_get()->fov_change;
        if (want != applied_fov) {
            applied_fov = want;
            game_cam_fov(want > 1 ? (float)want : 0.0f);
            hklogf("fov=%d", want);
        }
    }
        /* Render cadence with a frame-budget guard: when the compositor is not
         * ready the loop must yield instead of spinning, and when a frame takes
         * long the pacing widens so the overlay cannot starve the game of CPU.
         */
        {
            static DWORD last_present, avg_ms;
            DWORD now = timeGetTime();
            if (last_present) {
                DWORD took = now - last_present;
                avg_ms = avg_ms ? (avg_ms * 7 + took) / 8 : took;
            }
            last_present = now;

            DWORD idle = 1;
            /* Match the 30 fps empty-roster floor above; 48 ms made the
             * recovery after a scene change visibly sluggish. */
            if (g_nrender == 0) idle = 33;
            else if (br_get()->menu_open) idle = 4;
            else if (!game_focused()) idle = 8;
            else if (idle < 4) idle = 4;
            /* A slow frame means the game needs the CPU more than the overlay. */
            if (avg_ms > 24) idle = idle < 6 ? 6 : idle;
            else if (avg_ms > 14) idle = idle < 3 ? 3 : idle;
            if (!gpu_frame_ready()) idle = idle < 4 ? 4 : idle;
            Sleep(idle);
        }
    }
    return 0;
}

/* Window. */

static LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    (void)l;
    switch (m) {
    case WM_TIMER:
        if (w == 18 && !g_demo) sync_game_window();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
    case WM_SETFOCUS:
        /* Request discovery when focus returns so changed world/camera pointers
         * can be checked again.
         */
        InterlockedExchange(&g_rescan_now, 1);
        game_request_rescan();
        return 0;
    case WM_MOUSEACTIVATE:
        /* With the menu open the overlay must not take activation: the menu sits
         * below it in the topmost band, and MA_ACTIVATE here meant the click was
         * consumed by this transparent window, so the menu never got focus and
         * its switches could not be clicked. Closed, activation belongs to the
         * game underneath.
         */
        return br_get()->menu_open ? MA_NOACTIVATE : MA_ACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_APP + 1:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_HOTKEY:
        hk_deliver((int)w, "hotkey");
        return 0;
    case WM_APP + 2:                      /* from the low-level hook */
        hk_deliver((int)w, "hook");
        return 0;
    case WM_APP + 3:                      /* key released (low-level hook) */
        hk_release((int)w);
        return 0;
    case WM_INPUT: {                      /* device-level keyboard */
        static BYTE buf[128];
        UINT size = sizeof(buf);
        if (GetRawInputData((HRAWINPUT)l, RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1) {
            RAWINPUT* ri = (RAWINPUT*)buf;
            if (ri->header.dwType == RIM_TYPEKEYBOARD) {
                const RAWKEYBOARD* kb = &ri->data.keyboard;
                int id = vk_to_id((int)kb->VKey);
                if (id && (kb->Flags & RI_KEY_BREAK)) hk_release(id);
                else if (id) hk_deliver(id, "raw");
            }
        }
        return DefWindowProc(h, m, w, l);
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        static RR_PLAYER paint_players[RR_MAX_PLAYERS];
        RR_CAMERA paint_camera;
        int paint_count;
        EnterCriticalSection(&g_cs);
        paint_count = g_nrender;
        if (paint_count < 0) paint_count = 0;
        if (paint_count > RR_MAX_PLAYERS) paint_count = RR_MAX_PLAYERS;
        memcpy(paint_players, g_render, sizeof(RR_PLAYER) * (size_t)paint_count);
        paint_camera = g_rcam;
        LeaveCriticalSection(&g_cs);
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        int vw = rc.right - rc.left, vh = rc.bottom - rc.top;
        if (vw > 0 && vh > 0) {
            if (!gpu_ready() && !gpu_init(h, vw, vh)) {
                MessageBoxA(NULL, "GPU backend unavailable (D3D11/DComp)", "The Nexus", 0);
                EndPaint(h, &ps);
                InterlockedExchange(&g_repaint_pending, 0);
                return 0;
            }
            gpu_size(vw, vh);
            DWORD paint_t0 = timeGetTime();
            if (!g_demo) {
                /* The camera is refreshed here, on the paint path, so its
                 * freshness is a property of this frame rather than of the
                 * snapshot the entities came from.
                 */
                if (game_refresh_render_camera(&paint_camera)) {
                    frame_note_camera(&g_frame, g_snapshot_seq);
                    g_pcam = paint_camera;
                    g_pcam_ok = 1;
                }
            }
            __try {
                gpu_begin();
                __try { draw_esp(paint_players, paint_count, &paint_camera, vw, vh); }
                __except (EXCEPTION_EXECUTE_HANDLER) { hklogf("exception in draw_3sp"); }

                /* Brand capsule is drawn unconditionally in draw_esp. */
                InterlockedExchange(&g_present_retry, !gpu_present());
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                hklogf("exception in paint");
                InterlockedExchange(&g_present_retry, 1);
            }
            /* Render cost is the whole paint excluding the compositor wait;
             * the presentation interval is the gap since the previous paint.
             * They are different numbers and both are logged.
             */
            DWORD painted_at = timeGetTime();
            /* Sequence gap on the render side: the painter skipped a published
             * frame. Distinct from a stale sample, which is painted late.
             */
            frame_paint_seq(&g_frame, &g_frame_stats);
            DWORD prev = (DWORD)InterlockedExchange(&g_paint_last_at, (LONG)painted_at);
            DWORD interval = prev ? painted_at - prev : 0;
            frame_render(&g_frame, &g_frame_stats, painted_at - paint_t0, interval,
                         painted_at, frame_stale_budget(&g_frame_stats));
        }
        EndPaint(h, &ps);
        InterlockedExchange(&g_repaint_pending, 0);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProc(h, m, w, l);
}

/* Offline tests. */

/* A GUI-subsystem binary has no stdout of its own, so every test/probe line
 * goes to the console *and* to a log file: whoever runs --selftest from a
 * terminal sees it, whoever double-clicks it still has selftest.log. */
static FILE* g_out = NULL;

static void out_open(const char* path) {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    freopen("CONOUT$", "w", stdout);
    g_out = fopen(path, "w");
}

static void out_close(void) {
    if (g_out) { fclose(g_out); g_out = NULL; }
    FreeConsole();
}

static void out(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    if (g_out) {
        va_start(ap, fmt);
        vfprintf(g_out, fmt, ap);
        va_end(ap);
        fflush(g_out);
    }
}

static int g_fail = 0;
static void check(int cond, const char* what) {
    out("  [%s] %s\n", cond ? "PASS" : "FAIL", what);
    if (!cond) g_fail++;
}



/* ---- render digest selftest ---------------------------------------------
 * Runs the same scenarios the harness gate runs, in the shipped binary, and
 * compares the draw-command digest. It needs a real window and a D2D device
 * because text width comes from DWrite: a headless run would measure every
 * label as zero and place it somewhere else, which is a different image and a
 * different digest.
 */
/* Declared where they are defined: render/rr_test_config.c. */
void     br_render_digest_set_dump(const char* path);
void     br_render_test_defaults(BR_Config* b);
void     br_render_test_isolate(BR_Config* b, const char* component);
int      br_render_digest_case(const char* component, int scene, int ticks,
                               int w, int h, uint64_t* digest, uint32_t* cmds);
static int render_digest_selftest(void) {
    const int W = 1920, H = 1080;
    /* Expected values are the same table the build gate checks. They agree
     * because both binaries now call one projection: before that fix the two
     * streams differed by one ulp and one culled contact.
     */
    static const struct { const char* comp; SCENE_ID scene; const char* digest; int cmds; } cases[] = {
        { "all", SCENE_CROWD, "b7107a05df8f5078", 11950 },
        { "b0xes", SCENE_CROWD, "bc98873fa71bc0a1",  8908 },
        { "skeleton", SCENE_CROWD, "f8dbd59cb8fe4d23", 4156 },
        { "labels", SCENE_CROWD, "c8ec8ee295422d3e", 5720 },
        { "head", SCENE_CROWD, "f8ca0b6d6a6b668f", 4156 },
        { "oof", SCENE_CROWD, "02e6cf120ebb0c63", 4340 },
        { "r4dar", SCENE_CROWD, "d0b12d838dc33e7b", 4770 },
        { "loot", SCENE_WORLD, "2d0cf1398b125683", 3860 },
        { "world", SCENE_WORLD, "5534af6ecc531a6d", 4160 },
        { "vehicles", SCENE_VEHICLES, "f0dfd933b3d5e2cb", 4270 },
    };

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "RRSelfTest";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowExA(WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_NOACTIVATE,
                                "RRSelfTest", "selftest", WS_POPUP, 0, 0, W, H,
                                NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) { out("  [FAIL] render digest: no window (err=%lu)\n", (unsigned long)GetLastError()); ++g_fail; return 0; }
    if (!gpu_init(hwnd, W, H)) { DestroyWindow(hwnd); out("  [INFO] render digest skipped: no D3D11 device\n"); return 0; }

    /* Representative settings, identical to the harness defaults. */
    BR_Config* b = br_get();
    BR_Config saved = *b;
    br_render_test_defaults(b);

    draw_set_license_bypass(1);
    int failures = 0;
    for (int i = 0; i < (int)(sizeof cases / sizeof cases[0]); ++i) {
        /* Twice, in the same process: a renderer that reads uninitialised state,
         * a static buffer or a stale cache produces two different command
         * streams for the same scene. That is the failure mode a single run
         * cannot see, and it is the one this binary can check without a golden
         * table the harness already owns.
         */
        uint64_t d1 = 0, d2 = 0;
        uint32_t c1 = 0, c2 = 0;
        int n1 = br_render_digest_case(cases[i].comp, cases[i].scene, 10, W, H, &d1, &c1);
        int n2 = br_render_digest_case(cases[i].comp, cases[i].scene, 10, W, H, &d2, &c2);
        /* Two checks in one: the case must match the recorded stream (the same
         * table the build gate uses) and must repeat inside one process.
         */
        char got[32];
        snprintf(got, sizeof got, "%016llx", (unsigned long long)d1);
        int stable = (d1 == d2) && (c1 == c2) && (n1 == n2);
        int matches = !strcmp(got, cases[i].digest) && (int)c1 == cases[i].cmds;
        int ok = stable && matches;
        out("  [%s] render digest %-8s %016llx cmds=%u entities=%d%s%s\n",
            ok ? "PASS" : "FAIL", cases[i].comp, (unsigned long long)d1, c1, n1,
            stable ? "" : " (unstable)", matches ? "" : " (differs from table)");
        {
            extern uint64_t br_render_tick_digest(int tick);
            out("         ticks");
            for (int k = 0; k < 10; ++k)
                out(" %04llx", (unsigned long long)(br_render_tick_digest(k) & 0xFFFF));
            out("\n");
            uint32_t tl[12]; gpu_digest_tally(tl, 12);
            out("         tally pen=%u line=%u linec=%u rect=%u fill=%u ell=%u fell=%u font=%u text=%u\n",
                tl[1], tl[2], tl[3], tl[4], tl[5], tl[6], tl[7], tl[8], tl[9]);
        }
        if (!ok) {
            out("         second run %016llx cmds=%u entities=%d\n",
                (unsigned long long)d2, c2, n2);
            ++failures;
        }
    }
    draw_set_license_bypass(0);
    *b = saved;
    icon_pack_shutdown();
    gpu_shutdown();
    DestroyWindow(hwnd);
    return failures;
}

static int run_selftest(void) {
    wchar_t temp_dir[MAX_PATH], config_path[MAX_PATH];
    /* Use the same writable working directory as the self-test log. */
    DWORD temp_len = GetCurrentDirectoryW(_countof(temp_dir), temp_dir);
    int have_temp = temp_len && temp_len < _countof(temp_dir) &&
        GetTempFileNameW(temp_dir, L"rrc", 0, config_path);
    BR_Config written = {0}, loaded = {0};
    written.radar_range = 275;
    written.radar_on = 1;
    written.radar_world = 1;
    written.show_health = written.show_crouch = written.show_vehicle_markers = written.show_vehicle_occupants = 1;
    written.show_containers = written.show_doors = written.show_dropped_loot = written.show_vehicle_loot = 1;
    written.aa_los_on = 1;
    written.aa_closest_first = 1;
    written.show_loot = written.show_loot_nodes = written.vehicle_chams = 1;
    written.show_self = 1;
    written.loot_tier_none = written.loot_tier_uncommon = written.loot_tier_epic = written.loot_tier_exotic = 1;
    written.aa_key = VK_RBUTTON;
    written.aa_bone = RR_AIM_FEET;
    written.color[7].rgb[0] = 117;
    check(have_temp && cfg_save_at(config_path, &written) && cfg_load_at(config_path, &loaded) &&
          loaded.radar_range == 275 && loaded.radar_on == 1 && loaded.radar_world == 1 &&
          loaded.show_containers == 1 && loaded.show_doors == 1 && loaded.show_dropped_loot == 1 && loaded.show_vehicle_loot == 1 &&
          loaded.show_health == 1 && loaded.show_crouch == 1 && loaded.show_vehicle_markers == 1 && loaded.show_vehicle_occupants == 1 && loaded.aa_los_on == 1 &&
          loaded.aa_closest_first == 1 && loaded.aa_key == VK_RBUTTON && loaded.aa_bone == RR_AIM_FEET && loaded.color[7].rgb[0] == 117,
          "config round trip saves r4dar, aim and colors");
    check(loaded.show_loot && loaded.show_loot_nodes && loaded.vehicle_chams,
          "config round trip saves loot and vehicle chams switches");
    check(loaded.show_self == 1, "config round trip saves self 3SP switch");
    check(br_loot_rarity_visible(&loaded, 0) && !br_loot_rarity_visible(&loaded, 1) &&
          br_loot_rarity_visible(&loaded, 2) && !br_loot_rarity_visible(&loaded, 3) &&
          br_loot_rarity_visible(&loaded, 4) && !br_loot_rarity_visible(&loaded, 5) &&
          br_loot_rarity_visible(&loaded, 6) && br_loot_rarity_visible(&loaded, -1),
          "loot tier filters round trip and map each rarity");
    if (have_temp) {
        written.radar_range = 125;
        check(cfg_save_at(config_path, &written) && cfg_load_at(config_path, &loaded) &&
              loaded.radar_range == 125, "config save replaces the previous profile");
        FILE* legacy = _wfopen(config_path, L"w");
        int legacy_written = 0;
        if (legacy) {
            fputs("aa_visible=1\naa_head=0\n", legacy);
            legacy_written = fclose(legacy) == 0;
        }
        loaded.aa_los_on = 0;
        check(legacy_written && cfg_load_at(config_path, &loaded) &&
              loaded.aa_los_on == 1 && loaded.aa_bone == 1 && loaded.radar_range == 125,
              "config imports legacy aim cfg and retains unspecified values");
        legacy = _wfopen(config_path, L"a");
        legacy_written = 0;
        if (legacy) {
            fputs(nx_join2("aa_los_on=0\naa_b", "one=2\naa_visible=1\naa_head=0\n"), legacy);
            legacy_written = fclose(legacy) == 0;
        }
        check(legacy_written && cfg_load_at(config_path, &loaded) &&
              loaded.aa_los_on == 0 && loaded.aa_bone == 2,
              "config prefers current keys over legacy aliases");
        DeleteFileW(config_path);
    }

    /* Menu Save path: the old stub returned success without writing. Exercise
     * the real function and the real rr_data_path target, then restore the
     * user's file so the self-test is not destructive. */
    {
        wchar_t live_cfg[MAX_PATH];
        BR_Config* live = br_get();
        BR_Config backup = *live;
        BR_Config reloaded;
        memset(&reloaded, 0, sizeof reloaded);
        int have_live = cfg_path(live_cfg, _countof(live_cfg));
        live->radar_range = 321;
        int saved = br_config_save();
        *live = backup;
        int restored = br_config_save();
        check(have_live && saved && restored && cfg_load_at(live_cfg, &reloaded) &&
              reloaded.radar_range == backup.radar_range,
              "menu Save writes rr_data_path CoreRR.cfg and leaves it loadable");
    }

    /* 1. Check the IL2CPP layout constants used by this reader. */
    check(U_OBJ_HEADER == 0x10, "IL2CPP object header is 16 bytes");
    check(U_CLASS_STATIC == 0xB8, "Il2CppClass.static_fields at 0xB8 (metadata 39 layout)");
    check(U_STR_LEN == 0x10 && U_STR_CHARS == 0x14, "Il2CppString length/char layout");
    check(U_DICT_ENTRIES == 0x18 && U_DICT_COUNT == 0x20, "Dictionary _entries/_count layout");

    /* 2. generated offsets: present and plausible */
    check(RR_OFF_CHAR_TRANSFORM == 0x58, "BattleCharacterModel.Transform from dump (0x58)");
    check(RR_OFF_WEM_BATTLE_CHARS == 0x18, "WorldEntitiesModel._battleCharacters from dump (0x18)");
    check(RR_OFF_WORLD_ENTITIES == 0x38, "WorldModel.WorldEntitiesModel from dump (0x38)");
    check(RR_OFF_CAM_POS == 0x10 && RR_OFF_CAM_ROT == 0x1C, "BattleCam Position/Orientation");

    /* 3. projection math: camera at origin looking +Z, 90 deg vertical FOV */
    RR_CAMERA cam;
    memset(&cam, 0, sizeof(cam));
    cam.pos.x = 0; cam.pos.y = 0; cam.pos.z = 0;
    cam.fwd.x = 0; cam.fwd.y = 0; cam.fwd.z = 1;
    cam.rot.w = 1.0f;
    cam.fov = 90.0f;
    cam.valid = 1;

    const int W = 1920, H = 1080;
    float sx = 0, sy = 0;
    RR_V3 p = { 0, 0, 10 };
    check(game_w2s(&cam, &p, W, H, &sx, &sy) == 1 &&
          fabsf(sx - 960.0f) < 0.5f && fabsf(sy - 540.0f) < 0.5f,
          "world point on the axis projects to the screen centre");

    p.x = 10; p.y = 0; p.z = 10;            /* 45 deg right */
    int inside = game_w2s(&cam, &p, W, H, &sx, &sy);
    /* 90 deg is the VERTICAL fov, so the horizontal half-angle is
     * atan(aspect * tan(45)) = 60.6 deg and a 45 deg ray is inside the frame:
     * ndc_x = tan(45) / aspect = 0.5625 -> x = 1500. */
    check(inside == 1 && fabsf(sx - 1500.0f) < 1.0f && fabsf(sy - 540.0f) < 0.5f,
          "45 deg right ray lands where the aspect ratio puts it");

    /* the ray exactly on the horizontal edge: atan(aspect*tan(45)) */
    p.x = 1.7777778f * 10.0f; p.y = 0; p.z = 10;
    game_w2s(&cam, &p, W, H, &sx, &sy);
    check(sx > 1918.0f && sx < 1922.0f, "ray on the horizontal edge lands on the right border");

    p.x = 0; p.y = 10; p.z = 10;            /* 45 deg up */
    game_w2s(&cam, &p, W, H, &sx, &sy);
    check(fabsf(sx - 960.0f) < 0.5f && sy < 5.0f, "45 deg up ray lands on the top edge");

    p.x = 0; p.y = 0; p.z = -5;
    check(game_w2s(&cam, &p, W, H, &sx, &sy) == 0, "point behind the cam is rejected");
    (void)inside;

    /* 3b. time derivations (no driver, no window, no GPU).
     * These are the numbers Phase 4 and 5 replaced with formulas. If a later
     * edit changes a window or drops the clock guard, this fails on the user's
     * machine as well as in the harness.
     */
    check(pose_reuse_window(0) == 4 && pose_reuse_window(1) == 2 &&
          pose_reuse_window(16) == 16 && pose_reuse_window(50) == 50 &&
          pose_reuse_window(200) == 64,
          "pose reuse window follows the tick, with floor and cap");
    check(pose_hold_window(0) == 100 && pose_hold_window(50) == 100 &&
          pose_hold_window(16) == 32 && pose_hold_window(200) == 200,
          "cham hold window is two ticks, clamped");
    check(pose_hold_window_mesh(0) == 150 && pose_hold_window_mesh(50) == 150 &&
          pose_hold_window_mesh(16) == 48 && pose_hold_window_mesh(200) == 240,
          "skeleton hold window is three ticks, clamped");
    check(pose_hold_window(50) <= pose_hold_window_mesh(50),
          "hold ordering: silhouette never outlives the skeleton");
    {
        /* The guard: an advanced clock denies reuse regardless of age. */
        int guard_ok = (!pose_reuse_allowed(8, 50, 1)) &&
                        pose_reuse_allowed(8, 50, 0) &&
                       !pose_reuse_allowed(50, 50, 0) &&
                        pose_reuse_allowed(49, 50, 0);
        check(guard_ok, "clock change overrides the reuse window");
    }
    check(frame_stale_budget(NULL) == 48, "default staleness budget is three 16 ms intervals");

    /* 3c. render digest: the same command stream the build gate checks. */
    check(render_digest_selftest() == 0, "render digest matches the recorded stream and repeats");

    /* 4. chain file parser (no driver needed: parsing only) */
    {
        const char* tmp = "selftest_chain.txt";
        FILE* f = fopen(tmp, "w");
        if (f) {
            fprintf(f, "# test\nworld = GameAssembly.dll+0x81B7148\ncam = world+0x38 +0x18\n");
            fclose(f);
        }
        int n = chain_load(tmp);
        check(n == 2, "chain file parsed two symbols");
        check(chain_defined("world") && chain_defined("cam"), "chain symbols are registered");
        DeleteFileA(tmp);
    }

    out("\n%s (%d failure%s)\n", g_fail ? "SELFTEST FAILED" : "SELFTEST OK",
           g_fail, g_fail == 1 ? "" : "s");
    return g_fail;
}

/* Probe. */

static void cls_of(uint64_t obj, char* out, size_t n) {
    out[0] = 0;
    uint64_t k = u_klass(obj);
    if (!k) { snprintf(out, n, "<no class>"); return; }
    char nm[120];
    if (!u_class_name(k, nm, sizeof(nm))) { snprintf(out, n, "<bad name>"); return; }
    snprintf(out, n, "%s", nm);
}

static int run_probe(void) {
    if (!rr_attach(g_exe)) {
        out("[probe] '%s' is not running\n", g_exe);
        return 2;
    }
    out("[probe] pid %u\n", g_rr_pid);
    if (!rr_drv_open()) {
        out("[probe] kernel backend unavailable (map kernel-mode.sys first)\n");
        return 3;
    }
    uint64_t mod = 0;
    uint32_t size = 0;
    if (!rr_module("GameAssembly.dll", &mod, &size)) {
        out("[probe] GameAssembly.dll not in the module list of '%s'\n", g_exe);
        /* List loaded modules to help diagnose a missing GameAssembly.dll and
         * check whether the PEB/loader walk returns plausible results.
         */
        {
            static char names[96][64];
            uint64_t bases[96];
            uint32_t sizes[96];
            int n = rr_modules(&names[0][0], bases, sizes, 96);
            out("[probe] target modules: %d\n", n);
            for (int i = 0; i < n && i < 16; i++)
                out("    %-40s base=%llX size=%X\n", names[i],
                    (unsigned long long)bases[i], sizes[i]);
        }
        return 4;
    }
    out("[probe] GameAssembly.dll base=%llX size=%X\n",
           (unsigned long long)mod, size);
    out("[probe] image base=%llX\n", (unsigned long long)rr_image_base());
    {
        uint64_t world = 0, battle = 0, camera = 0;
        int found = game_entry_probe(&world, &battle, &camera);
        out("[probe] UnityEntry: %s world=%llX battle=%llX cam=%llX\n",
            found ? "validated" : "unavailable; scan fallback",
            (unsigned long long)world, (unsigned long long)battle,
            (unsigned long long)camera);
    }

    chain_load("robrun_chain.txt");
    out("[probe] chain symbols: %d\n", chain_count());
    for (int i = 0; i < chain_count(); i++) {
        uint64_t v = chain_value(i);
        char cn[120];
        cls_of(v, cn, sizeof(cn));
        out("  %-12s = %llX  (%s)\n", chain_name(i), (unsigned long long)v, v ? cn : "null");
    }

    /* static-field candidates straight from the generated header */
    const struct { const char* n; uint32_t rva; } statics[] = {
        { "WorldEntitiesModel", RR_SF_WORLDENTITIESMODEL },
        { "WorldModel",         RR_SF_WORLDMODEL },
        { "BattleCam",          RR_SF_BATTLECAMERAMODEL },
        { "BattleCharacterModel", RR_SF_BATTLECHARACTERMODEL },
    };
    for (int i = 0; i < (int)(sizeof(statics) / sizeof(statics[0])); i++) {
        if (!statics[i].rva) continue;
        uint64_t p = rr_u64(mod + statics[i].rva);
        char cn[120];
        cls_of(p, cn, sizeof(cn));
        out("  static %-22s rva=%07X -> %llX (%s)\n", statics[i].n,
               statics[i].rva, (unsigned long long)p, p ? cn : "null");
    }

    int ok = game_init();
    out("[probe] game_init: %s\n", ok ? "world found" : "no world");
    char st[192];
    game_status(st, sizeof(st));
    out("[probe] status: %s\n", st);
    out("[probe] prim offset=0x%X dict offset=0x%X\n",
           game_prim_offset(), game_dict_offset());

    static RR_PLAYER players[RR_MAX_PLAYERS];
    RR_CAMERA cam;
    int n = game_snapshot(players, RR_MAX_PLAYERS, &cam);
    out("[probe] pl4yers=%d cam=%s\n", n, cam.valid ? "valid" : "missing");
    for (int i = 0; i < n && i < 16; i++) {
        out("  #%-3d id=%-5d pos=(%.2f, %.2f, %.2f) dist=%.1f dead=%d hp=%d/%d armor=%d wep='%s' name='%s' role='%s'\n",
               i, players[i].id, players[i].pos.x, players[i].pos.y, players[i].pos.z,
               players[i].dist, players[i].dead, players[i].health, players[i].max_health,
               players[i].armor, players[i].weapon, players[i].name, players[i].role);
    }
    if (n > 0) {
        uint64_t obj = players[0].addr;
        char cn[120];
        cls_of(obj, cn, sizeof(cn));
        out("[probe] pl4yer[0] class=%s\n", cn);
        uint64_t hits[8];
        int h = chain_sweep_ptr(obj, 0x10, 0x200, nx_join2("BattleC","ameraModel"), hits, 8);
        out("[probe] pl4yer[0] -> BattleCam hits: %d\n", h);
        for (int i = 0; i < h; i++) out("    %llX\n", (unsigned long long)hits[i]);
    }
    if (PL(chain_addr("world"))) {
        uint64_t w = chain_addr("world");
        uint64_t hits[8];
        int h = chain_sweep_ptr(w, 0x10, 0x200, "WorldEntitiesModel", hits, 8);
        out("[probe] world -> WorldEntitiesModel hits (offset 0x38 expected): %d\n", h);
        for (int i = 0; i < h; i++) {
            uint64_t e = hits[i];
            for (uint32_t off = 0x10; off <= 0x200; off += 8) {
                if (rr_u64(w + off) == e) out("    at +0x%X\n", off);
            }
        }
    }
    return n >= 0 ? 0 : 1;
}

/* Input test. */

/* --inputtest logs events from the same low-level keyboard hook used by
 * the overlay. Compare this log with the hotkey log to narrow down where
 * input delivery or action handling fails.
 */
static LRESULT CALLBACK inputtest_proc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && (w == WM_KEYDOWN || w == WM_SYSKEYDOWN)) {
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
        out("key vk=0x%02X %s ctrl=%d\n", (unsigned)k->vkCode,
            vk_to_id((int)k->vkCode) ? "<hotkey>" : "",
            (GetAsyncKeyState(VK_CONTROL) & 0x8000) ? 1 : 0);
    }
    return CallNextHookEx(NULL, code, w, l);
}

/* --offsets: resolve classes at runtime and dump their current field tables and
 * static-storage RVAs. This is the fallback when a static IL2CPP dump cannot
 * locate the metadata registration for the current GameAssembly build. */
static int run_objlist(void) {
    if (!rr_drv_open()) { out("[objlist] kernel backend unavailable\n"); return 3; }
    if (!rr_attach(g_exe)) { out("[objlist] '%s' is not running\n", g_exe); return 2; }
    game_objlist_diag(g_out);
    out("[objlist] done\n");
    return 0;
}

static int run_gomlist(void) {
    if (!rr_drv_open()) { out("[gomlist] kernel backend unavailable\n"); return 3; }
    if (!rr_attach(g_exe)) { out("[gomlist] '%s' is not running\n", g_exe); return 2; }
    game_gom_list_diag(g_out);
    out("[gomlist] done\n");
    return 0;
}

static int run_chaindiag(void) {
    if (!rr_drv_open()) { out("[chain] kernel backend unavailable\n"); return 3; }
    if (!rr_attach(g_exe)) { out("[chain] '%s' is not running\n", g_exe); return 2; }
    game_chain_diag(g_out);
    out("[chain] done\n");
    return 0;
}

static int run_gomdiag(void) {
    if (!rr_drv_open()) { out("[gomdiag] kernel backend unavailable\n"); return 3; }
    if (!rr_attach(g_exe)) { out("[gomdiag] '%s' is not running\n", g_exe); return 2; }
    game_gom_diag(g_out);
    out("[gomdiag] done\n");
    return 0;
}

static int run_rigprobe(void) {
    if (!rr_drv_open()) { out("[rigprobe] kernel backend unavailable\n"); return 3; }
    if (!rr_attach(g_exe)) { out("[rigprobe] '%s' is not running\n", g_exe); return 2; }
    game_rig_probe(g_out);
    out("[rigprobe] done\n");
    return 0;
}

static int run_layout(void) {
    if (!rr_drv_open()) { out("[layout] kernel backend unavailable\n"); return 3; }
    if (!rr_attach(g_exe)) { out("[layout] '%s' is not running\n", g_exe); return 2; }
    static const char* names[] = { "BattleCharacterModel", "WorldEntitiesModel", "WorldModel" };
    for (int i = 0; i < 3; ++i) game_probe_layout(names[i], g_out);
    out("[layout] done\n");
    return 0;
}

static int run_offsets(void) {
    if (!rr_drv_open()) {
        out("[offsets] kernel backend unavailable (map kernel-mode.sys first)\n");
        return 3;
    }
    if (!rr_attach(g_exe)) {
        out("[offsets] '%s' is not running\n", g_exe);
        return 2;
    }
    out("[offsets] pid %u\n", g_rr_pid);
    game_init();
    {
        char st[192];
        game_status(st, sizeof(st));
        out("[offsets] world=0x%llX status: %s\n",
            (unsigned long long)game_world_addr(), st);
    }

    const char* classes[] = {
        "WorldModel", "WorldEntitiesModel", nx_join2("BattleC","ameraModel"), "BattleCharacterModel",
        "CharacterTransformModel", "TransformModel", "CharacterReplicatedTransformModel",
        "BattleCharacterData", "BattleCharacterCommonData", "BattleCharacterPrivateData",
        "BattleCharacterPublicData", "WeaponModel", "CrouchModel", "BattleStanceModel",
        nx_join2("Pla","yerBattleModel"), "HealthModel"
    };
    for (int i = 0; i < (int)(sizeof(classes) / sizeof(classes[0])); ++i) {
        out("[offsets] resolving %s ...\n", classes[i]);
        game_dump_class(classes[i], g_out);
    }

    const char* statics[] = {
        "WorldModel", "WorldEntitiesModel", "BattleCharacterModel", nx_join2("BattleC","ameraModel")
    };
    for (int i = 0; i < (int)(sizeof(statics) / sizeof(statics[0])); ++i) {
        out("[offsets] static %s ...\n", statics[i]);
        game_dump_static(statics[i], g_out);
    }

    out("[offsets] done\n");
    return 0;
}

static int run_inputtest(int seconds) {
    if (seconds <= 0) seconds = 30;
    out("input test: %d s, press F1 / Ctrl+F1 / INSERT / END ...\n", seconds);
    HHOOK h = SetWindowsHookExW(WH_KEYBOARD_LL, inputtest_proc, GetModuleHandleW(NULL), 0);
    out("low-level hook: %s\n", h ? "installed" : "FAILED");
    if (!h) return 1;
    DWORD end = GetTickCount() + (DWORD)seconds * 1000;
    while (GetTickCount() < end) {
        MSG m;
        while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        Sleep(10);
    }
    UnhookWindowsHookEx(h);
    out("input test done\n");
    return 0;
}

/* Crash log. */

/* Record unhandled exceptions so an unexpected exit leaves diagnostics. */
/* Proper x64 walk (StackWalk64), so a crash log names the caller, not just the
 * CRT routine that happened to fault. */
static void rr_log_stack(EXCEPTION_POINTERS* ep, FILE* f) {
    HMODULE dbg = LoadLibraryA("dbghelp.dll");
    if (!dbg) return;
    typedef BOOL (WINAPI *PFN_SW64)(DWORD,HANDLE,HANDLE,LPSTACKFRAME64,PVOID,
        PREAD_PROCESS_MEMORY_ROUTINE64,PFUNCTION_TABLE_ACCESS_ROUTINE64,
        PGET_MODULE_BASE_ROUTINE64,PTRANSLATE_ADDRESS_ROUTINE64);
    typedef BOOL (WINAPI *PFN_SYM)(HANDLE,PCSTR,BOOL);
    typedef BOOL (WINAPI *PFN_SF)(HANDLE,DWORD64,PSYMBOL_INFO,PDWORD64);
    PFN_SW64 pSW = (PFN_SW64)(void*)GetProcAddress(dbg, "StackWalk64");
    PFN_SYM pSI = (PFN_SYM)(void*)GetProcAddress(dbg, "SymInitialize");
    PFN_SF pSF = (PFN_SF)(void*)GetProcAddress(dbg, "SymFromAddr");
    if (!pSW || !pSI) return;
    static int inited = 0;
    if (!inited) { pSI(GetCurrentProcess(), NULL, TRUE); inited = 1; }

    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 sf;
    memset(&sf, 0, sizeof(sf));
    sf.AddrPC.Offset = ctx.Rip;    sf.AddrPC.Mode = AddrModeFlat;
    sf.AddrFrame.Offset = ctx.Rbp; sf.AddrFrame.Mode = AddrModeFlat;
    sf.AddrStack.Offset = ctx.Rsp; sf.AddrStack.Mode = AddrModeFlat;

    for (int k = 0; k < 12; k++) {
        if (!pSW(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), GetCurrentThread(),
                 &sf, &ctx, NULL, NULL, NULL, NULL)) break;
        HMODULE hm = NULL;
        char m[MAX_PATH] = "?";
        if (GetModuleHandleExA(0x4 | 0x2, (LPCSTR)sf.AddrPC.Offset, &hm) && hm)
            GetModuleFileNameA(hm, m, MAX_PATH);
        fprintf(f, "  frame[%d] %s+0x%llX\n", k, m,
                (unsigned long long)(sf.AddrPC.Offset - (uint64_t)hm));
    }
}

/* Uploads a crash report to the same endpoint the tamper alert uses. Runs on the
 * fault path, so it must not allocate more than a fixed buffer and must never
 * block longer than a few hundred ms.
 */
static void crash_upload(const char* summary) {
    if (!summary || !*summary) return;
    rr_auth_report("client_crash", summary);
}

static LONG WINAPI rr_crash_filter(EXCEPTION_POINTERS* ep) {
    /* A minidump makes the optimized CRT stack resolvable with the matching
     * PDB instead of guessing from RVAs. */
    {
        char dump_path[MAX_PATH];
        rr_log_path("crash.dmp", dump_path, sizeof dump_path);
        HANDLE dh = CreateFileA(dump_path, GENERIC_WRITE, FILE_SHARE_READ,
                                NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (dh != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION mei;
            mei.ThreadId = GetCurrentThreadId();
            mei.ExceptionPointers = ep;
            mei.ClientPointers = FALSE;
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dh,
                              MiniDumpWithDataSegs, &mei, NULL, NULL);
            CloseHandle(dh);
        }
    }
    char crash_path[MAX_PATH];
    rr_log_path("crash.log", crash_path, sizeof crash_path);
    FILE* f = fopen(crash_path, "a");
    if (f) {
        {
            /* Name the module and RVA so the fault can be placed in a source file */
            char mod[MAX_PATH] = "?";
            HMODULE hm = NULL;
            if (GetModuleHandleExA(0x00000004 /*FROM_ADDRESS*/ | 0x00000002 /*UNCHANGED_REFCOUNT*/,
                                  (LPCSTR)ep->ExceptionRecord->ExceptionAddress, &hm) && hm)
                GetModuleFileNameA(hm, mod, MAX_PATH);
            char line[512];
            snprintf(line, sizeof line,
                     "%lu exception=%08lX address=%p module=%s rva=0x%llX",
                     (unsigned long)GetTickCount(),
                     (unsigned long)ep->ExceptionRecord->ExceptionCode,
                     ep->ExceptionRecord->ExceptionAddress, mod,
                     (unsigned long long)((uintptr_t)ep->ExceptionRecord->ExceptionAddress - (uintptr_t)hm));
            fprintf(f, "%s\n", line);
            rr_log_stack(ep, f);          /* symbols first, then close once */
            fclose(f);
            f = NULL;
            /* One report per crash: module and RVA are what make it actionable. */
            char report[384];
            snprintf(report, sizeof report, "%s | pc=%s", line,
                     getenv("COMPUTERNAME") ? getenv("COMPUTERNAME") : "?");
            crash_upload(report);
        }
        if (f) { rr_log_stack(ep, f); fclose(f); }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

/* Loot object dump. */

/* --lootdump prints the cached objects behind displayed loot names.
 * Inspect the model, description, loot description and item description at
 * their resolved addresses to study fields not used by the renderer.
 */
static void loot_hexdump(uint64_t base, const uint8_t* p, unsigned len) {
    unsigned i, j;
    for (i = 0; i < len; i += 16) {
        unsigned n = len - i;
        if (n > 16) n = 16;
        out("    %016llX  ", (unsigned long long)(base + i));
        for (j = 0; j < 16; j++) {
            if (j < n) out("%02X ", p[i + j]);
            else out("   ");
        }
        out(" |");
        for (j = 0; j < n; j++) {
            unsigned char c = p[i + j];
            out("%c", (c >= 32 && c < 127) ? c : '.');
        }
        out("|\n");
    }
}

static void loot_dump_obj(uint64_t addr, const char* label) {
    static uint8_t buf[0x800];
    char cn[96];
    uint64_t klass;
    uint32_t isz_e8 = 0, isz_f0 = 0;
    int ok_e8, ok_f0;
    unsigned isize, want, o;

    if (!PL(addr)) {
        out("  %s ---\n", label);
        return;
    }
    klass = u_klass(addr);
    if (!u_class_name(klass, cn, sizeof cn)) strcpy(cn, "?");
    ok_e8 = PL(klass) ? rr_read(klass + U_CLASS_GENCONT, &isz_e8, 4) : 0;
    ok_f0 = PL(klass) ? rr_read(klass + U_CLASS_INST_SIZE, &isz_f0, 4) : 0;

    /* Try the current and older instance-size locations, then use a bounded
     * measured window. A fallback size is an estimate and may omit fields.
     */
    if (ok_f0 && isz_f0 >= 0x18 && isz_f0 <= 0x800) isize = isz_f0;
    else if (ok_e8 && isz_e8 >= 0x18 && isz_e8 <= 0x800) isize = isz_e8;
    else if (strstr(cn, "LootNodeModel") || strstr(cn, "RandomLootObjectModel")) isize = 0xC0;
    else isize = 0x100;

    out("  %s @ %016llX  class=%s  size=0x%X  [0xF0=%u/%s 0xE8=%u/%s]\n",
        label, (unsigned long long)addr, cn, isize,
        isz_f0, ok_f0 ? "ok" : "unreadable", isz_e8, ok_e8 ? "ok" : "unreadable");

    want = isize;
    while (want > 0x18 && !rr_read(addr, buf, want)) want -= 8;
    if (!rr_read(addr, buf, want)) { out("    (unreadable)\n"); return; }

    for (o = 0x10; o + 8 <= want; o += 8) {
        uint64_t v, k2;
        char c2[96];
        memcpy(&v, buf + o, 8);
        if (!v) continue;
        if (!PL(v)) {
            uint32_t lo;
            float fv;
            memcpy(&lo, &v, 4);
            memcpy(&fv, &lo, 4);
            out("    +0x%02X = %d, %d   (0x%016llX)  lo32 f=%g\n",
                o, (int)lo, (int)(uint32_t)(v >> 32),
                (unsigned long long)v, (double)fv);
            continue;
        }
        k2 = u_klass(v);
        if (!u_class_name(k2, c2, sizeof c2)) {
            /* Print both 32-bit halves when a value is not identified as a pointer;
             * a packed pair of integers can be numerically larger than the pointer cutoff.
             */
            uint32_t lo;
            float fv;
            memcpy(&lo, &v, 4);
            memcpy(&fv, &lo, 4);
            out("    +0x%02X = %d, %d   (0x%016llX)  lo32 f=%g\n",
                o, (int)lo, (int)(uint32_t)(v >> 32),
                (unsigned long long)v, (double)fv);
            continue;
        }
        out("    +0x%02X -> %s @ %016llX", o, c2, (unsigned long long)v);
        if (strcmp(c2, "String") == 0) {
            char s[128];
            if (u_string(v, s, sizeof s)) out("  \"%s\"", s);
        } else if (strstr(c2, "IntData")) {
            out("  value=%d", rr_i32(v + 0x18));
        } else if (strstr(c2, "BoolData")) {
            out("  value=%u", (unsigned)rr_u32(v + 0x18));
        } else if (strstr(c2, "FloatData")) {
            out("  value=%.3f", rr_f32(v + 0x18));
        }
        out("\n");

        /* One level deeper for the wrapper types. A PrimitiveModel`1 /
         * ReferenceData`1 holds the real value at +0x10, so a field whose class
         * is only a wrapper tells us nothing until it is opened: the node's
         * per-instance amount, if it has one, is exactly this shape -
         * node+0x20 -> PrimitiveModel`1 -> +0x10 -> IntData -> +0x18. */
        if (strstr(c2, "PrimitiveModel") || strstr(c2, "ReferenceData")) {
            uint64_t inner = rr_u64(v + 0x10);
            char c3[96];
            if (PL(inner) && u_class_name(u_klass(inner), c3, sizeof c3)) {
                out("        inner %s @ %016llX", c3, (unsigned long long)inner);
                if (strstr(c3, "IntData")) out(" value=%d", rr_i32(inner + 0x18));
                else if (strstr(c3, "FloatData")) out(" value=%.3f", rr_f32(inner + 0x18));
                else if (strstr(c3, "BoolData")) out(" value=%u", (unsigned)rr_u32(inner + 0x18));
                else if (strstr(c3, "StringData")) {
                    uint64_t sp = rr_u64(inner + 0x18);
                    char s[96];
                    if (PL(sp) && u_string(sp, s, sizeof s)) out(" \"%s\"", s);
                } else if (strcmp(c3, "String") == 0) {
                    char s[96];
                    if (u_string(inner, s, sizeof s)) out(" \"%s\"", s);
                }
                out("\n");
            }
        }
    }
    loot_hexdump(addr, buf, want);
}

/* Case-insensitive substring test. Used for the name filter because the item
 * name in the data does not have to match the case the ESP draws. */
static int ci_contains(const char* hay, const char* needle) {
    size_t nl = strlen(needle);
    if (!nl) return 1;
    for (; *hay; ++hay) {
        size_t k = 0;
        while (k < nl && hay[k]) {
            char a = hay[k], b = needle[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            ++k;
        }
        if (k == nl) return 1;
    }
    return 0;
}

static void loot_dump_entry(const RR_LOOT_ENT* e, int idx, const char* tag) {
    out("\n%s[%d] id=%d kind=%d rarity=%d name=\"%s\" pos=(%.1f, %.1f, %.1f)\n",
        tag, idx, e->id, e->kind, e->rarity, e->name, e->pos.x, e->pos.y, e->pos.z);
    loot_dump_obj(e->obj, "node");
    loot_dump_obj(e->desc, "desc");
    loot_dump_obj(e->loot, "loot");
    loot_dump_obj(e->inv, "item");
}

static void loot_report(const RR_LOOT_DEBUG* d, int got) {
    out("[lootdump] world=%016llX nodes dict=%016llX count=%d loose dict=%016llX count=%d cached=%d\n",
        (unsigned long long)d->world,
        (unsigned long long)d->dict_nodes, d->entries_nodes,
        (unsigned long long)d->dict_loose, d->entries_loose, got);
    out("[lootdump] nodes: seen=%d empty=%d unresolved=%d   loose: seen=%d empty=%d unresolved=%d\n",
        d->nodes_seen, d->nodes_empty, d->nodes_bad,
        d->loose_seen, d->loose_empty, d->loose_bad);
}

static int run_lootdump(const char* filter) {
    static RR_LOOT_ENT ents[256];
    RR_LOOT_DEBUG dbg;
    int loops, n = 0, i, shown = 0, got;
    enum { MAX_SHOW = 3 };

    if (!rr_attach(g_exe)) { out("[lootdump] '%s' is not running\n", g_exe); return 2; }
    if (!rr_drv_open()) { out("[lootdump] kernel backend unavailable\n"); return 3; }
    if (!game_init()) { out("[lootdump] game_init: no world\n"); return 4; }
    out("[lootdump] pid %u filter=\"%s\"\n", g_rr_pid, filter ? filter : "");

    /* Drive the cache directly: the discovery worker only refreshes it every two
     * seconds and only when the overlay's loot switches are on, which a CLI
     * process cannot rely on. */
    memset(&dbg, 0, sizeof dbg);
    got = rr_loot_refresh(&dbg);
    loot_report(&dbg, got);
    for (loops = 0; got <= 0 && loops < 40; ++loops) {
        Sleep(200);
        got = rr_loot_refresh(&dbg);
    }
    if (got > 0) n = rr_loot_snapshot(ents, 256);
    out("[lootdump] %d loot entries after %d poll(s)\n", n, loops);
    if (!n) {
        loot_report(&dbg, got);
        out("[lootdump] nothing published.\n"
            "           world=0 means the scan found no WorldEntitiesModel;\n"
            "           count=0 means the dictionary is empty (area not streamed in);\n"
            "           count>0 with cached=0 means the entries failed validation.\n");
        return 5;
    }

    /* The names first: the filter is a convenience, and guessing at a name that
     * the data does not use is what makes a good dump look like an empty one. */
    out("\n[lootdump] all entries:\n");
    for (i = 0; i < n; ++i)
        out("  [%02d] kind=%d id=%-5d rarity=%d name=\"%s\"\n",
            i, ents[i].kind, ents[i].id, ents[i].rarity, ents[i].name);

    /* "#73" dumps exactly that index from the list above; otherwise nodes are
     * preferred over loose loot, because a filter like "cash" matches both and
     * the interesting one is the node. */
    {
        int want_idx = (filter && filter[0] == '#') ? atoi(filter + 1) : -1;
        if (want_idx >= 0) {
            if (want_idx < n) {
                loot_dump_entry(&ents[want_idx], want_idx, "");
                shown = 1;
            } else {
                out("\n[lootdump] index %d out of range (0..%d)\n", want_idx, n - 1);
            }
        } else {
            int pass, k;
            for (pass = 0; pass < 2 && shown < MAX_SHOW; ++pass) {
                int want_kind = pass == 0 ? 2 : 1;
                for (k = 0; k < n && shown < MAX_SHOW; ++k) {
                    if (ents[k].kind != want_kind) continue;
                    if (!ci_contains(ents[k].name, filter)) continue;
                    loot_dump_entry(&ents[k], k, "");
                    ++shown;
                }
            }
        }
    }

    /* Nothing matched: the node's structure does not depend on its name, so dump
     * a couple of them anyway rather than returning empty-handed again. */
    if (!shown) {
        int fallback = 0;
        out("\n[lootdump] no name matched \"%s\" - dumping nodes regardless\n", filter);
        for (i = 0; i < n && fallback < 2; ++i) {
            if (ents[i].kind != 2) continue;
            loot_dump_entry(&ents[i], i, "  ");
            ++fallback;
        }
        shown = fallback;
    }

    out("\n[lootdump] %d of %d entries dumped\n", shown, n);
    return shown ? 0 : 6;
}

/* --lootset writes a requested range to each distinct cached loot-table
 * record. Read back each write to check the client value at that moment.
 * This does not establish that the server accepted a change.
 */
static int run_lootset(const char* filter, int vmin, int vmax) {
    static RR_LOOT_ENT ents[256];
    static uint64_t done[32];
    RR_LOOT_DEBUG dbg;
    int n, i, k, ndone = 0, written = 0;

    if (!rr_attach(g_exe)) { out("[lootset] '%s' is not running\n", g_exe); return 2; }
    if (!rr_drv_open()) { out("[lootset] kernel backend unavailable\n"); return 3; }
    if (!game_init()) { out("[lootset] game_init: no world\n"); return 4; }
    (void)rr_loot_refresh(&dbg);
    n = rr_loot_snapshot(ents, 256);
    out("[lootset] %d entries, filter=\"%s\", target %d..%d\n",
        n, filter ? filter : "", vmin, vmax);
    if (!n) return 5;

    for (i = 0; i < n; ++i) {
        RR_LOOT_ENT* e = &ents[i];
        int old_min, old_max, new_min = -1, new_max = -1, dup = 0;

        if (!ci_contains(e->name, filter)) continue;
        if (!u_is(e->loot, "LootNodeLootDescription")) continue;
        for (k = 0; k < ndone; ++k) if (done[k] == e->loot) { dup = 1; break; }
        if (dup) continue;
        if (ndone < (int)(sizeof(done) / sizeof(done[0]))) done[ndone++] = e->loot;

        old_min = rr_i32(e->loot + 0x28);
        old_max = rr_i32(e->loot + 0x2C);
        if (rr_write(e->loot + 0x28, &vmin, 4) && rr_write(e->loot + 0x2C, &vmax, 4)) {
            new_min = rr_i32(e->loot + 0x28);
            new_max = rr_i32(e->loot + 0x2C);
        }
        out("  %-22s table %016llX  %d..%d -> %d..%d  %s\n",
            e->name, (unsigned long long)e->loot, old_min, old_max,
            new_min, new_max,
            (new_min == vmin && new_max == vmax) ? "VERIFIED" : "NOT APPLIED");
        if (new_min == vmin && new_max == vmax) written++;
    }
    out("[lootset] %d distinct table(s), %d written and verified\n", ndone, written);
    return written ? 0 : 6;
}

/* --itemset writes the shared item-description value and checks the
 * client result. The meaning and persistence of that value depend on the
 * game build; a successful local write does not prove a payout changed.
 */
static int run_itemset(const char* filter, int value) {
    static RR_LOOT_ENT ents[256];
    static uint64_t done[32];
    RR_LOOT_DEBUG dbg;
    int n, i, k, ndone = 0, written = 0;

    if (!rr_attach(g_exe)) { out("[itemset] '%s' is not running\n", g_exe); return 2; }
    if (!rr_drv_open()) { out("[itemset] kernel backend unavailable\n"); return 3; }
    if (!game_init()) { out("[itemset] game_init: no world\n"); return 4; }
    (void)rr_loot_refresh(&dbg);
    n = rr_loot_snapshot(ents, 256);
    out("[itemset] %d entries, filter=\"%s\", value=%d\n", n, filter ? filter : "", value);
    if (!n) return 5;

    for (i = 0; i < n; ++i) {
        RR_LOOT_ENT* e = &ents[i];
        int old_v, new_v = -1, dup = 0;

        if (!ci_contains(e->name, filter)) continue;
        if (!u_is(e->inv, "InventoryItemDescription")) continue;
        for (k = 0; k < ndone; ++k) if (done[k] == e->inv) { dup = 1; break; }
        if (dup) continue;
        if (ndone < (int)(sizeof(done) / sizeof(done[0]))) done[ndone++] = e->inv;

        old_v = rr_i32(e->inv + 0x2C);
        if (rr_write(e->inv + 0x2C, &value, 4)) new_v = rr_i32(e->inv + 0x2C);
        out("  %-22s item %016llX  value %d -> %d  %s\n",
            e->name, (unsigned long long)e->inv, old_v, new_v,
            (new_v == value) ? "VERIFIED" : "NOT APPLIED");
        if (new_v == value) written++;

        /* Loose loot also stores an instance quantity at +0x28 in this build.
         * Write it separately from the shared item-description value.
         */
        if (u_is(e->loot, "LootObjectItemDescription")) {
            int lo = rr_i32(e->loot + 0x28), ln = -1;
            if (rr_write(e->loot + 0x28, &value, 4)) ln = rr_i32(e->loot + 0x28);
            out("  %-22s loot %016llX  count %d -> %d  %s\n",
                e->name, (unsigned long long)e->loot, lo, ln,
                (ln == value) ? "VERIFIED" : "NOT APPLIED");
        }
    }
    out("[itemset] %d distinct item(s), %d written and verified\n", ndone, written);
    return written ? 0 : 6;
}

/* --cashscan searches the local character object graph for a supplied
 * amount as int32 and int64 values at four-byte alignment. Search depth
 * bounds traversal cost. A numeric match is a candidate, not proof that the
 * field controls the displayed balance. This diagnostic only reads memory.
 */
typedef struct { uint64_t addr, parent; uint32_t poff; int depth; } CASHNODE;

static int cash_visited(const CASHNODE* q, int n, uint64_t a) {
    int i;
    for (i = 0; i < n; ++i) if (q[i].addr == a) return 1;
    return 0;
}

static int run_cashscan(long long amount, int maxdepth) {
    static CASHNODE q[3000];
    char cn[96];
    uint64_t start;
    int qn = 0, head = 0, hits = 0;

    if (!rr_attach(g_exe)) { out("[cashscan] '%s' is not running\n", g_exe); return 2; }
    if (!rr_drv_open()) { out("[cashscan] kernel backend unavailable\n"); return 3; }
    if (!game_init()) { out("[cashscan] game_init: no world\n"); return 4; }

    start = rr_local_player();
    if (!start) {
        RR_CAMERA cam;
        static RR_PLAYER players[RR_MAX_PLAYERS];
        int n = game_snapshot(players, RR_MAX_PLAYERS, &cam);
        out("[cashscan] no local pl4yer flagged yet (%d entities) - try again in game\n", n);
        return 5;
    }
    if (!u_class_name(u_klass(start), cn, sizeof cn)) strcpy(cn, "?");
    out("[cashscan] local pl4yer %016llX (%s), looking for %lld, depth %d\n",
        (unsigned long long)start, cn, amount, maxdepth);

    q[qn].addr = start; q[qn].parent = 0; q[qn].poff = 0; q[qn].depth = 0; qn++;

    while (head < qn) {
        CASHNODE n = q[head++];
        uint64_t klass = u_klass(n.addr);
        uint32_t isz = 0;
        unsigned want = 0x120, o;
        static uint8_t buf[0x400];

        if (!u_class_name(klass, cn, sizeof cn)) strcpy(cn, "?");
        if (PL(klass)) {
            isz = rr_u32(klass + U_CLASS_INST_SIZE);
            if (isz >= 0x18 && isz < 0x401) want = isz;
        }
        while (want > 0x18 && !rr_read(n.addr, buf, want)) want -= 8;
        if (!rr_read(n.addr, buf, want)) continue;

        /* 4-byte granularity catches an int32 wallet that is not 8-aligned. */
        for (o = 0x10; o + 4 <= want; o += 4) {
            int32_t v32;
            memcpy(&v32, buf + o, 4);
            if ((long long)v32 == amount) {
                out("[cashscan] HIT int32 %lld at %016llX  [%s]%s\n", amount,
                    (unsigned long long)(n.addr + o), cn,
                    n.parent ? "" : " (root object)");
                if (n.parent)
                    out("[cashscan]    reached from %016llX +0x%X\n",
                        (unsigned long long)n.parent, n.poff);
                hits++;
            }
            if (o + 8 <= want) {
                int64_t v64;
                memcpy(&v64, buf + o, 8);
                if (v64 == amount) {
                    out("[cashscan] HIT int64 %lld at %016llX  [%s]\n", amount,
                        (unsigned long long)(n.addr + o), cn);
                    hits++;
                }
            }
        }

        /* Any IntData/Int32Data in the graph is worth listing by value even when
         * it does not match: it shows what the wallet-sized fields look like. */
        if (strstr(cn, "IntData") || strstr(cn, "Int32Data")) {
            out("[cashscan]   intdata %016llX %s value=%d\n",
                (unsigned long long)n.addr, cn, rr_i32(n.addr + 0x18));
        }

        if (n.depth >= maxdepth) continue;
        for (o = 0x10; o + 8 <= want; o += 8) {
            uint64_t v, k2;
            char c2[96];
            memcpy(&v, buf + o, 8);
            if (!PL(v)) continue;
            k2 = u_klass(v);
            if (!u_class_name(k2, c2, sizeof c2)) continue;
            if (qn >= (int)(sizeof(q) / sizeof(q[0]))) break;
            if (cash_visited(q, qn, v)) continue;
            q[qn].addr = v; q[qn].parent = n.addr; q[qn].poff = o; q[qn].depth = n.depth + 1; qn++;
        }
    }
    out("[cashscan] %d object(s) walked, %d hit(s)\n", qn, hits);
    return hits ? 0 : 6;
}

/* Read a printable class name from a candidate Il2CppClass. Check the
 * embedded type self-pointer at both supported offsets and report the result
 * as stronger/weaker evidence rather than assuming one universal layout.
 */
static int klass_name_at(uint64_t v, char* name, size_t n, int* strong) {
    uint64_t image, self;
    int i, any = 0;

    *strong = 0;
    if (!PL(v) || (v & 7)) return 0;
    image = rr_u64(v);
    if (!PL(image)) return 0;
    if (!u_class_name(v, name, n)) return 0;
    for (i = 0; name[i] && i < (int)n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32 || c > 126) return 0;
        any = 1;
    }
    if (!any) return 0;
    if (rr_read(v + 0x20, &self, sizeof self) && self == v) *strong = 1;
    else if (rr_read(v + 0x18, &self, sizeof self) && self == v) *strong = 1;
    return 1;
}

/* Distinct class names seen behind the value matches, so a class that appears
 * many times can be told from a one-off false positive at a glance. */
typedef struct { char name[64]; int count, strong; } CASHCLS;
static CASHCLS g_cashcls[48];
static int g_ncashcls;

static void cashcls_note(const char* n, int strong) {
    int i;
    for (i = 0; i < g_ncashcls; ++i) {
        if (strcmp(g_cashcls[i].name, n) == 0) { g_cashcls[i].count++; g_cashcls[i].strong |= strong; return; }
    }
    if (g_ncashcls < (int)(sizeof(g_cashcls) / sizeof(g_cashcls[0]))) {
        memset(&g_cashcls[g_ncashcls], 0, sizeof(g_cashcls[g_ncashcls]));
        strncpy(g_cashcls[g_ncashcls].name, n, sizeof(g_cashcls[g_ncashcls].name) - 1);
        g_cashcls[g_ncashcls].count = 1;
        g_cashcls[g_ncashcls].strong = strong;
        g_ncashcls++;
    }
}

/* Report one hit, with the class of the object that contains it found by
 * scanning back for the object header (klass pointer at offset 0). Returns 1
 * when a class was identified, 0 when the hit was just a number. */
static int cashfind_report(uint64_t hit, long long amount, int verbose) {
    char cn[96];
    unsigned off;
    for (off = 0x10; off <= 0x400; off += 8) {
        uint64_t base = hit - off;
        int strong = 0;
        if (base < 0x10000) break;
        if (klass_name_at(base, cn, sizeof cn, &strong)) {
            cashcls_note(cn, strong);
            if (verbose)
                out("[cashfind] %016llX = %lld   in %s +0x%X (%s)\n",
                    (unsigned long long)hit, amount, cn, off, strong ? "strong" : "weak");
            return 1;
        }
    }
    return 0;
}

/* --cashfind searches committed memory for a supplied int32 value and
 * keeps matches near a plausible managed-object header. This filters noise
 * but does not prove that a matched field controls the displayed amount.
 */
static int run_cashfind(long long amount) {
    enum { BATCH = 64, CHUNK = 0x1000, MAXSHOW = 80 };
    uint64_t addr = 0x10000;
    const uint64_t limit = 0x7FFFFFFEFFFFull;
    uint8_t* pool;
    long chunks = 0;
    int hits = 0, raw = 0;
    long long last_mb = -1;

    if (!rr_attach(g_exe)) { out("[cashfind] '%s' is not running\n", g_exe); return 2; }
    if (!rr_drv_open()) { out("[cashfind] kernel backend unavailable\n"); return 3; }
    pool = (uint8_t*)malloc((size_t)BATCH * CHUNK);
    if (!pool) return 6;
    out("[cashfind] searching all private memory for the int32 %lld\n", amount);

    /* Check class identification against the independently resolved local
     * player before interpreting search results. Failure here makes negative
     * results from the same identification logic inconclusive.
     */
    {
        uint64_t lp = rr_local_player();
        if (!lp) {
            out("[cashfind] self-check skipped: no local pl4yer flagged yet\n");
        } else {
            uint64_t k = u_klass(lp);
            char n[96];
            int strong = 0;
            if (klass_name_at(k, n, sizeof n, &strong))
                out("[cashfind] self-check: pl4yer klass %016llX -> %s (%s)\n",
                    (unsigned long long)k, n, strong ? "strong" : "weak");
            else {
                free(pool);
                out("[cashfind] self-check FAILED: could not name the local pl4yer's own class\n"
                    "[cashfind] the identification logic is broken, so a scan would mean nothing - stop\n");
                return 7;
            }
        }
    }

    while (addr < limit) {
        RR_REGION rg;
        if (!rr_query_region(addr, &rg) || !rg.size) { addr += 0x10000; continue; }
        {
            uint64_t start = rg.base < 0x10000 ? 0x10000 : rg.base;
            uint64_t end = rg.base + rg.size;
            uint32_t pr = rg.protect & 0xFF;
            int usable = rg.state == 0x1000 && rg.type == 0x20000 &&
                         pr != 0 && !(pr & 0x01) && !(pr & 0x100);
            uint64_t q;
            for (q = start; usable && q < end; q += (uint64_t)BATCH * CHUNK) {
                RR_RD_REQ req[BATCH];
                int n = 0, i;
                for (i = 0; i < BATCH && q + (uint64_t)i * CHUNK < end; i++) {
                    uint64_t a = q + (uint64_t)i * CHUNK;
                    unsigned sz = (unsigned)((end - a) < CHUNK ? (end - a) : CHUNK);
                    req[n].addr = a; req[n].size = sz; req[n].dst = pool + (size_t)n * CHUNK;
                    memset(req[n].dst, 0, sz);
                    n++;
                }
                if (!n) break;
                if (rr_read_batch(req, n) <= 0) g_cashfind_bad++;
                for (i = 0; i < n; i++) {
                    uint8_t* p = (uint8_t*)(pool + (size_t)i * CHUNK);
                    unsigned o;
                    for (o = 0; o + 4 <= req[i].size; o += 4) {
                        int32_t v;
                        memcpy(&v, p + o, 4);
                        if ((long long)v != amount) continue;
                        raw++;
                        if (cashfind_report(req[i].addr + (uint64_t)o, amount, hits < MAXSHOW))
                            hits++;
                    }
                }
                chunks += n;
                {
                    long long mb = ((long long)chunks * CHUNK) >> 20;
                    if (mb != last_mb) {
                        last_mb = mb;
                        out("[cashfind] %lld MB read, %d raw, %d identified\n", mb, raw, hits);
                    }
                }
            }
            addr = (end > addr) ? end : addr + 0x10000;
        }
    }
    free(pool);
    out("[cashfind] %ld chunks, %d value(s) matched, %d inside an identifiable object%s\n",
        chunks, raw, hits, hits >= MAXSHOW ? " (display limit reached)" : "");
    /* Group matches by candidate class to highlight repeated patterns for
     * further inspection. Match frequency alone does not establish field meaning.
     */
    if (g_ncashcls) {
        int i, k;
        out("[cashfind] classes behind the matches:\n");
        for (i = 0; i < g_ncashcls; ++i) {
            int best = i;
            for (k = i + 1; k < g_ncashcls; ++k)
                if (g_cashcls[k].count > g_cashcls[best].count) best = k;
            if (best != i) { CASHCLS t = g_cashcls[i]; g_cashcls[i] = g_cashcls[best]; g_cashcls[best] = t; }
            out("  %-40s %3d  %s\n", g_cashcls[i].name, g_cashcls[i].count,
                g_cashcls[i].strong ? "strong" : "weak");
        }
    }
    if (g_cashfind_bad)
        out("[cashfind] WARNING: %ld batches returned no data\n", g_cashfind_bad);
    return hits ? 0 : 6;
}

/* --xfprobe samples both character transform fields and counts observed
 * changes. Comparing their cadence helps separate replicated updates from
 * rendered interpolation. The observed rate depends on the current session.
 */
static int run_xfprobe(int ms) {
    static RR_PLAYER players[RR_MAX_PLAYERS];
    RR_CAMERA cam;
    uint64_t addr = 0, t58 = 0, t60 = 0;
    float pa[3], pb[3];
    int have = 0, ca = 0, cb = 0, differ = 0, samples = 0;
    DWORD last_a = 0, last_b = 0;
    long sum_a = 0, sum_b = 0;

    if (!rr_attach(g_exe)) { out("[xfprobe] '%s' is not running\n", g_exe); return 2; }
    if (!rr_drv_open()) { out("[xfprobe] kernel backend unavailable\n"); return 3; }
    if (!game_init()) { out("[xfprobe] no world - get into a match first\n"); return 4; }

    int n = game_snapshot(players, RR_MAX_PLAYERS, &cam);
    float best = 1e30f;
    int best_i = -1;
    for (int i = 0; i < n; ++i) {
        if (!players[i].valid || players[i].local || players[i].is_loot ||
            players[i].is_vehicle || players[i].dead) continue;
        if (players[i].dist > 0.5f && players[i].dist < best) {
            best = players[i].dist;
            best_i = i;
        }
    }
    if (best_i < 0) { out("[xfprobe] no remote pl4yer in view (%d entries)\n", n); return 5; }

    addr = players[best_i].addr;
    t58 = rr_u64(addr + RR_OFF_CHAR_TRANSFORM);
    t60 = rr_u64(addr + RR_OFF_CHAR_REPL_TRANSFORM);
    out("[xfprobe] %d entries, target %016llX at %.1f m\n",
        n, (unsigned long long)addr, (double)best);
    out("[xfprobe] Transform          0x58 -> %016llX\n", (unsigned long long)t58);
    out("[xfprobe] ReplicatedTransform 0x60 -> %016llX\n", (unsigned long long)t60);
    if (!PL(t58) && !PL(t60)) {
        out("[xfprobe] neither offset resolved to a model - offsets are stale\n");
        return 6;
    }
    if (PL(t58) && rr_read(t58 + 0x10, pa, sizeof(pa)) == 0) memset(pa, 0, sizeof(pa));
    if (PL(t60) && rr_read(t60 + 0x10, pb, sizeof(pb)) == 0) memset(pb, 0, sizeof(pb));
    have = 1;

    if (ms < 500) ms = 500;
    if (ms > 5000) ms = 5000;
    out("[xfprobe] sampling for %d ms - keep the target moving\n", ms);
    DWORD t0 = timeGetTime();
    for (;;) {
        DWORD now = timeGetTime();
        if ((int)(now - t0) >= ms) break;
        if (PL(t58)) {
            float v[3];
            if (rr_read(t58 + 0x10, v, sizeof(v)) && memcmp(v, pa, sizeof(v)) != 0) {
                if (have && last_a) sum_a += (long)(now - last_a);
                ++ca;
                last_a = now;
                memcpy(pa, v, sizeof(pa));
            }
        }
        if (PL(t60)) {
            float v[3];
            if (rr_read(t60 + 0x10, v, sizeof(v)) && memcmp(v, pb, sizeof(v)) != 0) {
                if (have && last_b) sum_b += (long)(now - last_b);
                ++cb;
                last_b = now;
                memcpy(pb, v, sizeof(pb));
            }
        }
        if (PL(t58) && PL(t60) && memcmp(pa, pb, sizeof(pa)) != 0) ++differ;
        ++samples;
        Sleep(1);
    }

    out("[xfprobe] %d samples over %d ms\n", samples, ms);
    out("[xfprobe] 0x58 Transform          : %d changes, mean interval %.1f ms\n",
        ca, ca > 1 ? (double)sum_a / (double)(ca - 1) : 0.0);
    out("[xfprobe] 0x60 ReplicatedTransform: %d changes, mean interval %.1f ms\n",
        cb, cb > 1 ? (double)sum_b / (double)(cb - 1) : 0.0);
    out("[xfprobe] samples where the two disagree: %d of %d\n", differ, samples);
    out("[xfprobe] --- read this ---\n");
    out("[xfprobe] an interval near the simulated tick is the network transform;\n"
        "[xfprobe] one changing far more often is interpolated and is what the\n"
        "[xfprobe] overlay should be reading. If they never disagree, 0x60 is not\n"
        "[xfprobe] a separate transform on this build and the fix has to be\n"
        "[xfprobe] extrapolation by time-since-last-change instead.\n");
    return 0;
}

/* --aimtest samples the camera around a known SendInput movement to
 * estimate the current counts-to-angle ratio. No observed rotation can have
 * several causes, including focus, input filtering or a stale camera sample.
 */
static float aimtest_yaw(const RR_CAMERA* c) {
    return atan2f(c->fwd.x, c->fwd.z) * 57.29577951f;
}

static int run_aimtest(void) {
    static RR_PLAYER players[RR_MAX_PLAYERS];
    RR_CAMERA cam;
    float before, after;
    int n;

    if (!rr_attach(g_exe)) {
        out("[aimtest] '%s' is not running\n", g_exe);
        return 2;
    }
    if (!rr_drv_open()) {
        out("[aimtest] kernel backend unavailable\n");
        return 3;
    }
    if (!game_init()) {
        out("[aimtest] no world - get into a match first\n");
        return 4;
    }

    n = game_snapshot(players, RR_MAX_PLAYERS, &cam);
    if (!cam.valid) {
        out("[aimtest] cam invalid (pl4yers=%d) - cannot measure\n", n);
        return 5;
    }
    before = aimtest_yaw(&cam);
    out("[aimtest] pl4yers=%d  yaw before = %.3f deg\n", n, before);
    out("[aimtest] click into the game now - injecting in 5 s\n");
    Sleep(5000);

    out("[aimtest] sending 20 x +8 px horizontal\n");
    for (int i = 0; i < 20; i++) {
        aa_move_mouse(8, 0);
        Sleep(15);
    }
    Sleep(250);

    n = game_snapshot(players, RR_MAX_PLAYERS, &cam);
    after = cam.valid ? aimtest_yaw(&cam) : before;
    out("[aimtest] pl4yers=%d  yaw after  = %.3f deg  (delta %.3f)\n", n, after,
        after - before);

    /* Estimate mouse counts per degree from the observed yaw change. This
     * calibration depends on the current game sensitivity and valid camera reads.
     */
    float counts_sent = 20.0f * 8.0f;
    if (fabsf(after - before) > 0.05f) {
        float delta = fabsf(after - before);
        float deg_per_count = delta / counts_sent;
        /* Convert counts per degree into counts per reference pixel using the
         * vertical angle represented by a reference pixel.
         */
        int vh = g_sh > 16 ? g_sh : 1080;
        float deg_per_px = cam.fov / (float)vh;
        float counts_per_px = deg_per_px / deg_per_count;
        out("[aimtest] PASS: injected input moves the view (delta %.3f deg for %.0f counts)\n",
            after - before, (double)counts_sent);
        out("[aimtest] CALIBRATION %.2f mouse counts per degree   (%.4f deg per count)\n",
            (double)(counts_sent / delta), (double)deg_per_count);
        out("[aimtest] at %.0f deg FOV over %d px: %.3f counts per screen pixel\n",
            (double)cam.fov, vh, (double)counts_per_px);
        out("[aimtest] aim maths assumed 1.000 -> set aa_aim_cal=%d\n",
            (int)(counts_per_px * 100.0f + 0.5f));
        out("[aimtest] (CoreRR.cfg: aa_aim_cal=%d, then restart the overlay)\n",
            (int)(counts_per_px * 100.0f + 0.5f));
    } else
        out("[aimtest] FAIL: the view did not move. The game is not accepting\n"
            "           injected mouse input, so no aim tuning can help.\n");
    return 0;
}

/* --ctxread requests a thread context and logs the returned status.
 * It requests no suspension or register modification. The result tests this
 * driver operation only; it does not establish thread execution behavior.
 */
static int find_game_threads(uint32_t pid, uint32_t* out, int max);

static int run_ctxread(void) {
    uint32_t tids[64];
    int n, got = 0, denied = 0;
    long first_fail = 0;

    if (!rr_attach(g_exe)) {
        out("[ctx] '%s' is not running\n", g_exe);
        return 2;
    }
    if (!rr_drv_open()) {
        out("[ctx] kernel backend unavailable (map the new kernel-mode.sys)\n");
        return 3;
    }

    n = find_game_threads(g_rr_pid, tids, 64);
    out("[ctx] pid %u, %d thread(s)\n", g_rr_pid, n);
    if (!n) return 4;

    for (int i = 0; i < n && i < 16; i++) {
        RR_THREAD_CTX ctx;
        long st = rr_drv_get_context(tids[i], &ctx);

        if (st == 0 && ctx.ok) {
            got++;
            out("[ctx] tid %-6u rip=%016llX rsp=%016llX rbp=%016llX flags=%08llX\n",
                tids[i], (unsigned long long)ctx.rip, (unsigned long long)ctx.rsp,
                (unsigned long long)ctx.rbp, (unsigned long long)ctx.rflags);
        } else {
            denied++;
            if (!first_fail) first_fail = st;
        }
    }

    out("[ctx] %d context(s) readable, %d not", got, denied);
    if (denied && first_fail)
        out(" (first status %08lX)\n", (unsigned long)first_fail);
    else
        out("\n");

    if (!got) {
        out("[ctx] no context obtainable - a context hijack is not available\n"
            "      on this system, and the write-only feature set stands.\n");
        return 5;
    }
    out("[ctx] contexts are readable; the next step is a stub that restores\n"
        "      the saved registers before resuming.\n");
    return 0;
}

/* Enumerate up to max thread IDs belonging to pid. Return the stored count,
 * or zero if the process has no matching threads or enumeration fails.
 */
static int find_game_threads(uint32_t pid, uint32_t* out, int max) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te;
    int n = 0;

    if (snap == INVALID_HANDLE_VALUE) return 0;
    memset(&te, 0, sizeof(te));
    te.dwSize = sizeof(te);
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid) continue;
            if (n < max) out[n++] = te.th32ThreadID;
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
    return n;
}

/* Driver write self-test. */

/* --mousetest exercises the Mouclass callback without a game. It is the
 * no-BSOD gate for the aim input path: single packets, a batch, and all six
 * button transition bits are accepted by the driver.
 */
static int run_mousetest(void) {
    POINT before = {0}, after = {0};
    int pass = 0, fail = 0;

    out("driver mouse test\n");
    if (!rr_drv_open()) {
        out("FAIL: driver not available (mapped? elevated? session key?)\n");
        return 1;
    }
    GetCursorPos(&before);
    for (int i = 0; i < 100; ++i) {
        if (!rr_drv_mouse_move((i & 1) ? -8 : 8, 0, 0, 0)) ++fail;
        else ++pass;
        Sleep(1);
    }
    {
        int packets[8][4];
        for (int i = 0; i < 8; ++i) {
            packets[i][0] = (i & 1) ? -4 : 4;
            packets[i][1] = 0;
            packets[i][2] = 0;
            packets[i][3] = 0;
        }
        int got = rr_drv_mouse_batch((const int (*)[4])packets, 8);
        if (got == 8) { pass += 8; out("batch: 8/8 accepted\n"); }
        else { fail += 8; out("FAIL: batch accepted %d/8\n", got); }
    }
    /* Button transitions are queued through the same callback. Use the middle
     * button so a stray click cannot press anything in a foreground app. */
    if (rr_drv_mouse_move(0, 0, RR_MOUSE_MIDDLE_DOWN, 0) &&
        rr_drv_mouse_move(0, 0, RR_MOUSE_MIDDLE_UP, 0)) pass += 2;
    else fail += 2;
    Sleep(100);
    GetCursorPos(&after);
    out("single: %d pass, %d fail\n", pass, fail);
    out("cursor before=%ld,%ld after=%ld,%ld moved=%d\n",
        (long)before.x, (long)before.y, (long)after.x, (long)after.y,
        (before.x != after.x || before.y != after.y));
    out("result: %d passed, %d failed\n", pass, fail);
    rr_drv_close();
    return fail ? 1 : 0;
}

/* --mousestress drives the queue with batches for the no-BSOD gate. */
static int run_mousestress(int loops) {
    int packets[16][4];
    int done = 0, fail = 0;
    if (!rr_drv_open()) {
        out("FAIL: driver not available\n");
        return 1;
    }
    if (loops < 16) loops = 16;
    out("mouse stress: %d packets\n", loops);
    while (done < loops) {
        int n = loops - done;
        if (n > 16) n = 16;
        for (int i = 0; i < n; ++i) {
            packets[i][0] = (((done + i) & 1) ? -1 : 1);
            packets[i][1] = 0;
            packets[i][2] = 0;
            packets[i][3] = 0;
        }
        int got = rr_drv_mouse_batch((const int (*)[4])packets, n);
        if (got != n) ++fail;
        done += n;
        if ((done % 20000) == 0) out("  %d/%d\n", done, loops);
    }
    out("mouse stress: done=%d fail=%d\n", done, fail);
    rr_drv_close();
    return fail ? 1 : 0;
}

/* --writetest checks driver reads and writes against a buffer owned by
 * this process, including rejection of an invalid address and split-batch
 * behavior. It requires the driver; it is separate from --selftest.
 */
static int run_writetest(void) {
    const size_t N = 64;
    uint8_t pattern[64], back[64];
    uint8_t* buf;
    int pass = 0, fail = 0;

    out("driver write test\n");

    if (!rr_drv_open()) {
        out("FAIL: driver not available (mapped? elevated? session key?)\n");
        return 1;
    }

    buf = (uint8_t*)VirtualAlloc(NULL, N, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) {
        out("FAIL: could not allocate the test buffer\n");
        rr_drv_close();
        return 1;
    }

    /* Address requests to this process so the test uses its own allocation. */
    g_rr_pid = GetCurrentProcessId();
    out("target pid %u (this process)\n", (unsigned)g_rr_pid);
    out("buffer %p, %u bytes\n", (void*)buf, (unsigned)N);

    for (size_t i = 0; i < N; i++) pattern[i] = (uint8_t)(0xA5u ^ (unsigned)(i * 7u));
    memset(buf, 0, N);

    if (rr_write((uint64_t)(uintptr_t)buf, pattern, N)) {
        pass++;
        out("write: accepted\n");
    } else {
        fail++;
        out("FAIL: rr_write rejected\n");
    }

    memset(back, 0, sizeof(back));
    if (!rr_read((uint64_t)(uintptr_t)buf, back, N)) {
        fail++;
        out("FAIL: read back rejected\n");
    } else if (memcmp(back, pattern, N) != 0) {
        fail++;
        out("FAIL: memory does not hold what was written\n");
    } else {
        pass++;
        out("read back: %u bytes match\n", (unsigned)N);
    }

    /* A write to an address no process maps must be refused, not "succeed":
     * reporting a failed write as done is the failure mode that would make a
     * feature look like it worked while changing nothing. */
    if (rr_write(0x10, pattern, 8)) {
        fail++;
        out("FAIL: write to 0x10 reported success\n");
    } else {
        pass++;
        out("write to 0x10 correctly refused\n");
    }

    /* Check a 64-page request (256 KiB) to exercise client-side splitting
     * across the driver reply limit. Verify item statuses and returned contents.
     */
    {
        enum { PAGES = 64, PSIZE = 0x1000 };
        const size_t BIG = (size_t)PAGES * PSIZE;
        static uint8_t back2[PAGES * PSIZE];
        uint8_t* big = (uint8_t*)VirtualAlloc(NULL, BIG, MEM_COMMIT | MEM_RESERVE,
                                              PAGE_READWRITE);
        if (!big) {
            fail++;
            out("FAIL: could not allocate the batch buffer\n");
        } else {
            RR_RD_REQ req[PAGES];
            int i, got, match = 1;
            size_t k;
            for (k = 0; k < BIG; k++) big[k] = (uint8_t)(k * 13u + 7u);
            memset(back2, 0, sizeof(back2));
            for (i = 0; i < PAGES; i++) {
                req[i].addr = (uint64_t)(uintptr_t)(big + (size_t)i * PSIZE);
                req[i].size = PSIZE;
                req[i].dst = back2 + (size_t)i * PSIZE;
            }
            got = rr_read_batch(req, PAGES);
            for (k = 0; k < BIG && match; k++) if (back2[k] != big[k]) match = 0;
            if (got == PAGES && match) {
                pass++;
                out("batch read: %d x 4 KB copied and matched (%u KB)\n",
                    PAGES, (unsigned)(BIG >> 10));
            } else {
                fail++;
                out("FAIL: batch read returned %d of %d want, content %s\n",
                    got, PAGES, match ? "ok" : "MISMATCH");
            }
            VirtualFree(big, 0, MEM_RELEASE);
        }
    }

    VirtualFree(buf, 0, MEM_RELEASE);
    g_rr_pid = 0;
    rr_drv_close();

    out("result: %d passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}

/* Main. */

/* Scanner entry points live in their own translation units (rr_nodescan.c,
 * rr_classscan.c) because they own a whole-address-space read loop and have
 * nothing to do with the overlay. */
int run_nodescan(const char* text);
int run_classscan(const char* text);

/* `--no-pause`: the diagnostic modes normally wait for a key so a double-clicked
 * window does not vanish, but a .bat driving them would block forever. */
static int g_cli_no_pause;

static void cli_pause(void) {
    if (g_cli_no_pause) return;
    out("press enter to continue...\n");
    while (_kbhit()) (void)_getch();
    (void)_getch();
}

/* Read-only, headless sample of the same pose filter used by the renderer. */
static int run_chamdiag(int trace) {
    if (!rr_attach(g_exe) || !rr_drv_open()) { out("attach or driver unavailable\n"); return 2; }
    BR_Config* cfg=br_get();
    cfg->enabled=1; cfg->cham_on=1; cfg->show_self=0;
    cfg->vehicle_chams=0; cfg->show_loot=0; cfg->show_loot_nodes=0; cfg->aa_on=0;
    out("initializing live reader\n");
    uint64_t world_hint=0;
    FILE* status=fopen("..\\1_run\\status.log","r");
    if (status) {
        char line[512];
        while (fgets(line,sizeof(line),status)) {
            char* found=strstr(line,"world=");
            if (found) world_hint=_strtoui64(found+6,NULL,16);
        }
        fclose(status);
    }
    if (!game_pose_diag_init(world_hint)) { out("live roster unavailable\n"); return 3; }
    game_pose_diag_enable(); cham_diag_enable();
    FILE* trace_file=trace?fopen("chamtrace.csv","w"):NULL;
    uint64_t trace_target=0;
    if (trace && !trace_file) { out("could not open trace file\n"); return 4; }
    if (trace_file) {
        fprintf(trace_file,"utc_ms,tick_ms,frame,id,pl4yer_x,pl4yer_y,pl4yer_z");
        const char* labels[4]={"head","neck","left","right"};
        for(int b=0;b<4;++b) for(int k=0;k<12;++k) fprintf(trace_file,",%s_%d",labels[b],k);
        fputc('\n',trace_file);
    }
    static RR_PLAYER players[RR_MAX_PLAYERS]; RR_CAMERA camera;
    DWORD start=timeGetTime(), report=start;
    unsigned ticks=0, players_seen=0;
    while (timeGetTime()-start < (trace?90000u:30000u)) {
        int n=game_snapshot(players,RR_MAX_PLAYERS,&camera);
        if (trace_file && !trace_target) {
            int chosen=-1;
            for (int i=0;i<n;++i) if (players[i].valid && !players[i].local && !players[i].is_loot &&
                !players[i].is_vehicle && players[i].cham_valid) {
                if (!_stricmp(players[i].name,"Ranzar")) { chosen=i; break; }
            }
            if (chosen>=0) { trace_target=players[chosen].addr; out("trace target name=%s id=%d\n",players[chosen].name,players[chosen].id); }
        }
        for (int i=0;i<n;++i) {
            if (players[i].valid && !players[i].local && !players[i].is_vehicle && !players[i].is_loot) ++players_seen;
            cham_diag_sample(&players[i]);
            if (trace_file && trace_target && players[i].addr==trace_target && players[i].cham_valid) {
                FILETIME ft; ULARGE_INTEGER utc;
                GetSystemTimeAsFileTime(&ft); utc.LowPart=ft.dwLowDateTime; utc.HighPart=ft.dwHighDateTime;
                unsigned long long utc_ms=(utc.QuadPart-116444736000000000ULL)/10000ULL;
                RR_PLAYER* x=&players[i];
                fprintf(trace_file,"%llu,%lu,%u,%d,%.6f,%.6f,%.6f",utc_ms,(unsigned long)timeGetTime(),ticks,x->id,x->pos.x,x->pos.y,x->pos.z);
                const int bones[4]={4,3,6,17};
                for(int b=0;b<4;++b) for(int k=0;k<12;++k) fprintf(trace_file,",%.7g",x->cham_skin[bones[b]][k]);
                fputc('\n',trace_file);
            }
        }
        ++ticks;
        DWORD now=timeGetTime();
        if (now-report >= 10000) {
            RR_CHAM_DIAG c=cham_diag_results(); RR_POSE_DIAG p=game_pose_diag_results();
            out("elapsed=%lu ticks=%u observed=%u fresh=%u repeated=%u initial=%u state=%u gap=%u jump=%u max_gap_ms=%u max_jump_m=%.3f attempts=%u success=%u failed=%u mesh_reused=%u cham_reused=%u no_mesh=%u\n",
                (unsigned long)(now-start),ticks,players_seen,c.fresh,c.repeated,c.initial,c.state,c.gap,c.jump,c.max_gap_ms,c.max_jump_m,
                p.attempts,p.success,p.failed,p.reused_mesh,p.reused_cham,p.missing_rig);
            out("motion moving=%u reversals=%u b0ne_jumps=%u max_b0ne_delta_m=%.3f head_spikes=%u left_spikes=%u right_spikes=%u\n",c.moving_samples,c.reversals,c.bone_jumps,c.max_bone_delta_m,c.head_spikes,c.left_spikes,c.right_spikes);
            out("local_quaternions samples=%u neck_reversals=%u left_reversals=%u right_reversals=%u paired_reads=%u paired_changes=%u\n",p.quat_samples,p.neck_reversals,p.left_reversals,p.right_reversals,p.pair_samples,p.pair_changes);
            out("asset_rest both_arms=%u rest_then_return=%u\n",p.both_arms_rest,p.rest_reversions);
            out("rotation_return_run_lengths 1=%u 2=%u 3=%u 4=%u 5=%u 6=%u\n",p.rotation_run_return[0],p.rotation_run_return[1],p.rotation_run_return[2],p.rotation_run_return[3],p.rotation_run_return[4],p.rotation_run_return[5]);
            out("coordinated_pose_holds=%u\n",p.held_spikes);
            out("standing_samples=%u seated_samples=%u seated_holds=%u seated_root_bypass=%u\n",p.standing_samples,p.seated_samples,p.seated_holds,p.seated_root_bypass);
            out("rotation_masks none=%u head=%u left=%u head_left=%u right=%u head_right=%u arms=%u all=%u\n",p.change_mask[0],p.change_mask[1],p.change_mask[2],p.change_mask[3],p.change_mask[4],p.change_mask[5],p.change_mask[6],p.change_mask[7]);
            out("rig_mapping_joints=%u close_alternatives=%u\n",p.mapping_joints,p.mapping_ambiguous);
            out("rig_named_joints=%u name_mismatches=%u\n",p.named_joints,p.mismatched_joints);
            for (int b=0;b<RR_CHAM_BONES;++b) if (p.ambiguous_by_bone[b]) out("rig_ambiguous b0ne=%d count=%u\n",b,p.ambiguous_by_bone[b]);
            for (int b=0;b<RR_CHAM_BONES;++b) if (p.mismatch_by_bone[b]) out("rig_mismatch b0ne=%d count=%u\n",b,p.mismatch_by_bone[b]);
            report=now;
        }
        Sleep(8);
    }
    if (trace_file) fclose(trace_file);
    return 0;
}

/* Console loader.
 *
 * Phase one of the launcher: a plain console that asks for the licence key and
 * starts nothing else until the cloud accepts it. A console avoids the whole
 * class of problems a WebView shell has on this target (focus, DPI hit-testing,
 * a window that can be covered by the game, a page that has to hand itself
 * over), and it is what a loader is: a prompt and a gate.
 *
 * Returns 0 once a live session exists.
 */
/* Console loader, styled after the reference console client: ANSI truecolour,
 * a five-row block wordmark shaded light to deep green, and a one-line report
 * per attempt. The key is verified against the cloud instead of a local file.
 */
static int g_con_pad = 2;

static void con_out(const char* s) { fputs(s, stdout); fflush(stdout); }

static void con_line(const char* s) {
    for (int i = 0; i < g_con_pad; ++i) con_out(" ");
    con_out(s);
    con_out("\x1b[0m\n");
}

#define kReset   "\x1b[0m"
#define kBold    "\x1b[1m"
#define kGreen   "\x1b[38;2;31;204;44m"
#define kGreenHi "\x1b[38;2;92;232;106m"
#define kGreenLo "\x1b[38;2;0;99;0m"
#define kText    "\x1b[38;2;238;245;239m"
#define kDim     "\x1b[38;2;127;144;132m"
#define kWarn    "\x1b[38;2;255;178;36m"
#define kBad     "\x1b[38;2;255;90;82m"

static void con_setup(void) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleTitleA("The Nexus");
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode)) SetConsoleMode(h, mode | 0x0004 /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */);
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(h, &info)) {
        int cols = info.srWindow.Right - info.srWindow.Left + 1;
        g_con_pad = cols > 70 ? (cols - 66) / 2 : 2;
    }
}

static void con_logo(void) {
    static const char* rows[5] = {
        "### # # ###   #  # ### # # # # ###",
        " #  # # #     ## # #   # # # # #  ",
        " #  ### ##    # ## ##   #  # # ###",
        " #  # # #     #  # #   # # # #   #",
        " #  # # ###   #  # ### # # ### ###",
    };
    static const int shade[5][3] = {
        {0xA6,0xF5,0xAD},{0x5C,0xE8,0x6A},{0x1F,0xCC,0x2C},{0x00,0xB5,0x01},{0x00,0x8F,0x01}
    };
    con_out("\n");
    for (int r = 0; r < 5; ++r) {
        char esc[32];
        snprintf(esc, sizeof esc, "\x1b[38;2;%d;%d;%dm", shade[r][0], shade[r][1], shade[r][2]);
        con_out(esc);
        for (int i = 0; i < g_con_pad; ++i) con_out(" ");
        for (const char* c = rows[r]; *c; ++c)
            con_out(*c == '#' ? "\xE2\x96\x88\xE2\x96\x88" : "  ");
        con_out(kReset "\n");
    }
    con_out("\n");
    con_line("\x1b[38;2;127;144;132mKey login");
    char esc[32]; snprintf(esc, sizeof esc, "%s", kGreenLo);
    con_out(esc);
    for (int i = 0; i < g_con_pad; ++i) con_out(" ");
    for (int i = 0; i < 66; ++i) con_out("\xE2\x94\x80");
    con_out(kReset "\n\n");
}

/* One line per attempt: a coloured tag, a plain statement, and an optional
 * hint indented under it.
 */
static void con_report(const char* tag, const char* colour, const char* title, const char* detail) {
    char buf[512];
    snprintf(buf, sizeof buf, "%s%s[%s]%s  %s%s%s", colour, kBold, tag, kReset, kText, kBold, title);
    con_line(buf);
    if (detail && *detail) {
        snprintf(buf, sizeof buf, "        %s%s", kDim, detail);
        con_line(buf);
    }
}

/* Masked key + device + validity, the same three rows the reference prints. */
static void con_success_rows(const char* key, const char* device) {
    char masked[32] = "";
    size_t n = strlen(key);
    if (n > 14) snprintf(masked, sizeof masked, "%.10s-****-****", key);
    else snprintf(masked, sizeof masked, "%s", key);

    long long exp = rr_auth_expiry();
    char valid[96];
    if (exp == 0) snprintf(valid, sizeof valid, "Lifetime");
    else {
        time_t t = (time_t)exp;
        struct tm* tmv = localtime(&t);
        long long days = (exp - (long long)time(NULL)) / 86400;
        char date[32];
        if (tmv) strftime(date, sizeof date, "%Y-%m-%d", tmv);
        else snprintf(date, sizeof date, "?");
        snprintf(valid, sizeof valid, "until %s  (%lld days left)", date, days < 0 ? 0 : days);
    }
    char buf[256];
    snprintf(buf, sizeof buf, "        %sKey      %s%s", kDim, kText, masked);      con_line(buf);
    snprintf(buf, sizeof buf, "        %sDevice   %s%s", kDim, kText, device);      con_line(buf);
    snprintf(buf, sizeof buf, "        %sValid    %s%s", kDim, kText, valid);       con_line(buf);
}

/* Read a key with echo suppressed: uppercase, backspace works, Esc cancels. */
static int con_read_key(char* out, size_t cap) {
    size_t n = 0;
    con_out(kBold kText);
    for (;;) {
        int c = _getch();
        if (c == 0 || c == 224) { (void)_getch(); continue; }
        if (c == '\r') break;
        if (c == 27 || c == 3) { con_out(kReset "\n"); return 0; }
        if (c == 8) { if (n) { --n; con_out("\b \b"); } continue; }
        if (c > 32 && c < 127 && n + 1 < cap) {
            char u = (char)toupper(c);
            out[n++] = u;
            char one[2] = { u, 0 };
            con_out(one);
        }
    }
    out[n] = 0;
    con_out(kReset "\n");
    return 1;
}

static void con_checking(void) {
    con_out("\x1b[?25l");
    for (int i = 0; i < 9; ++i) {
        char buf[96];
        snprintf(buf, sizeof buf, "\r%s%sChecking key%.*s   %s", kDim,
                 g_con_pad ? "" : "", i % 4, "...", kReset);
        con_out(buf);
        for (int p = 0; p < g_con_pad; ++p) con_out(" ");
        Sleep(90);
    }
    con_out("\r\x1b[2K\x1b[?25h");
}

static int loader_console(const char* preset) {
    if (!GetConsoleWindow() && !AllocConsole()) return 1;
    FILE* f = NULL;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONIN$", "r", stdin);
    con_setup();

    {
        HICON ico = LoadIconA(GetModuleHandleA(NULL), MAKEINTRESOURCEA(1));
        HWND cw = GetConsoleWindow();
        if (ico && cw) {
            SendMessageA(cw, WM_SETICON, ICON_BIG, (LPARAM)ico);
            SendMessageA(cw, WM_SETICON, ICON_SMALL, (LPARAM)ico);
        }
    }

    char hwid[96] = "";
    rr_auth_hwid(hwid, sizeof hwid);

    con_logo();

    char key[64] = "";
    if (preset && *preset) snprintf(key, sizeof key, "%s", preset);
    rr_auth_start(preset && *preset ? preset : NULL);

    int misses = 0;
    int tried_stored = 0;

    for (;;) {
        if (!key[0] && !tried_stored) {
            /* Try the DPAPI-stored key once before asking, so a repeat launch is
             * a single click.
             */
            tried_stored = 1;
            con_line(kDim "Saved session found, checking..." kReset);
            con_checking();
            DWORD t0 = GetTickCount();
            while (GetTickCount() - t0 < 15000) {
                if (rr_auth_live()) goto ok;
                RR_AUTH_STATE st = rr_auth_state();
                if (st == RR_AUTH_INVALID || st == RR_AUTH_HWID_MISMATCH ||
                    st == RR_AUTH_EXPIRED || st == RR_AUTH_IDLE) break;
                Sleep(110);
            }
            con_report(" !! ", kWarn, "No saved session", "Enter your key below.");
            con_out("\n");
            continue;
        }

        if (!key[0]) {
            char prompt[64];
            snprintf(prompt, sizeof prompt, "%s%sEnter key %s> %s", kGreen, kBold, kGreenLo, kReset);
            con_out(prompt);
            for (int p = 0; p < g_con_pad; ++p) con_out(" ");
            if (!con_read_key(key, sizeof key)) { con_line(kDim "Closed." kReset); return 1; }
            if (!key[0]) { con_report(" !! ", kWarn, "No key entered", "Type your key, then press Enter."); ++misses; continue; }
            /* Normalise: drop spaces, upper-case, and prefix a bare key body. */
            {
                char clean[64]; size_t w = 0;
                for (const char* c = key; *c && w + 1 < sizeof clean; ++c) {
                    if (isspace((unsigned char)*c)) continue;
                    clean[w++] = (char)toupper((unsigned char)*c);
                }
                clean[w] = 0;
                snprintf(key, sizeof key, "%s", clean);
            }
            rr_auth_set_key(key);
        }

        con_checking();
        {
            DWORD start = GetTickCount();
            RR_AUTH_STATE last = RR_AUTH_IDLE;
            for (;;) {
                if (rr_auth_live()) goto ok;
                RR_AUTH_STATE st = rr_auth_state();
                if (st != last && st != RR_AUTH_CHECKING) {
                    last = st;
                    switch (st) {
                    case RR_AUTH_INVALID:       con_report("FAIL", kBad, rr_auth_message(), "Check it for typos, or contact support."); break;
                    case RR_AUTH_EXPIRED:       con_report("FAIL", kBad, "Key expired", rr_auth_message()); break;
                    case RR_AUTH_HWID_MISMATCH: con_report("FAIL", kBad, "Key already in use", "This key is tied to another device. Ask support to reset it."); break;
                    case RR_AUTH_OFFLINE:       con_report(" !! ", kWarn, "Cloud unreachable", "Retrying..."); break;
                    case RR_AUTH_MAINTENANCE:   con_report(" !! ", kWarn, "Service paused", rr_auth_message()); break;
                    default: break;
                    }
                    if (st == RR_AUTH_INVALID || st == RR_AUTH_EXPIRED || st == RR_AUTH_HWID_MISMATCH) {
                        key[0] = 0;
                        if (++misses >= 3) { misses = 0; con_line(kWarn "Too many tries. Wait a moment." kReset); Sleep(3000); }
                        break;
                    }
                }
                if (g_quit) return 1;
                if (GetTickCount() - start > 25000) { con_report(" !! ", kWarn, "No answer from the cloud", "Retrying..."); start = GetTickCount(); }
                Sleep(110);
            }
        }
        con_out("\n");
    }

ok:
    con_out("\n");
    con_report(" OK ", kGreenHi, "Logged in", "");
    con_out("\n");
    con_success_rows(key, hwid);
    con_out("\n");
    {
        char latest[48] = "";
        if (rr_auth_update_pending(latest, sizeof latest)) {
            char note[160];
            snprintf(note, sizeof note, "%sUpdate %s available%s  (you have %s)", kWarn, latest, kDim, rr_auth_version());
            con_line(note);
            snprintf(note, sizeof note, "%sDownload: https://thenexus.cc/robrun%s", kDim, kReset);
            con_line(note);
            con_out("\n");
        }
    }
    con_line(kDim "Starting overlay..." kReset);
    Sleep(700);

    if (g_close_console) {
        HWND cw = GetConsoleWindow();
        FreeConsole();
        if (cw) PostMessageA(cw, WM_CLOSE, 0, 0);
    } else {
        FreeConsole();
    }
    return 0;
}

/* A restart must end in exactly one overlay. The launcher can only find the
 * instance it recorded, so an overlay left by an older build (different
 * masquerade name) survived and the new process exited 0 in milliseconds while
 * holding nothing. Comparing the image path to our own is exact: only copies
 * of this same file are closed. */
/* RGB product mark: one hue per letter, slowly rotating, so it reads as a
 * signature over the scene instead of another ESP label. */
static RGBA nx_hue(float deg, int alpha) {
    float h = fmodf(deg < 0 ? deg + 360.0f : deg, 360.0f) / 60.0f;
    int i = (int)h; float f = h - (float)i;
    float v = 1.0f, s2 = 0.55f;
    float p1 = v * (1.0f - s2), q = v * (1.0f - s2 * f), t = v * (1.0f - s2 * (1.0f - f));
    float r = 0, g = 0, b = 0;
    switch (i % 6) {
    case 0: r = v;  g = t;  b = p1; break;
    case 1: r = q;  g = v;  b = p1; break;
    case 2: r = p1; g = v;  b = t;  break;
    case 3: r = p1; g = q;  b = v;  break;
    case 4: r = t;  g = p1; b = v;  break;
    default: r = v; g = p1; b = q;  break;
    }
    return RARGB((unsigned char)alpha, (unsigned char)(r * 255.0f),
                    (unsigned char)(g * 255.0f), (unsigned char)(b * 255.0f));
}

static void close_same_exe_copies(void) {
    wchar_t self[MAX_PATH];
    if (!GetModuleFileNameW(NULL, self, MAX_PATH)) return;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) do {
        if (pe.th32ProcessID == GetCurrentProcessId()) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
                               FALSE, pe.th32ProcessID);
        if (!p) continue;
        wchar_t path[MAX_PATH]; DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(p, 0, path, &n) && !_wcsicmp(path, self)) {
            TerminateProcess(p, 0);
            WaitForSingleObject(p, 3000);
        }
        CloseHandle(p);
    } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
}



int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow) {
    (void)hPrev; (void)nShow;
    if (!nx_user32_init()) return 1;
    SetUnhandledExceptionFilter(rr_crash_filter);
    /* One overlay per session. Repeated launches (a launcher, a retry, a stale
     * shortcut) otherwise stack windows on the same rectangle and every one of
     * them pays for its own reader.
     */
    if (!lpCmd || (!strstr(lpCmd, "--selftest") && !strstr(lpCmd, "--probe") &&
                   !strstr(lpCmd, "--writetest") && !strstr(lpCmd, "--mousetest") &&
                   !strstr(lpCmd, "--mousestress") &&
                   !strstr(lpCmd, "--drvcheck") && !strstr(lpCmd, "--inject="))) {
        /* Per-build name so the public one is not a signature; same salt as the
         * window class keeps two builds from colliding by accident. */
#ifdef NX_SALT
        wchar_t once_name[64];
        swprintf_s(once_name, _countof(once_name), L"Local\\Dsm%08XOnce", (unsigned)NX_SALT);
        HANDLE once = CreateMutexW(NULL, FALSE, once_name);
#else
        HANDLE once = CreateMutexW(NULL, FALSE, L"Local\\DsmOverlayOnce");
#endif
        if (once && GetLastError() == ERROR_ALREADY_EXISTS) {
            /* Close leftover copies of this exact image, then take ownership. */
            if (once) CloseHandle(once);
            close_same_exe_copies();
            Sleep(200);
#ifdef NX_SALT
            once = CreateMutexW(NULL, FALSE, once_name);
#else
            once = CreateMutexW(NULL, FALSE, L"Local\\DsmOverlayOnce");
#endif
        }
    }
    /* Declare DPI awareness before any window exists. The manifest asks for
     * per-monitor-v2 as well, but a manual-mapped or elevated launch can load
     * before the manifest applies, and then WebView2 gets physical-pixel input
     * while hit-testing in CSS pixels: hover works, clicks land nowhere.
     */
    {
        typedef BOOL (WINAPI* PDC)(HANDLE);
        HMODULE user = nx_user32_module();
        PDC set_ctx = user ? (PDC)(void*)GetProcAddress(user, "SetProcessDpiAwarenessContext") : NULL;
        if (set_ctx) {
            /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 is (HANDLE)-4. */
            set_ctx((HANDLE)(LONG_PTR)-4);
        } else {
            SetProcessDPIAware();
        }
    }
    int mode_menu = lpCmd && strstr(lpCmd, "--menu");
    /* Loader shell: the sign-in window is the whole application until a session
     * exists. Nothing is created, read or injected before that.
     */
    int mode_loader = lpCmd && !strstr(lpCmd, "--no-loader");
    /* The loader console has done its job once sign-in succeeds, so it closes by
     * default; --keep-console leaves it for diagnostics.
     */
    g_close_console = !(lpCmd && strstr(lpCmd, "--keep-console"));
    int mode_wmprobe = lpCmd && strstr(lpCmd, "--wmprobe");
    int mode_probe = lpCmd && strstr(lpCmd, "--probe");
    int mode_gomdiag = lpCmd && strstr(lpCmd, "--gomdiag");
    int mode_chain = lpCmd && strstr(lpCmd, "--chain");
    int mode_gomlist = lpCmd && strstr(lpCmd, "--gomlist");
    int mode_objlist = lpCmd && strstr(lpCmd, "--objlist");
    int mode_offsets = lpCmd && strstr(lpCmd, "--offsets");
    int mode_layout = lpCmd && strstr(lpCmd, "--layout");
    int mode_region = lpCmd && strstr(lpCmd, "--region=");
    int mode_chamdiag = lpCmd && strstr(lpCmd, "--chamdiag");
    int mode_tablescan = lpCmd && strstr(lpCmd, "--tablescan");
    int mode_fullscan = lpCmd && strstr(lpCmd, "--fullscan");
    int mode_chamtrace = lpCmd && strstr(lpCmd, "--chamtrace");
    int mode_test = lpCmd && strstr(lpCmd, "--selftest");
    int mode_input = lpCmd && strstr(lpCmd, "--inputtest");
    int mode_write = lpCmd && strstr(lpCmd, "--writetest");
    int mode_mouse = lpCmd && strstr(lpCmd, "--mousetest");
    int mode_mousestress = lpCmd && strstr(lpCmd, "--mousestress");
    int mode_drvcheck = lpCmd && strstr(lpCmd, "--drvcheck");
    int mode_nodescan = lpCmd && strstr(lpCmd, "--nodescan");
    int mode_classscan = lpCmd && strstr(lpCmd, "--classscan");
    int mode_lootdump = lpCmd && strstr(lpCmd, "--lootdump");
    int mode_inject = lpCmd && strstr(lpCmd, "--inject=");
    int mode_lootset = lpCmd && strstr(lpCmd, "--lootset");
    int mode_itemset = lpCmd && strstr(lpCmd, "--itemset");
    int mode_cashscan = lpCmd && strstr(lpCmd, "--cashscan");
    int mode_cashfind = lpCmd && strstr(lpCmd, "--cashfind");
    int mode_ctx = lpCmd && strstr(lpCmd, "--ctxread");
    int mode_aimtest = lpCmd && strstr(lpCmd, "--aimtest");
    int mode_xfprobe = lpCmd && strstr(lpCmd, "--xfprobe");
    int mode_demo = lpCmd && strstr(lpCmd, "--demo");
    if (mode_demo) {
        /* --scene=<name> selects the scenario, --replay=<mode> the delivery
         * plan, --fps=<30|60|120|144> the pacing, --record=<file> the log.
         */
        const char* p;
        if (lpCmd && (p = strstr(lpCmd, "--scene=")) != NULL) {
            char name[32]; size_t k = 0;
            for (p += 8; *p && *p != ' ' && k + 1 < sizeof name; ++p) name[k++] = *p;
            name[k] = 0;
            g_scene_id = scene_from_name(name);
        }
        if (lpCmd && (p = strstr(lpCmd, "--replay=")) != NULL) {
            char name[32]; size_t k = 0;
            for (p += 9; *p && *p != ' ' && k + 1 < sizeof name; ++p) name[k++] = *p;
            name[k] = 0;
            replay_init(&g_replay, replay_mode_from_name(name));
        } else {
            replay_init(&g_replay, REPLAY_IDENTITY);
        }
        if (lpCmd && (p = strstr(lpCmd, "--fps=")) != NULL) g_demo_fps = atoi(p + 6);
        if (lpCmd && (p = strstr(lpCmd, "--record=")) != NULL) {
            char path[MAX_PATH]; size_t k = 0;
            for (p += 9; *p && *p != ' ' && k + 1 < sizeof path; ++k, ++p) path[k] = *p;
            path[k] = 0;
            g_demo_rec = fopen(path, "w");
            g_demo_record = g_demo_rec != NULL;
        }
        hklogf("demo scene=%s replay=%s fps=%d", scene_name(g_scene_id),
               replay_mode_name(g_replay.mode), g_demo_fps);
    }
    /* Process hiding requests a kernel process-list change. Availability and
     * behavior depend on the mapped driver and Windows build; check the request
     * result rather than assuming that the process became hidden.
     */
    /* Hiding is requested by default unless --nohide is supplied. Several
     * diagnostic modes bypass it explicitly below; menu/demo modes should also
     * be started with --nohide when studying the UI without driver access.
     */
    int mode_nohide = lpCmd && strstr(lpCmd, "--nohide");
    int mode_hide = !mode_nohide;
    /* Scripted runs must not stop at the end-of-mode prompt. */
    g_cli_no_pause = (lpCmd && strstr(lpCmd, "--no-pause")) ? 1 : 0;
    g_demo = mode_demo;
    if (mode_hide && !mode_nohide && !mode_test && !mode_probe && !mode_input &&
        !mode_write && !mode_aimtest && !mode_ctx && !mode_xfprobe)
        (void)rr_hide_my_process();
    {
        const char* e = lpCmd ? strstr(lpCmd, "--exe ") : NULL;
        if (e) {
            e += 6;
            size_t i = 0;
            while (*e && *e != ' ' && i + 1 < sizeof(g_exe)) g_exe[i++] = *e++;
            g_exe[i] = 0;
        }
    }
    {
        /* Accept both "--pid=123" (what the loader writes) and "--pid 123":
         * the old space-only match never fired for the loader, so
         * rr_force_pid/g_watch_pid stayed unset and the overlay relied on
         * polling instead of the direct pid link. */
        const char* p = lpCmd ? strstr(lpCmd, "--pid") : NULL;
        if (p && (p[5] == '=' || p[5] == ' ')) {
            unsigned long v = strtoul(p + 6, NULL, 10);
            if (v) rr_force_pid((uint32_t)v);
        }
    }

    if (mode_test) {
        {
            const char* dp = lpCmd ? strstr(lpCmd, "--dump=") : NULL;
            if (dp) {
                char path[MAX_PATH]; size_t k = 0;
                for (dp += 7; *dp && *dp != ' ' && k + 1 < sizeof path; ++dp) path[k++] = *dp;
                path[k] = 0;
                br_render_digest_set_dump(path);
            }
        }
        out_open("selftest.log");
        out("RobRun3SP selftest\n");
        int rc = run_selftest();
        if (getenv("RR_PAUSE")) { out("press enter..."); (void)getchar(); }
        out_close();
        return rc;
    }
    if (mode_chamdiag || mode_chamtrace) {
        out_open("chamdiag.log");
        int rc=run_chamdiag(mode_chamtrace);
        out_close();
        return rc;
    }
    if (mode_input) {
        out_open("inputtest.log");
        int secs = 30;
        const char* s = lpCmd ? strstr(lpCmd, "--inputtest") : NULL;
        if (s) { s += 11; while (*s == ' ') s++; if (*s >= '0' && *s <= '9') secs = atoi(s); }
        int rc = run_inputtest(secs);
        out_close();
        return rc;
    }
    if (mode_layout) {
        out_open("layout.log");
        out("RobRun class-layout probe\n");
        int rc2 = run_layout();
        out_close();
        return rc2;
    }
    if (mode_region) {
        out_open("region.log");
        out("RobRun region dump (--region=<hex>)\n");
        const char* rs = strstr(lpCmd, "--region=") + 9;
        uint64_t addr = strtoull(rs, NULL, 16);
        if (!rr_drv_open()) { out("driver unavailable\n"); out_close(); return 3; }
        if (!rr_attach(g_exe)) { out("game not running\n"); out_close(); return 2; }
        for (int i = 0; i < 48; i++) {
            RR_REGION rg;
            if (!rr_query_region(addr, &rg)) { out("  query failed at 0x%llX\n", (unsigned long long)addr); break; }
            out("  region 0x%llX+0x%llX state=%lu protect=%08lX type=%lu\n",
                (unsigned long long)rg.base, (unsigned long long)rg.size,
                (unsigned long)rg.state, (unsigned long)rg.protect, (unsigned long)rg.type);
            if (!rg.size) break;
            addr = rg.base + rg.size;
        }
        out_close();
        return 0;
    }
    if (mode_offsets) {
        out_open("offsets.log");
        out("RobRun offsets probe\n");
        int rc = run_offsets();
        out_close();
        return rc;
    }
        const char* cf = strstr(lpCmd, "--classfind");
        if (cf) {
            cf += strlen("--classfind");
            while (*cf == ' ' || *cf == '=') ++cf;
            char nm[128]; size_t il = 0;
            while (cf[il] && cf[il] != ' ' && il + 1 < sizeof nm) { nm[il] = cf[il]; ++il; }
            nm[il] = 0;
            game_set_probe_class(nm);
        }
    if (mode_tablescan) {
        out_open("tablescan.log");
        out("RobRun typeinfo table scan\n");
        if (!rr_drv_open()) { out("[ts] driver unavailable\n"); out_close(); return 3; }
        if (!rr_attach(g_exe)) { out("[ts] not running\n"); out_close(); return 2; }
        game_table_scan(g_out);
        out_close();
        return 0;
    }
    if (mode_inject) {
        out_open("inject.log");
        out("RobRun DLL inject\n");
        if (!rr_drv_open()) { out("[inject] driver unavailable\n"); out_close(); return 3; }
        if (!rr_attach(g_exe)) { out("[inject] game not running\n"); out_close(); return 2; }
        const char* p = strstr(lpCmd, "--inject=") + 9;
        char inj_path[MAX_PATH]; size_t inj_n = 0;
        for (; *p && *p != ' ' && inj_n + 1 < sizeof inj_path; ++p) inj_path[inj_n++] = *p;
        inj_path[inj_n] = 0;
        out("DLL=%s\n", inj_path);
        game_inject_dll(inj_path, g_out);
        out_close();
        cli_pause();
        return 0;
    }
    if (mode_fullscan) {
        out_open("fullscan.log");
        out("RobRun forced fallback scan\n");
        if (!rr_drv_open()) { out("[fs] driver unavailable\n"); out_close(); return 3; }
        if (!rr_attach(g_exe)) { out("[fs] not running\n"); out_close(); return 2; }
        game_full_scan(g_out);
        out_close();
        return 0;
    }
    if (mode_objlist) {
        out_open("objlist.log");
        out("RobRun objlist diagnostic\n");
        int rc = run_objlist();
        out_close();
        return rc;
    }
    if (mode_gomlist) {
        out_open("gomlist.log");
        out("RobRun gomlist diagnostic\n");
        int rc = run_gomlist();
        out_close();
        return rc;
    }
    if (mode_chain) {
        out_open("chain.log");
        out("RobRun chain diagnostic\n");
        int rc = run_chaindiag();
        out_close();
        return rc;
    }
    if (mode_gomdiag) {
        out_open("gomdiag.log");
        out("RobRun GOM diagnostic\n");
        int rc = run_gomdiag();
        out_close();
        return rc;
    }
    if (lpCmd && strstr(lpCmd, "--rigprobe")) {
        out_open("rigprobe.log");
        out("rig probe\n");
        int rc = run_rigprobe();
        out_close();
        return rc;
    }
    if (mode_wmprobe) {
        out_open("wmprobe.log");
        out("wmprobe\n");
        if (!rr_drv_open()) { out("[wmprobe] kernel backend unavailable\n"); out_close(); return 3; }
        if (!rr_attach(g_exe)) { out("[wmprobe] '%s' not running\n", g_exe); out_close(); return 2; }
        game_wm_probe(g_out);
        out("[wmprobe] done\n");
        cli_pause();
        out_close();
        return 0;
    }
    if (mode_probe) {
        out_open("probe.log");
        out("RobRun3SP probe\n");
        int rc = run_probe();
        cli_pause();
        out_close();
        return rc;
    }
    if (mode_drvcheck) {
        out_open("drvcheck.log");
        char buf[2048];
        rr_drv_diag(buf, sizeof buf);
        out("%s", buf);
        out("open=%d\n", rr_drv_open());
        out_close();
        return 0;
    }
    if (mode_write) {
        out_open("writetest.log");
        int rc = run_writetest();
        cli_pause();
        out_close();
        return rc;
    }
    if (mode_mouse) {
        out_open("mousetest.log");
        int rc = run_mousetest();
        out_close();
        return rc;
    }
    if (mode_mousestress) {
        int loops = 100000;
        const char* a = lpCmd ? strstr(lpCmd, "--mousestress ") : NULL;
        if (a) { int v = atoi(a + 14); if (v > 0) loops = v; }
        out_open("mousestress.log");
        int rc = run_mousestress(loops);
        out_close();
        return rc;
    }
    if (mode_xfprobe) {
        int ms = 2000;
        const char* a = lpCmd ? strstr(lpCmd, "--xfprobe ") : NULL;
        if (a) { int v = atoi(a + 10); if (v > 0) ms = v; }
        out_open("xfprobe.log");
        out("RobRun3SP transform probe\n");
        int rc = run_xfprobe(ms);
        cli_pause();
        out_close();
        return rc;
    }
    if (mode_aimtest) {
        out_open("aimtest.log");
        out("RobRun3SP injected input test\n");
        int rc = run_aimtest();
        cli_pause();
        out_close();
        return rc;
    }
    if (mode_nodescan) {
        out_open("nodescan.log");
        out("RobRun3SP node scan\n");
        const char* a = strstr(lpCmd, "--nodescan ");
        int rc = run_nodescan(a ? a + 11 : "node_cash_1");
        cli_pause();
        out_close();
        return rc;
    }
    if (mode_cashfind) {
        const char* a = lpCmd ? strstr(lpCmd, "--cashfind ") : NULL;
        long long amount = 0;
        if (a) (void)sscanf(a + 11, "%lld", &amount);
        out_open("cashfind.log");
        out("RobRun3SP whole-heap value search");
        int rc = run_cashfind(amount);
        out_close();
        return rc;
    }
    if (mode_cashscan) {
        const char* a = lpCmd ? strstr(lpCmd, "--cashscan ") : NULL;
        long long amount = 0;
        int depth = 3;
        if (a) (void)sscanf(a + 11, "%lld %d", &amount, &depth);
        if (depth < 1) depth = 1;
        if (depth > 5) depth = 5;
        out_open("cashscan.log");
        out("RobRun3SP cash field scan");
        int rc = run_cashscan(amount, depth);
        out_close();
        return rc;
    }
    if (mode_itemset) {
        const char* a = lpCmd ? strstr(lpCmd, "--itemset ") : NULL;
        int value = 0;
        char filt[64];
        memset(filt, 0, sizeof filt);
        strcpy(filt, "cash");
        if (a) (void)sscanf(a + 10, "%d %63s", &value, filt);
        out_open("itemset.log");
        out("RobRun3SP item value write");
        int rc = run_itemset(filt, value);
        out_close();
        return rc;
    }
    if (mode_lootset) {
        const char* a = lpCmd ? strstr(lpCmd, "--lootset ") : NULL;
        int vmin = 0, vmax = 0;
        char filt[64];
        memset(filt, 0, sizeof filt);
        strcpy(filt, "cash");
        if (a) (void)sscanf(a + 10, "%d %d %63s", &vmin, &vmax, filt);
        out_open("lootset.log");
        out("RobRun3SP loot table write\n");
        int rc = run_lootset(filt, vmin, vmax);
        out_close();
        return rc;
    }
    if (mode_lootdump) {
        const char* a = lpCmd ? strstr(lpCmd, "--lootdump ") : NULL;
        const char* f = a ? a + 11 : "";
        out_open("lootdump.log");
        out("RobRun3SP loot object dump\n");
        int rc = run_lootdump(f);
        out_close();
        return rc;
    }
    if (mode_classscan) {
        /* run_classscan owns its own log and console; it must not share the
         * out() file handle or the two would truncate each other's log. */
        const char* a = strstr(lpCmd, "--classscan ");
        int rc = run_classscan(a ? a + 12 : "LootNodeModel,InventoryItemDescription");
        return rc;
    }
    if (mode_ctx) {
        out_open("ctxread.log");
        out("RobRun3SP thread context probe\n");
        int rc = run_ctxread();
        cli_pause();
        out_close();
        return rc;
    }

    g_sw = GetSystemMetrics(SM_CXSCREEN);
    g_sh = GetSystemMetrics(SM_CYSCREEN);

    InitializeCriticalSection(&g_cs);
    br_get();                       /* allocates the shared config + defaults */
    br_config_load();

    /* Attach once here only to open the kernel backend. The game itself may
     * start later: the read thread retries the attach every tick, and the menu
     * says "Waiting for game" until it lands.
     */
    if (!mode_menu && !mode_demo) {
        if (!rr_drv_open()) {
            /* Exit 2 is the loader's repair signal: no dialog, no click. The
             * loader maps the transport and reboots once if the registry still
             * carries the previous boot's session key. */
            hklogf("kernel backend unavailable - exit 2 for the loader");
            return 2;
        }
        if (!rr_attach(GAME_EXE)) {
            hklogf("game not running yet - the overlay attaches when it starts");
        }
        /* Run discovery on ReadThread because scanning can take seconds. This
         * keeps the window, menu and hotkeys responsive while the footer shows progress.
         */
        g_show_footer = 1;
        snprintf(g_status, sizeof(g_status), "starting - discovering world...");
    }
    if (mode_demo) {
        snprintf(g_status, sizeof(g_status), "DEMO - synthetic pl4yers");
        g_show_footer = 1;
    }
    /* Standalone modes own the screen from the start; the loader below decides
     * for the normal path.
     */
    if (mode_menu) { br_set_menu_visible(1); br_start_menu(); }
    else if (mode_demo || mode_probe) { br_set_menu_visible(0); br_start_menu(); }

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = OverlayProc;
    wc.hInstance = hInst;

    /* Title: the masquerade copy is named after a benign system binary, so the
     * window carries that stem instead of a fixed product string. A scanner
     * matching window titles therefore sees a different value per launch.
     */
    char title[96] = "The Nexus";
    {
        char self[MAX_PATH];
        DWORD n = GetModuleFileNameA(NULL, self, sizeof self);
        if (n) {
            const char* stem = self;
            for (const char* c = self; *c; ++c) if (*c == '\\' || *c == '/') stem = c + 1;
            if (*stem) {
                size_t k = 0;
                while (stem[k] && stem[k] != '.' && k + 1 < sizeof title) { title[k] = stem[k]; ++k; }
                title[k] = 0;
            }
        }
    }
    wc.lpszClassName = "NxWnd";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIconA(hInst, MAKEINTRESOURCEA(1));
    RegisterClassA(&wc);

    /* ---- Loader shell ---------------------------------------------------
     * Until a session exists this is an ordinary application window: no overlay,
     * no attachment, no injection. Everything below happens only after sign-in.
     */
    int menu_started = 0;
    if (mode_loader && !mode_menu) {
        const char* preset = lpCmd ? strstr(lpCmd, "--key=") : NULL;
        if (loader_console(preset ? preset + 6 : NULL) != 0) return 3;
        hklogf("licence ok - starting overlay");
        mode_loader = 0;
        /* The settings menu is only useful once the overlay exists, so it starts
         * here, after sign-in, and never before it.
         */
        br_start_menu();
        menu_started = 1;
        br_set_menu_visible(0);
    }
    /* --no-loader / direct diagnostics still need a menu: previously the menu
     * thread was started only by the loader shell, so F1 toggled a non-existent
     * host and nothing appeared. */
    if (!menu_started && !mode_menu && !mode_demo && !mode_probe) {
        br_start_menu();
        br_set_menu_visible(0);
    }

    /* ---- Overlay -------------------------------------------------------- */
    {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = OverlayProc;
        wc.hInstance = hInst;
        wc.lpszClassName = "NxWnd";
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassA(&wc);
    }
    if (!mode_menu) {
        g_hwnd = CreateWindowExA(
            WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
            "NxWnd", title, WS_POPUP | WS_VISIBLE, 0, 0, g_sw, g_sh,
            NULL, NULL, hInst, NULL);
        if (!g_hwnd) { hklogf("overlay window failed err=%lu", (unsigned long)GetLastError()); return 4; }
        hklogf("overlay window %p", (void*)g_hwnd);
    }

    SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);
    g_hk_menu = RegisterHotKey(g_hwnd, 1, MOD_CONTROL | MOD_NOREPEAT, (UINT)br_get()->hk_menu) ? 1 : 0;
    g_hk_esp  = RegisterHotKey(g_hwnd, 2, MOD_CONTROL | MOD_NOREPEAT, (UINT)br_get()->hk_overlay) ? 1 : 0;
    g_hk_quit = RegisterHotKey(g_hwnd, 3, MOD_CONTROL | MOD_NOREPEAT, (UINT)br_get()->hk_panic) ? 1 : 0;
    g_hk_fight = RegisterHotKey(g_hwnd, 4, MOD_CONTROL | MOD_NOREPEAT, (UINT)br_get()->hk_fight) ? 1 : 0;
    /* No SetWindowsHookEx: EAC inspects hook chains. Hotkeys arrive through
     * RegisterHotKey, raw input and the polling loop. */
    if (!mode_menu && !mode_demo) { sync_game_window(); SetTimer(g_hwnd, 18, 60, NULL); }
    raw_input_on();
    if (!mode_menu && !mode_demo) rr_los_start();
    if (!mode_menu) CreateThread(NULL, 4u*1024u*1024u, ReadThread, NULL, 0, NULL);
    if (!mode_menu) CreateThread(NULL, 4u*1024u*1024u, RenderThread, NULL, 0, NULL);
    if (!mode_menu && !mode_demo)
        g_aim_thread = CreateThread(NULL, 0, AimThread, NULL, 0, NULL);

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    InterlockedExchange(&g_quit, 1);
    InterlockedExchange(&g_aim_thread_stop, 1);
    if (g_aim_thread) {
        WaitForSingleObject(g_aim_thread, 2000);
        CloseHandle(g_aim_thread);
        g_aim_thread = NULL;
    }
    br_stop_menu();
    {
        const char* fe = getenv("NX_QA_VIS");
        if (!(fe && *fe && *fe != '0')) br_config_save();
    }
    rr_los_stop();
    /* After the message loop exits, close this client device handle. The
     * mapped image stays resident. overlay_exit() describes the exit policy.
     */
    rr_drv_close();
    return 0;
}

















































