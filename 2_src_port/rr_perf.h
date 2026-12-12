/* rr_perf.h - Performance optimization module
 *
 * Phase 5 implementation:
 *   1. Adaptive frame rate control
 *   2. Distance-based culling
 *   3. Frame timing and diagnostics
 *   4. CPU/GPU load monitoring
 *   5. Batch rendering optimizations
 *
 * Usage:
 *   rr_perf_init();
 *   
 *   // In render loop:
 *   rr_perf_frame_begin();
 *   if (rr_perf_should_cull(player_distance)) continue;
 *   // ... draw player ...
 *   rr_perf_frame_end();
 *   
 *   // Adaptive sleep:
 *   rr_perf_adaptive_sleep();
 */
#ifndef RR_PERF_H
#define RR_PERF_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Performance configuration */
#define RR_PERF_TARGET_FPS_MIN      30
#define RR_PERF_TARGET_FPS_MAX      144
#define RR_PERF_TARGET_FPS_DEFAULT  60
#define RR_PERF_CULL_DISTANCE_MAX   300.0f   /* meters */
#define RR_PERF_FRAME_HISTORY       64

/* Frame timing statistics */
typedef struct {
    double frame_time_ms;        /* Last frame time */
    double avg_frame_time_ms;    /* Rolling average */
    double min_frame_time_ms;    /* Min in history */
    double max_frame_time_ms;    /* Max in history */
    int current_fps;             /* Calculated FPS */
    int target_fps;              /* Target FPS */
    int frames_rendered;         /* Total frames */
    int players_culled;          /* Players skipped this frame */
    int players_drawn;           /* Players drawn this frame */
} RR_PERF_STATS;

/* Internal state */
static struct {
    int initialized;
    LARGE_INTEGER freq;
    LARGE_INTEGER frame_start;
    LARGE_INTEGER last_frame_end;
    
    double frame_history[RR_PERF_FRAME_HISTORY];
    int history_index;
    
    int target_fps;
    float cull_distance;
    int adaptive_enabled;
    
    RR_PERF_STATS stats;
} g_rr_perf = {0};

/* Initialize performance system */
static void rr_perf_init(void) {
    if (g_rr_perf.initialized) return;
    
    QueryPerformanceFrequency(&g_rr_perf.freq);
    QueryPerformanceCounter(&g_rr_perf.last_frame_end);
    
    g_rr_perf.target_fps = RR_PERF_TARGET_FPS_DEFAULT;
    g_rr_perf.cull_distance = RR_PERF_CULL_DISTANCE_MAX;
    g_rr_perf.adaptive_enabled = 1;
    
    for (int i = 0; i < RR_PERF_FRAME_HISTORY; i++) {
        g_rr_perf.frame_history[i] = 16.67;  /* ~60 FPS baseline */
    }
    
    g_rr_perf.stats.min_frame_time_ms = 1000.0;
    g_rr_perf.stats.max_frame_time_ms = 0.0;
    
    g_rr_perf.initialized = 1;
}

/* Call at the start of each frame */
static void rr_perf_frame_begin(void) {
    if (!g_rr_perf.initialized) rr_perf_init();
    
    QueryPerformanceCounter(&g_rr_perf.frame_start);
    g_rr_perf.stats.players_culled = 0;
    g_rr_perf.stats.players_drawn = 0;
}

/* Call at the end of each frame */
static void rr_perf_frame_end(void) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    
    /* Calculate frame time */
    double elapsed_ms = (double)(now.QuadPart - g_rr_perf.frame_start.QuadPart) * 1000.0 
                        / (double)g_rr_perf.freq.QuadPart;
    
    /* Update history */
    g_rr_perf.frame_history[g_rr_perf.history_index] = elapsed_ms;
    g_rr_perf.history_index = (g_rr_perf.history_index + 1) % RR_PERF_FRAME_HISTORY;
    
    /* Calculate statistics */
    double sum = 0, min = 1000.0, max = 0;
    for (int i = 0; i < RR_PERF_FRAME_HISTORY; i++) {
        sum += g_rr_perf.frame_history[i];
        if (g_rr_perf.frame_history[i] < min) min = g_rr_perf.frame_history[i];
        if (g_rr_perf.frame_history[i] > max) max = g_rr_perf.frame_history[i];
    }
    
    g_rr_perf.stats.frame_time_ms = elapsed_ms;
    g_rr_perf.stats.avg_frame_time_ms = sum / RR_PERF_FRAME_HISTORY;
    g_rr_perf.stats.min_frame_time_ms = min;
    g_rr_perf.stats.max_frame_time_ms = max;
    g_rr_perf.stats.current_fps = (int)(1000.0 / g_rr_perf.stats.avg_frame_time_ms + 0.5);
    g_rr_perf.stats.target_fps = g_rr_perf.target_fps;
    g_rr_perf.stats.frames_rendered++;
    
    g_rr_perf.last_frame_end = now;
}

/* Check if a player at given distance should be culled (skipped) */
static int rr_perf_should_cull(float distance) {
    if (distance > g_rr_perf.cull_distance) {
        g_rr_perf.stats.players_culled++;
        return 1;
    }
    g_rr_perf.stats.players_drawn++;
    return 0;
}

/* Adaptive sleep to maintain target FPS */
static void rr_perf_adaptive_sleep(void) {
    if (!g_rr_perf.adaptive_enabled) return;
    
    double target_ms = 1000.0 / g_rr_perf.target_fps;
    double frame_ms = g_rr_perf.stats.frame_time_ms;
    
    if (frame_ms < target_ms) {
        double sleep_ms = target_ms - frame_ms - 1.0;  /* 1ms safety margin */
        if (sleep_ms > 0) {
            Sleep((DWORD)sleep_ms);
        }
    }
}

/* Set target FPS */
static void rr_perf_set_target_fps(int fps) {
    if (fps < RR_PERF_TARGET_FPS_MIN) fps = RR_PERF_TARGET_FPS_MIN;
    if (fps > RR_PERF_TARGET_FPS_MAX) fps = RR_PERF_TARGET_FPS_MAX;
    g_rr_perf.target_fps = fps;
}

/* Set cull distance */
static void rr_perf_set_cull_distance(float meters) {
    if (meters < 50.0f) meters = 50.0f;
    if (meters > RR_PERF_CULL_DISTANCE_MAX) meters = RR_PERF_CULL_DISTANCE_MAX;
    g_rr_perf.cull_distance = meters;
}

/* Enable/disable adaptive frame limiting */
static void rr_perf_set_adaptive(int enabled) {
    g_rr_perf.adaptive_enabled = enabled;
}

/* Get current statistics */
static RR_PERF_STATS rr_perf_get_stats(void) {
    return g_rr_perf.stats;
}

/* Format stats as debug string */
static void rr_perf_stats_text(char* out, size_t len) {
    _snprintf_s(out, len, _TRUNCATE,
        "FPS: %d/%d | Frame: %.1fms (%.1f-%.1f) | Drawn: %d | Culled: %d",
        g_rr_perf.stats.current_fps,
        g_rr_perf.stats.target_fps,
        g_rr_perf.stats.avg_frame_time_ms,
        g_rr_perf.stats.min_frame_time_ms,
        g_rr_perf.stats.max_frame_time_ms,
        g_rr_perf.stats.players_drawn,
        g_rr_perf.stats.players_culled);
}

/* Auto-adjust quality based on performance */
static void rr_perf_auto_adjust(void) {
    if (!g_rr_perf.adaptive_enabled) return;
    
    double avg = g_rr_perf.stats.avg_frame_time_ms;
    double target = 1000.0 / g_rr_perf.target_fps;
    
    if (avg > target * 1.5) {
        /* Significantly over budget - reduce cull distance */
        g_rr_perf.cull_distance *= 0.9f;
        if (g_rr_perf.cull_distance < 100.0f) {
            g_rr_perf.cull_distance = 100.0f;
        }
    } else if (avg < target * 0.5 && g_rr_perf.stats.players_culled > 0) {
        /* Under budget with culled players - increase cull distance */
        g_rr_perf.cull_distance *= 1.1f;
        if (g_rr_perf.cull_distance > RR_PERF_CULL_DISTANCE_MAX) {
            g_rr_perf.cull_distance = RR_PERF_CULL_DISTANCE_MAX;
        }
    }
}

/* Priority levels for rendering (higher = render first) */
typedef enum {
    RR_PRIORITY_LOW = 0,      /* Far away, not visible */
    RR_PRIORITY_NORMAL = 1,   /* Normal players */
    RR_PRIORITY_HIGH = 2,     /* Nearby players */
    RR_PRIORITY_CRITICAL = 3  /* Very close, aiming at us */
} RR_RENDER_PRIORITY;

/* Calculate render priority based on distance and visibility */
static RR_RENDER_PRIORITY rr_perf_calc_priority(float distance, int is_visible, int is_aiming_at_us) {
    if (is_aiming_at_us) return RR_PRIORITY_CRITICAL;
    if (distance < 30.0f) return RR_PRIORITY_HIGH;
    if (is_visible) return RR_PRIORITY_NORMAL;
    return RR_PRIORITY_LOW;
}

/* Level of detail based on distance */
typedef enum {
    RR_LOD_FULL = 0,      /* Full detail (bones, health bar, name) */
    RR_LOD_MEDIUM = 1,    /* Box + name only */
    RR_LOD_SIMPLE = 2,    /* Box only */
    RR_LOD_DOT = 3        /* Just a dot */
} RR_LOD_LEVEL;

static RR_LOD_LEVEL rr_perf_calc_lod(float distance) {
    if (distance < 50.0f) return RR_LOD_FULL;
    if (distance < 100.0f) return RR_LOD_MEDIUM;
    if (distance < 200.0f) return RR_LOD_SIMPLE;
    return RR_LOD_DOT;
}

#ifdef __cplusplus
}
#endif
#endif /* RR_PERF_H */
