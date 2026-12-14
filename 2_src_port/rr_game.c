/* rr_game.c - Discover live ROB RUN objects and build render snapshots.
 *
 * The preferred roster comes from the active world dictionary. Bounded
 * instance scans provide a fallback when anchors cannot be resolved. A
 * background worker refreshes the roster and world caches; the sampling path
 * copies published entries under a lock, then reads transforms and rigs.
 *
 * Managed field offsets come from the generated headers. Native transforms,
 * generic wrappers and camera layouts use separately checked assumptions.
 * All cached addresses must be validated after scene or process changes.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <stdlib.h>

#include "rr_mem.h"
#include "rr_unity.h"

/* Page-granular fallback read: defined with the scan helpers far below but
 * called earlier by the region walk. Without a prototype the compiler assumes
 * `int`, which hides truncation bugs in the same unit. */
static int rr_read_soft(uint64_t addr, void* out, size_t n);
#include "rr_chain.h"
#include "menu_bridge.h"
#include "rr_game.h"
#include "rr_threads.h"
#include "rr_frame.h"
#include "rr_render.h"
#include "rr_rig_map.h"
#include "robrun_offsets.h"
#include "robrun_sdk_offsets.h"
#include "rr_cham_model.h"
#include "rr_rig_map.h"
#include "rr_spawn.h"

/* Discovery timing log, written beside the overlay. Kept small and only at
 * stage boundaries so a cold start can be timed without guessing. */
/* One handle instead of open/write/close per line: the diagnostic paths can log
 * thousands of lines a second and the open/close cost was a measurable share of
 * the read thread's CPU.
 */
static FILE* g_dlog;
static SRWLOCK g_dlog_lock = SRWLOCK_INIT;
static void dlog(const char* fmt, ...) {
    /* Runtime logging is opt-in (NX_DLOG=1). It used to be unconditional and
     * the CRT FILE* path faulted; keep it available for live probes without
     * paying for it in a normal session. */
    static int enabled = -1;
    if (enabled < 0) {
        const char* e = getenv("NX_DLOG");
        enabled = (e && *e && *e != '0') ? 1 : 0;
    }
    if (!enabled) return;
    /* Many workers log concurrently. The shared FILE* was corrupted by
     * simultaneous vfprintf/fflush and faulted inside the CRT errno path
     * (crash rva 0x823F1), killing the overlay after ~12 s. Serialize it. */
    AcquireSRWLockExclusive(&g_dlog_lock);
    if (!g_dlog) g_dlog = fopen("discovery.log", "a");
    if (g_dlog) {
        FILE* f = g_dlog;
        fprintf(f, "%lu ", (unsigned long)GetTickCount());
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fputc('\n', f);
        fflush(f);
    }
    ReleaseSRWLockExclusive(&g_dlog_lock);
}
#include "rr_pose_gate.h"
#include "rr_cham_coherence.h"
#include "rr_world_marker_select.h"
#include "rr_hiding.h"

/* These fields are read as packed XYZ triples below. A new SDK layout must
 * fail compilation rather than silently keep using a twelve-byte read. */
#if RR_OFF_POS_Y != RR_OFF_POS_X + 4 || RR_OFF_POS_Z != RR_OFF_POS_X + 8 || \
    RR_OFF_INTERACT_POS_Y != RR_OFF_INTERACT_POS_X + 4 || \
    RR_OFF_INTERACT_POS_Z != RR_OFF_INTERACT_POS_X + 8
#error Position fields are no longer contiguous; update the position reader.
#endif

#define RUNTIME_FILE "robrun_runtime.txt"

/* Generic-wrapper offsets (measured, not in the metadata):
 *   PrimitiveData<T>.value +0x18, ReferenceData<T>.value +0x18,
 *   EnumItem.Name string +0x10. */
#define RR_OFF_PRIM_VALUE 0x18
#define RR_OFF_REF_VALUE  0x18
#define RR_OFF_DESC_NAME  0x10
/* BattleCharacterEntityModel.SimulatedModel: the interpolated character model
 * the renderer draws (Game.Battle.EntityModel.BattleCharacter). */
#define RR_OFF_ENTITY_SIMULATED 0x30
#define TR_READ_LEN  (RR_OFF_CTM_ROLL + 4 - RR_OFF_CTM_X)   /* X..Roll = 24 B */
#define XF_THREADS 8
#define BATCH_MAX 64
static void xf_pool_init(void);
static int game_snapshot_impl(RR_PLAYER* out, int max, RR_CAMERA* cam);
static int native_joint_belongs(uint64_t native, uint64_t hierarchy, int index);
#define MAX_HITS 64
static uint32_t g_saved_pid = 0;
static uint64_t g_saved_world = 0;
static uint64_t g_saved_views = 0;
static uint64_t g_k_world;
static volatile LONG g_rej_class, g_rej_tr, g_rej_role, g_rej_read, g_rej_fault;
/* Set by the overlay when focus returns. The worker rebuilds the world anchor
 * and roster even when the old address still reads, so an Alt-Tab or a scene
 * change cannot leave a stale generation published. */
static volatile LONG g_rescan_req;
uint64_t g_world;   /* shared with rr_esp.c */
static uint64_t g_battle = 0;
static uint64_t g_battle_model = 0;
static uint64_t g_views_updater = 0;
static uint64_t g_game = 0;   /* Unity Game object, for Game._updaters */
static volatile LONG64 g_time_model;
static volatile LONG64 g_time_world;
static volatile LONG g_tick_period;
/* Pose accounting shared with the frame module. Defined in rr_esp.c next to the
 * publication path so both sides count into the same struct.
 */
extern FRAME_STATS g_frame_stats;
/* Number of markers corrected by tick extrapolation in the last snapshot.
 * A successful mesh pose overrides extrapolation, so zero is valid when rigs
 * provide every displayed position.
 */
static volatile LONG g_ex_count;
static int g_pose_clock_changed;
static int g_pose_diag_enabled;
static RR_POSE_DIAG g_pose_diag;
void game_pose_diag_enable(void) { memset(&g_pose_diag,0,sizeof(g_pose_diag)); g_pose_diag_enabled=1; }
RR_POSE_DIAG game_pose_diag_results(void) { return g_pose_diag; }
static uint64_t g_aim_updater = 0;
#define MAX_CANDS 16
static uint64_t g_hits[MAX_HITS];
static volatile LONG g_nhits;
static uint64_t g_cands[MAX_CANDS];
static int g_ncands;
static void collect_hits(const char* name);
static void collect_candidates(const char* name);
static void find_heap_regions(void);
static uint64_t resolve_class(const char* name);
static int class_has_field(uint64_t klass, const char* want);
static void collect_hits_reset(void);
static void collect_hits_clear_hint(void);
static int  g_batch_state = 0;   /* 0 unknown, 1 batch works, -1 unsupported */

#define SCAN_THREADS 8

typedef struct { uint64_t base, size; } RR_HEAP;
extern int g_nregions;
extern RR_HEAP g_regions[];
extern int g_hit_slice_count;

static uint64_t g_name_lo = 0x13800000000ULL, g_name_hi = 0x13A00000000ULL;
static uint64_t g_inst_lo = 0x13A00000000ULL, g_inst_hi = 0x13E00000000ULL;
/* Consecutive find_world_instance failures. After enough misses the
 * world chain is presumed broken for this build (v1.3.0 moved the game
 * root) and the reader falls back to object scanning instead of
 * waiting forever on a roster that never arrives. */
static volatile LONG g_world_misses;
/* Consecutive roster reads that rejected the current world anchor. A few
 * rejections are a scene load; a long streak is a freed anchor - and a freed
 * anchor held forever is the live "0 players after launch" hang: while
 * g_k_world is set nothing clears g_world, so the character heap fallback
 * stays gated off and wmiss stays frozen. */
static volatile LONG g_world_rejects;
static volatile LONG g_entry_ever_ok;   /* entry chain worked at least once */
static LONG g_inst_scan_count;   /* worker diagnostics: fallback scan passes */

static uint64_t g_module = 0;
static uint32_t g_module_size = 0;
static uint64_t g_cam_obj = 0;
static uint64_t g_k_cam = 0;
static uint64_t g_k_char = 0;
static uint64_t g_k_entry = 0;
static float    g_fov = 60.0f;
static DWORD    g_last_scan = 0;
static uint64_t g_anchor = 0;       /* first character of the last scan    */
static char     g_status[256] = "idle";

typedef struct { float p[4], q[4], s[4]; } MESH_TRS;
typedef struct {
    uint64_t obj, tr, skel;
    uint64_t priv;                  /* BattleCharacterModel.PrivateModel */
    RR_V3 hidden_pos;
    RR_V3 hidden_anchor;
    int hidden_in_object;
    uint64_t mesh_h;
    int      mesh_idx[5];
    uint64_t mesh_native[5];
    int      mesh_first, mesh_span;
    int      cham_idx[RR_CHAM_BONES];
    uint64_t cham_native[RR_CHAM_BONES];
    int      cham_ready;
    DWORD    mesh_view_at;          /* last fully validated view mapping */
    int32_t  id;
    unsigned gen;
    int      mesh_root;             /* mesh_idx[0] is the movement root, not the head */
    uint64_t sim;                   /* interpolated twin of this object, 0 if none */
    int      armor, crouch, local;
    int      health, max_health;    /* -1 unknown; from PrivateModel->HealthModel */
    int      inveh, vehicle_id;
    float    dist;
    char     role[20];
    char     clan_tag[64];
    char     weapon[20];
    char     veh[20];
    char     name[RR_NAME_MAX];
} ENT_CACHE;
static void cache_cham_rig(ENT_CACHE* e, const ENT_CACHE* previous);
/* No dedicated tracer toggle in this config generation; a tracer overlaps the
 * box, so it follows the box flag. */
#define BR_HAS_TRACERS(cfg) ((cfg)->show_box)
#define br_local_esp_enabled(cfg) (1) /* discovery must not depend on a menu toggle */

/* Per-character pose cache and its last use time. */
typedef struct {
    uint64_t obj;
    DWORD    t;
    int      ok;
    uint64_t cham_root;
    DWORD    cham_time;
    RR_V3    cham_origin;
    float    cham_skin[RR_CHAM_BONES][12];
    uint64_t mesh_h, mesh_head;
    DWORD    mesh_time;
    int      mesh_valid, mesh_cham_valid, mesh_cham_ready;
    int      mesh_nbones, mesh_full_rig, mesh_group[4];
    float    diag_quat[2][3][4];
    int      diag_quat_count;
    float    diag_rotation_history[3][8][4];
    int      diag_rotation_count;
    float    cham_yaw;
    unsigned cham_hold_since;
    int      cham_hold_pending;
    RR_V3    mesh_origin;
    float    mesh_bone[RR_MAX_BONES][3];
    RR_V3    mesh_feet, mesh_top;
    /* Last published feet/top, kept across frames so a fallback to the
     * replicated transform does not make the box jump between two anchors. */
    RR_V3    pub_pos, pub_top;
    DWORD    pub_time;
    int      pub_valid;
    RR_POSE_GATE arm_gate[2];
    RR_POSE_GATE torso_gate;
    RR_POSE_GATE head_gate;
    MESH_TRS torso_trs[4];
    MESH_TRS head_trs[RR_RIG_L_ARM_0_JNT-RR_RIG_M_HEAD_1_JNT];
    MESH_TRS arm_trs[RR_RIG_R_ARMTWIST_JNT-RR_RIG_L_ARM_0_JNT+1];
} MOTION;
#define MOTION_SLOTS 96
static MOTION g_motion[MOTION_SLOTS];

/* Short-lived transform velocity per entity, keyed by object address. The
 * renderer extrapolates with it so a target moving between samples does not
 * trail the box by a whole snapshot; a teleport (dt or speed out of range)
 * resets it to zero instead of smearing the jump.
 */
typedef struct { uint64_t key; RR_V3 pos; DWORD at; RR_V3 vel; } VEL_TRACK;
static VEL_TRACK g_vel_track[RR_MAX_PLAYERS + 160];
static uint64_t g_vel_world;

static RR_V3 track_velocity(uint64_t key, RR_V3 pos, DWORD now) {
    if (!key || !isfinite(pos.x) || !isfinite(pos.y) || !isfinite(pos.z))
        return (RR_V3){0, 0, 0};
    if (g_vel_world != g_world) {
        memset(g_vel_track, 0, sizeof g_vel_track);
        g_vel_world = g_world;
    }
    VEL_TRACK* slot = NULL;
    VEL_TRACK* free_slot = NULL;
    VEL_TRACK* oldest = &g_vel_track[0];
    for (int i = 0; i < (int)(sizeof g_vel_track / sizeof g_vel_track[0]); ++i) {
        VEL_TRACK* it = &g_vel_track[i];
        if (it->key == key) { slot = it; break; }
        if (!free_slot && !it->key) free_slot = it;
        if (it->at < oldest->at) oldest = it;
    }
    if (!slot) slot = free_slot ? free_slot : oldest;
    if (!slot->key) { memset(slot, 0, sizeof *slot); slot->key = key; }
    RR_V3 vel = slot->vel;
    if (slot->key == key && slot->at && now > slot->at) {
        float dt = (float)(now - slot->at) / 1000.0f;
        if (dt > 0.0f && dt < 0.5f) {
            float dx = (pos.x - slot->pos.x) / dt;
            float dy = (pos.y - slot->pos.y) / dt;
            float dz = (pos.z - slot->pos.z) / dt;
            float speed = sqrtf(dx * dx + dy * dy + dz * dz);
            if (isfinite(speed) && speed < 200.0f) {
                /* 0.75 toward the newest sample: at the 20 Hz snapshot rate a
                 * 0.5 EMA needed four passes to track a speed change, and the
                 * extrapolation undershot for that whole window - the box
                 * lagged the player, then snapped forward at the next
                 * snapshot (20 Hz sawtooth jitter). 0.75 converges in two
                 * passes while still damping single-read noise. */
                vel.x = slot->vel.x * 0.25f + dx * 0.75f;
                vel.y = slot->vel.y * 0.25f + dy * 0.75f;
                vel.z = slot->vel.z * 0.25f + dz * 0.75f;
            } else {
                vel = (RR_V3){0, 0, 0};
            }
        }
    }
    slot->pos = pos;
    slot->at = now;
    slot->vel = vel;
    return vel;
}

static MOTION* motion_slot(uint64_t obj) {
    int free_i = -1;
    for (int i = 0; i < MOTION_SLOTS; i++) {
        if (g_motion[i].ok && g_motion[i].obj == obj) return &g_motion[i];
        if (!g_motion[i].ok && free_i < 0) free_i = i;
    }
    if (free_i < 0) {
        free_i = 0;
        for (int i = 1; i < MOTION_SLOTS; i++)
            if (g_motion[i].t < g_motion[free_i].t) free_i = i;
    }
    memset(&g_motion[free_i], 0, sizeof(MOTION));
    g_motion[free_i].obj = obj;
    return &g_motion[free_i];
}

static ENT_CACHE g_cache[RR_MAX_PLAYERS];   /* published snapshot            */
static ENT_CACHE g_stage[RR_MAX_PLAYERS];   /* scan target                   */
#define RR_MAX_VEHICLES 128
#define RR_VEHICLE_POSE_DEPTH 8
typedef struct {
    uint64_t obj, klass, tr, marker_transform, marker_native, marker_h;
    uint64_t render_trs[RR_VEHICLE_POSE_DEPTH];
    int render_depth;
    uint64_t render_transform, render_native, render_hierarchy;
    int render_index;
    DWORD render_view_at;
    int32_t id; int kind, occupants, occupants_known, marker_idx;
    float speed;            /* metres/second from the transform delta  */
    RR_V3 last_pos;         /* previous fill, for the delta            */
    DWORD last_at;          /* timeGetTime of that fill                */
    RR_V3 vel;              /* smoothed velocity, metres/second        */
    char name[RR_NAME_MAX];
    char role[20];
} VEH_CACHE;
static VEH_CACHE g_vehicles[RR_MAX_VEHICLES], g_vehicles_stage[RR_MAX_VEHICLES];
static int g_nvehicles;
static uint64_t g_vehicle_world;
static unsigned g_vehicle_generation;
#define RR_MAX_LOOT 192
typedef struct {
    int32_t id;
    int kind, rarity, value;
    RR_V3 pos;
    char name[RR_NAME_MAX];
    /* Addresses retained from the validated loot chain for later write
     * requests. Zero means unavailable. Revalidate before each write because
     * an object can move or be recycled after the cache is published.
     */
    uint64_t obj;        /* LootNodeModel / RandomLootObjectModel            */
    uint64_t pos_addr;   /* the Vector3 position inside its description      */
    uint64_t flag_addr;  /* the BoolData payload: taken (kind 1) / empty (2) */
    /* Retain the resolved description objects for diagnostics so a dump uses
     * the same chain that produced the displayed entry.
     */
    uint64_t desc;       /* LocationLootNodeDescription / RandomLootObject.. */
    uint64_t loot;       /* LootNodeLootDescription / LootObjectItemDesc..   */
    uint64_t inv;        /* InventoryItemDescription                         */
} LOOT_CACHE;
static LOOT_CACHE g_loot[2][RR_MAX_LOOT];
static int g_nloot[2];
static uint64_t g_loot_world[2];
static DWORD g_loot_stamp[2];
#define RR_MAX_WORLD_MARKERS 256
static LOOT_CACHE g_world_markers[RR_MAX_WORLD_MARKERS];
static int g_nworld_markers;
/* Marker-scan funnel: dictionaries accepted, entries seen, entries classified,
 * entries with a position. The first zero names the failing stage.
 */
static int g_wm_dicts, g_wm_entries, g_wm_kinds, g_wm_pos;
static uint64_t g_markers_world;
static DWORD g_markers_stamp;
static void cache_world_markers(void);
static int       g_ncache = 0;
/* Stamp of the current roster. Bumped once per publication so a row can be
 * told apart from one built against a world that has since been replaced; the
 * per-entry counter alone never matched because it advanced on every fill.
 */
static unsigned  g_roster_gen = 1;
static int       g_stage_n = 0;
static CRITICAL_SECTION g_cache_cs;
static int       g_cs_ready = 0;
static volatile LONG g_worker_started = 0;

typedef RR_HIDE_OBJECT HIDE_OBJECT;
static HIDE_OBJECT g_hide_objects[RR_MAX_HIDE_OBJECTS];
static RR_HIDE_SNAPSHOT g_hide_snapshot;
static int g_nhide_objects;
static uint64_t g_hide_world;
static DWORD g_hide_stamp;
static void cache_hide_objects(void);

/* Status. */

static void set_status(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_status, sizeof(g_status), fmt, ap);
    va_end(ap);
}

int game_snapshot(RR_PLAYER* out, int max, RR_CAMERA* cam) {
    __try {
        return game_snapshot_impl(out, max, cam);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        static LONG n;
        if (InterlockedIncrement(&n) <= 6)
            dlog("[fault] snapshot code=0x%08lX", GetExceptionCode());
        InterlockedIncrement(&g_rej_fault);
        if (cam) memset(cam, 0, sizeof(*cam));
        return 0;
    }
}

void game_status(char* out, size_t n) {
    if (!out || !n) return;
    LONG period = InterlockedCompareExchange(&g_tick_period, 0, 0);
    if (period > 0) snprintf(out, n, "%s tick=%ldms", g_status, period);
    else snprintf(out, n, "%s timing=unavailable", g_status);
}
/* ---------------------------------------------------------------- offsets --- */

/* Read a NUL-terminated C string from the target. Returns its length; zero
 * means the first byte was unreadable or NUL. */
static int rr_cstr(uint64_t addr, char* out, int cap) {
    if (!out || cap <= 1) return 0;
    int i = 0;
    for (; i < cap - 1; ++i) {
        char ch = 0;
        if (!rr_read(addr + (uint64_t)i, &ch, 1)) break;
        out[i] = ch;
        if (!ch) return i;
    }
    out[i] = 0;
    return i;
}

/* Dump Il2CppClass.fields for one class: name and instance offset per field.
 * The fields pointer sits at +0x80 and FieldInfo has a 0x20 stride with the
 * name at +0x00 and the offset at +0x18 for this runtime. The walk stops at the
 * first entry whose name is not a printable string, so a wrong count cannot
 * walk into unrelated memory. */
/* ------------------------------------------------------ layout diagnostic ---
 * TEMPORARY: the runtime Il2CppClass layout moved for this GameAssembly build.
 * resolve_class still returns the class (the name is readable at +0x10) but the
 * field array is no longer at +0x80. Report every slot that points into the
 * image and whose first entry points at a printable name, plus nearby small
 * count candidates, so the new pair is measured instead of guessed. */
static int printable_str(uint64_t p) {
    char b[64] = {0};
    if (!PL(p)) return 0;
    if (rr_cstr(p, b, sizeof(b)) <= 0) return 0;
    unsigned char c = (unsigned char)b[0];
    return c >= 0x20 && c <= 0x7E;
}

int game_probe_layout(const char* name, FILE* f) {
    /* Bypass probe_class: it is the thing under repair. Take raw candidates and
     * measure the class object without judging it. */
    fprintf(f, "layout %s window=0x%llX..0x%llX inst=0x%llX..0x%llX\n", name,
            (unsigned long long)g_name_lo, (unsigned long long)g_name_hi,
            (unsigned long long)g_inst_lo, (unsigned long long)g_inst_hi);
    {   /* --probe evidence: is the module image actually readable right now,
         * and what protection do its first regions carry? A bare "read
         * failed" from a scan is ambiguous between a transport fault and a
         * page protection change (observed live: page 1 readable, page 2+
         * failing after the game had run a while). */
        RR_REGION rg;
        uint8_t mz[2] = {0};
        int rd = rr_read(g_module, mz, 2);
        fprintf(f, "  module read: %s (MZ=%02X%02X)\n", rd ? "ok" : "FAILED", mz[0], mz[1]);
        for (uint64_t a = g_module; a < g_module + 0x10000ULL && g_module;
             a = rg.base + rg.size) {
            if (!rr_query_region(a, &rg)) { fprintf(f, "  region q failed at 0x%llX\n", (unsigned long long)a); break; }
            fprintf(f, "  region 0x%llX+0x%llX state=%lu protect=%08lX type=%lu\n",
                    (unsigned long long)rg.base, (unsigned long long)rg.size,
                    (unsigned long)rg.state, (unsigned long)rg.protect, (unsigned long)rg.type);
            if (!rg.size) break;
        }
    }
    {
        /* Always derive from the attached module: the fixed range is stale. */
        uint32_t msz = 0;
        uint64_t mbase = 0;
        if (rr_module("GameAssembly.dll", &mbase, &msz) && mbase) {
            g_module = mbase; g_module_size = msz;
            uint64_t span = (uint64_t)msz + 0x1000000ULL;
            g_name_lo = mbase; g_name_hi = mbase + span;
            g_inst_lo = mbase; g_inst_hi = mbase + span;
            fprintf(f, "  derived window=0x%llX..0x%llX (size 0x%X)\n",
                    (unsigned long long)g_name_lo, (unsigned long long)g_name_hi, msz);
        } else {
            fprintf(f, "  module lookup failed\n");
        }
    }
    find_heap_regions();
    {
        static uint8_t rb[0x10000];
        uint64_t raw = 0;
        size_t nl = strlen(name);
        for (uint64_t a = g_module; a + sizeof(rb) <= g_module + g_module_size; a += sizeof(rb)) {
            if (!rr_read(a, rb, sizeof(rb))) continue;
            for (size_t i = 0; i + nl < sizeof(rb); ++i)
                if (!memcmp(rb + i, name, nl)) {
                    if (raw < 2) fprintf(f, "  raw hit 0x%llX\n", (unsigned long long)(a + i));
                    raw++;
                }
        }
        fprintf(f, "  raw_hits=%llu\n", (unsigned long long)raw);
    }
    collect_hits(name);
    {
        uint8_t mz[2] = {0};
        int rd = rr_read(g_module, mz, 2);
        uint64_t hits_any = 0, big = 0;
        size_t nl = strlen(name);
        for (int r = 0; r < g_nregions; ++r) {
            if (g_regions[r].size >= (1ULL << 20)) big++;
            static uint8_t b[0x10000];
            for (uint64_t off = 0; off < g_regions[r].size; off += sizeof(b)) {
                size_t n = sizeof(b);
                if (g_regions[r].size - off < n) n = (size_t)(g_regions[r].size - off);
                if (!rr_read(g_regions[r].base + off, b, n)) break;
                for (size_t i = 0; i + nl < n; ++i)
                    if (!memcmp(b + i, name, nl)) {
                        if (hits_any < 3)
                            fprintf(f, "  region match r=%d 0x%llX\n", r,
                                    (unsigned long long)(g_regions[r].base + off + i));
                        hits_any++;
                    }
            }
        }
        fprintf(f, "  module_read=%d regions=%d big=%llu hits_any=%llu slices=%d\n",
                rd, g_nregions, (unsigned long long)big,
                (unsigned long long)hits_any, g_hit_slice_count);
    }
    fprintf(f, "  hits=%ld\n", (long)g_nhits);
    if (!g_nhits) { fprintf(f, "layout %s: no name hits\n", name); return 0; }
    collect_candidates(name);
    fprintf(f, "layout %s hits=%ld cands=%d\n", name, (long)g_nhits, g_ncands);
    uint64_t lo = g_module, hi = g_module + 0x14000000ULL;
    for (int c = 0; c < g_ncands; ++c) {
        uint64_t cls = g_cands[c];
        char cn[128] = {0};
        u_class_name(cls, cn, sizeof(cn));
        if (_stricmp(cn, name) != 0) continue;
        fprintf(f, " cand 0x%llX name='%s'\n", (unsigned long long)cls, cn);
        /* No PL filter: after a metadata change the fields pointer can be
         * small or the table can sit at a different offset, and skipping
         * non-pointers hides exactly the slot being looked for. */
        for (uint64_t off = 0x30; off <= 0x160; off += 8) {
            uint64_t v = rr_u64(cls + off);
            /* FieldInfo arrays are heap allocations: entry stride 0x20, name at
             * +0x00, offset at +0x18. Score the first few entries. */
            int good = 0, bad = 0;
            char sample[64] = {0};
            /* The IL2CPP metadata tables live inside GameAssembly.dll, not on
             * the heap, so a real fields pointer lies in the module range. That
             * flag is what identifies the right offset after a layout change. */
            int in_mod = (v >= g_module && v < g_module + (uint64_t)g_module_size);
            /* FieldInfo entries are 0x20 apart with the name pointer first. */
            for (int k = 0; k < 6; ++k) {
                uint64_t np = rr_u64(v + (uint64_t)k * 0x20);
                if (printable_str(np)) { if (!good) rr_cstr(np, sample, sizeof(sample)); good++; }
                else bad++;
            }
            fprintf(f, "   +0x%03llX -> 0x%llX in_mod=%d good=%d bad=%d '%s'\n",
                    (unsigned long long)off, (unsigned long long)v, in_mod, good, bad, sample);
            /* An in-module pointer without readable entries means the entry
             * stride or the name offset inside an entry changed, not that the
             * table is wrong. Dump the first entries field by field so the new
             * layout can be read off directly. */
            if (1) {
                /* +0xA8 points into the module but not at a FieldInfo array.
                 * Follow it as a header: report what its own first qwords point
                 * at, so the real table can be reached instead of guessed. */
                static const int st2[] = { 0x20, 0x18, 0x28, 0x10, 0x30, 0x38 };
                int bestOff = 0, bestSt = 0, bestScore = -1;
                for (uint64_t o2 = 0x60; o2 <= 0x140; o2 += 8) {
                    uint64_t t2 = rr_u64(cls + o2);
                    if (!PL(t2)) continue;
                    for (size_t q = 0; q < sizeof(st2) / sizeof(st2[0]); ++q) {
                        int sc = 0;
                        for (int k = 0; k < 8; ++k)
                            if (printable_str(rr_u64(t2 + (uint64_t)k * (uint64_t)st2[q]))) ++sc;
                        if (sc > bestScore) { bestScore = sc; bestOff = (int)o2; bestSt = st2[q]; }
                    }
                }
                fprintf(f, "      BEST off=0x%X stride=0x%X score=%d\n", bestOff, bestSt, bestScore);
                /* Search every pointer slot of the class for a FieldInfo array:
                 * entries whose +0x10 is a readable identifier. Backing fields
                 * are the giveaway ("<Transform>k__BackingField"). */
                /* The class object is only the runtime view. Field names live in
                 * the Il2CppType/Il2CppClass metadata pair. Dump qwords of the
                 * +0x78 pointer and of what its own slots point at, then read
                 * names at +0x10 of every 0x18 stride candidate found there. */
                for (int pass = 0; pass < 2; ++pass) {
                    uint64_t base = pass ? rr_u64(cls + 0x78) : cls;
                    if (pass && !PL(base)) continue;
                    fprintf(f, "      PASS%d base=0x%llX\n", pass, (unsigned long long)base);
                    for (uint64_t o5 = 0; o5 <= 0x130; o5 += 8) {
                        uint64_t t5 = rr_u64(base + o5);
                        if (!PL(t5)) continue;
                        int inm = (t5 >= g_module && t5 < g_module + (uint64_t)g_module_size);
                        char nm5[48] = {0};
                        int pr5 = printable_str(t5);
                        if (pr5) rr_cstr(t5, nm5, sizeof(nm5));
                        if (!inm && !pr5) continue;
                        fprintf(f, "       s[%03llX]=0x%llX in_mod=%d '%s'",
                                (unsigned long long)o5, (unsigned long long)t5, inm, nm5);
                        if (inm) {
                            for (int k = 0; k < 6; ++k) {
                                uint64_t n5 = rr_u64(t5 + (uint64_t)k * 0x18 + 0x10);
                                char nm6[48] = {0};
                                if (!printable_str(n5)) continue;
                                rr_cstr(n5, nm6, sizeof(nm6));
                                fprintf(f, " [%d]'%s'", k, nm6);
                            }
                        }
                        fprintf(f, "\n");
                    }
                }
            }
            /* Print the names straight through: only a real table yields a run
             * of readable identifiers. */
            if (good >= 1) {
                for (int k = 0; k < 8; ++k) {
                    char nm2[48] = {0};
                    rr_cstr(rr_u64(v + (uint64_t)k * 0x20), nm2, sizeof(nm2));
                    unsigned off2 = rr_u32(v + (uint64_t)k * 0x20 + 0x18);
                    fprintf(f, "      [%d] %-40s +0x%X\n", k, nm2, off2);
                }
            }
        }
        fprintf(f, "   counts u32:");
        for (uint64_t off = 0x100; off <= 0x150; off += 4) {
            uint32_t v = rr_u32(cls + off);
            if (v && v < 0x2000) fprintf(f, " +0x%llX=%u", (unsigned long long)off, v);
        }
        fprintf(f, "\n   counts u16:");
        for (uint64_t off = 0x100; off <= 0x150; off += 2) {
            uint32_t v = rr_u32(cls + off) & 0xFFFFu;
            if (v && v < 0x2000) fprintf(f, " +0x%llX=%u", (unsigned long long)off, v);
        }
        fprintf(f, "\n");
    }
    return g_ncands;
}
int game_dump_class(const char* name, FILE* f) {
    if (!f || !name) return 0;
    uint64_t cls = resolve_class(name);
    if (!PL(cls)) {
        fprintf(f, "== %s: NOT FOUND\n", name);
        return 0;
    }
    char cname[160] = {0};
    rr_cstr(rr_u64(cls + U_CLASS_NAME), cname, sizeof(cname));
    uint64_t fields = rr_u64(cls + 0x80);
    uint64_t statics = rr_u64(cls + U_CLASS_STATIC);
    unsigned c118 = rr_u32(cls + 0x118) & 0xFFFFu;
    unsigned c120 = rr_u32(cls + 0x120) & 0xFFFFu;
    fprintf(f, "== %s cls=0x%llX name='%s' statics=0x%llX fields=0x%llX "
               "count@118=%u count@120=%u\n",
            name, (unsigned long long)cls, cname, (unsigned long long)statics,
            (unsigned long long)fields, c118, c120);
    if (!PL(fields)) return 0;

    /* field_count is the low 16 bits at +0x120 on this runtime; +0x118 reads 1
     * (a different field). The printable-name check below is the second guard,
     * because walking past the array runs into the next class's FieldInfo. */
    int max_fields = (int)c120;
    if (max_fields <= 0 || max_fields > 1024) max_fields = 1024;

    int written = 0;
    for (int i = 0; i < max_fields; ++i) {
        uint64_t fi = fields + (uint64_t)i * 0x20;
        uint64_t np = rr_u64(fi);
        if (!PL(np)) break;
        char fn[160] = {0};
        if (rr_cstr(np, fn, sizeof(fn)) <= 0) break;
        unsigned char c0 = (unsigned char)fn[0];
        if (c0 < 0x20 || c0 > 0x7E) break;
        int32_t off = (int32_t)rr_u32(fi + 0x18);
        fprintf(f, "   %-52s 0x%X\n", fn, (unsigned)off);
        ++written;
    }
    fprintf(f, "   (%d fields)\n", written);
    return written;
}

/* Scan the target module's writable sections for a pointer equal to value. The
 * static-field global is a .data pointer to the class's static storage, which
 * is exactly what the generated RR_SF_* macro has to encode. */
static int rr_scan_module_ptr(uint64_t value, uint32_t* rva_out) {
    uint64_t base = g_module;
    if (!PL(base) || !PL(value)) return 0;

    uint8_t dos[0x40];
    if (!rr_read(base, dos, sizeof(dos))) return 0;
    int32_t e_lfanew = 0;
    memcpy(&e_lfanew, dos + 0x3C, 4);
    if (e_lfanew <= 0 || e_lfanew > 0x1000) return 0;
    uint32_t sig = 0;
    if (!rr_read(base + (uint64_t)e_lfanew, &sig, 4) || sig != 0x00004550u) return 0;
    uint16_t nsec = 0, optsz = 0;
    rr_read(base + (uint64_t)e_lfanew + 6, &nsec, 2);
    rr_read(base + (uint64_t)e_lfanew + 0x14, &optsz, 2);
    uint64_t sec = base + (uint64_t)e_lfanew + 24 + optsz;

    static uint8_t buf[0x10000];
    for (int i = 0; i < nsec && i < 96; ++i) {
        uint8_t sh[40];
        if (!rr_read(sec + (uint64_t)i * 40, sh, sizeof(sh))) break;
        uint32_t vsize = 0, vaddr = 0, chars = 0;
        memcpy(&vsize, sh + 8, 4);
        memcpy(&vaddr, sh + 12, 4);
        memcpy(&chars, sh + 36, 4);
        if (!(chars & 0x80000000u)) continue;       /* writable sections only */
        if (vsize == 0 || vsize > 0x4000000u) continue;
        for (uint64_t off = 0; off + 8 <= vsize; off += sizeof(buf)) {
            size_t n = (size_t)((vsize - off) < sizeof(buf) ? (vsize - off) : sizeof(buf));
            if (!rr_read(base + vaddr + off, buf, n)) continue;
            for (size_t k = 0; k + 8 <= n; k += 8) {
                uint64_t v = 0;
                memcpy(&v, buf + k, 8);
                if (v == value) {
                    *rva_out = vaddr + (uint32_t)off + (uint32_t)k;
                    return 1;
                }
            }
        }
    }
    return 0;
}

int game_dump_static(const char* name, FILE* f) {
    if (!f || !name) return 0;
    uint64_t cls = resolve_class(name);
    if (!PL(cls)) {
        fprintf(f, "STATIC %s: class not found\n", name);
        return 0;
    }
    uint64_t statics = rr_u64(cls + U_CLASS_STATIC);
    if (!PL(statics)) {
        fprintf(f, "STATIC %s: no static storage\n", name);
        return 0;
    }
    uint32_t rva = 0;
    if (rr_scan_module_ptr(statics, &rva)) {
        fprintf(f, "STATIC %s rva=0x%X statics=0x%llX\n", name, rva,
                (unsigned long long)statics);
        return 1;
    }
    fprintf(f, "STATIC %s: no .data pointer found (statics=0x%llX)\n", name,
            (unsigned long long)statics);
    return 0;
}

int  game_instance_mode(void) { return 1; }
uint64_t game_world_addr(void) { return g_world; }
int  game_prim_offset(void) { return 0; }
int  game_dict_offset(void) { return 0x10; }
uint64_t game_lens_debug(void) { return g_aim_updater; }

/* Runtime file. */

static void runtime_write_body(FILE* f) {
    fprintf(f, "# written by RobRun3SP; delete to force a rescan\n");
    fprintf(f, "class_cam=0x%llX\n", (unsigned long long)g_k_cam);
    fprintf(f, "class_char=0x%llX\n", (unsigned long long)g_k_char);
    fprintf(f, "class_world=0x%llX\n", (unsigned long long)g_k_world);
    fprintf(f, "pid=%u\n", (unsigned)g_rr_pid);
    fprintf(f, "world=0x%llX\n", (unsigned long long)g_world);
    fprintf(f, "cam=0x%llX\n", (unsigned long long)g_cam_obj);
    fprintf(f, "views=0x%llX\n", (unsigned long long)g_views_updater);
    fprintf(f, "fov_x100=%d\n", (int)(g_fov * 100.0f));
    fprintf(f, "scan_name_lo=0x%llX\n", (unsigned long long)g_name_lo);
    fprintf(f, "scan_name_hi=0x%llX\n", (unsigned long long)g_name_hi);
    fprintf(f, "scan_inst_lo=0x%llX\n", (unsigned long long)g_inst_lo);
    fprintf(f, "scan_inst_hi=0x%llX\n", (unsigned long long)g_inst_hi);
}

/* A stable cache location: a masqueraded copy runs from a temp folder, so the
 * cache beside the exe is lost on every launch and each run pays a cold class
 * scan. Mirroring it under LOCALAPPDATA makes the cache survive. */
static void runtime_alt_path(char* out, size_t n) {
    const char* local = getenv("LOCALAPPDATA");
    out[0] = 0;
    if (!local || !local[0] || n < 32) return;
    char dir[512];
    snprintf(dir, sizeof(dir), "%s\\RobRun", local);
    CreateDirectoryA(dir, NULL);
    snprintf(out, n, "%s\\robrun_runtime.txt", dir);
}

static void runtime_save(void) {
    /* Do not replace a usable runtime cache with a failed discovery result;
     * otherwise the next launch can inherit invalid anchors and narrowed ranges.
     */
    if (!PL(g_world) || !PL(g_k_world)) return;

    FILE* f = fopen(RUNTIME_FILE, "w");
    if (f) { runtime_write_body(f); fclose(f); }

    char alt[512];
    runtime_alt_path(alt, sizeof(alt));
    if (alt[0]) {
        f = fopen(alt, "w");
        if (f) { runtime_write_body(f); fclose(f); }
    }
}

static void runtime_load(void) {
    FILE* f = fopen(RUNTIME_FILE, "r");
    char alt[512] = {0};
    if (!f) {
        runtime_alt_path(alt, sizeof(alt));
        if (alt[0]) f = fopen(alt, "r");
    }
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* nl = strpbrk(line, "\r\n");
        if (nl) *nl = 0;
        if (!line[0] || line[0] == '#') continue;
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char* k = line;
        const char* v = eq + 1;
        if (!strcmp(k, "class_cam")) g_k_cam = strtoull(v, NULL, 0);
        else if (!strcmp(k, "class_char")) g_k_char = strtoull(v, NULL, 0);
        else if (!strcmp(k, "class_world")) g_k_world = strtoull(v, NULL, 0);
        else if (!strcmp(k, "pid")) g_saved_pid = (uint32_t)strtoul(v, NULL, 0);
        else if (!strcmp(k, "world")) g_saved_world = strtoull(v, NULL, 0);
        else if (!strcmp(k, "cam")) g_cam_obj = strtoull(v, NULL, 0);
        else if (!strcmp(k, "views")) g_saved_views = strtoull(v, NULL, 0);
        else if (!strcmp(k, "fov_x100")) { int _i = atoi(v); g_fov = (float)_i / 100.0f; }
        else if (!strcmp(k, "scan_name_lo")) g_name_lo = strtoull(v, NULL, 0);
        else if (!strcmp(k, "scan_name_hi")) g_name_hi = strtoull(v, NULL, 0);
        else if (!strcmp(k, "scan_inst_lo")) g_inst_lo = strtoull(v, NULL, 0);
        else if (!strcmp(k, "scan_inst_hi")) g_inst_hi = strtoull(v, NULL, 0);
    }
    fclose(f);
    if (g_fov < 20.0f || g_fov > 140.0f) g_fov = 60.0f;

    /* If the cached scan found no world, keep candidate classes but discard
     * the failed address-range narrowing so the next scan can search broadly.
     */
    if (!PL(g_k_world) && !PL(g_saved_world)) {
        g_k_world = 0;
        g_saved_world = 0;
        g_saved_views = 0;
        g_saved_pid = 0;
        g_name_lo = g_name_hi = 0;
        g_inst_lo = g_inst_hi = 0;
    }

    /* Class pointers are process-local. A restart reuses heap addresses, so
     * the name check alone accepts dead pointers from the previous process
     * (live 2026-12-12: cached char/world kept, world never resolved). Bind
     * them to the pid that wrote the cache instead. */
    if (g_saved_pid && g_rr_pid && g_saved_pid != g_rr_pid) {
        g_k_cam = 0;
        g_k_char = 0;
        g_k_world = 0;
        g_saved_world = 0;
        g_saved_views = 0;
        g_cam_obj = 0;
        dlog("[init] cache pid %u -> %u dropped", g_saved_pid, g_rr_pid);
    }
}

/* Validation. */

/* Il2CppClass validation without name strings. Direct name reads (u_class_name)
 * work on a live class pointer, but the name SCAN that discovers classes from
 * scratch goes permanently blind once the metadata mapping degrades in a
 * hours-long session (live 2026-12-08: hits=0 all afternoon while .data slots
 * and the GC heap stayed readable). Every Il2CppClass also carries a metadata
 * typedef token at +0x11C (verified live 2026-12-08 on slot-derived class
 * pointers: BattleCameraModel 0x0200099E, GameModel 0x02000026). IMPORTANT:
 * dump.cs "TypeDefIndex" values do NOT match these runtime tokens on this
 * build (BCM prints 7894, runtime reads 0x99E) - never hardcode them from the
 * dump. Instead the token for each name is LEARNED at runtime from the first
 * successful name validation, so later sessions with unreadable names still
 * validate against the cached tokens. The two seeds are live-verified. */
#define RR_TOK_MAX 16
static struct { char name[32]; uint32_t token; } g_tok_cache[RR_TOK_MAX] = {
    { "",                 0x0200099Eu },
    { "GameModel",         0x02000026u },
};
static int g_tok_n = 2;

/* The camera seed name is split, so it is filled at first use. The token is
 * still live-verified: it is only accepted after a name match. */
static void class_token_seed(void) {
    if (g_tok_cache[0].name[0]) return;
    snprintf(g_tok_cache[0].name, sizeof(g_tok_cache[0].name), "%s",
             nx_join2("BattleC", "ameraModel"));
}

static uint32_t class_token_read(uint64_t k) {
    if (!PL(k)) return 0;
    return rr_u32(k + 0x11C);
}

static int class_token_valid(uint32_t tok) {
    return (tok & 0xFF000000u) == 0x02000000u;
}

static void class_token_learn(const char* name, uint64_t k) {
    class_token_seed();
    uint32_t tok = class_token_read(k);
    if (!name || !*name || !class_token_valid(tok)) return;
    for (int i = 0; i < g_tok_n; i++)
        if (!_stricmp(g_tok_cache[i].name, name)) {
            g_tok_cache[i].token = tok;
            return;
        }
    if (g_tok_n < RR_TOK_MAX) {
        strncpy(g_tok_cache[g_tok_n].name, name, sizeof(g_tok_cache[0].name) - 1);
        g_tok_cache[g_tok_n].name[sizeof(g_tok_cache[0].name) - 1] = 0;
        g_tok_cache[g_tok_n].token = tok;
        g_tok_n++;
    }
}

static int class_token_named(uint64_t k, const char* want) {
    class_token_seed();
    uint32_t tok = class_token_read(k);
    if (!class_token_valid(tok)) return 0;
    for (int i = 0; i < g_tok_n; i++)
        if (!_stricmp(g_tok_cache[i].name, want))
            return g_tok_cache[i].token == tok;
    return 0;
}

/* Any well-formed typedef token marks a live Il2CppClass; used to sanity
 * check pointers pulled out of metadata-usage slots. */
static int class_token_any(uint64_t k) {
    return class_token_valid(class_token_read(k));
}

static int class_named(uint64_t k, const char* want) {
    if (!PL(k)) return 0;
    char nm[128];
    if (u_class_name(k, nm, sizeof(nm))) {
        if (_stricmp(nm, want) == 0) {
            class_token_learn(want, k);
            return 1;
        }
        return 0;   /* name readable but different: authoritative */
    }
    return class_token_named(k, want);
}

/* Leaf class name of an Il2CppClass, for substring classification. */
static int class_name(uint64_t k, char* out, size_t n) {
    if (!PL(k) || !out || n < 2) return 0;
    return u_class_name(k, out, n);
}

/* Runtime classes are sometimes a per-prefab copy whose leaf name carries a
 * suffix (BattleEntitiesUpdater_1) or an interface proxy name. Exact matching
 * rejected those and left views/rig at 0. */
static int class_name_contains(uint64_t k, const char* fragment) {
    char nm[128];
    if (!PL(k) || !fragment || !fragment[0]) return 0;
    if (!u_class_name(k, nm, sizeof nm)) return 0;
    return strstr(nm, fragment) != NULL;
}

static int camera_validate(uint64_t c) {
    if (!PL(c) || !class_named(u_klass(c), nx_join2("BattleC","ameraModel"))) return 0;
    RR_V3 fwd, pos;
    if (!rr_read(c + RR_OFF_CAM_FWD, &fwd, sizeof(fwd))) return 0;
    if (!rr_read(c + RR_OFF_CAM_POS, &pos, sizeof(pos))) return 0;
    float len = sqrtf(fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z);
    if (!(len > 0.9f && len < 1.1f)) return 0;
    if (!isfinite(pos.x) || !isfinite(pos.y) || !isfinite(pos.z)) return 0;
    return 1;
}

/* 1 = plausible, 0 = stale/invalid, -1 = local player unavailable. */
static int camera_near_local(uint64_t c) {
    if (!camera_validate(c)) return 0;
    uint64_t local_tr = 0;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    for (int i = 0; i < g_ncache; ++i) {
        if (g_cache[i].local) { local_tr = g_cache[i].tr; break; }
    }
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    float lp[3], cp[3];
    if (!PL(local_tr) || !rr_read(local_tr + RR_OFF_CTM_X, lp, sizeof(lp))) return -1;
    if (!rr_read(c + RR_OFF_CAM_POS, cp, sizeof(cp))) return 0;
    float x = cp[0]-lp[0], y = cp[1]-lp[1], z = cp[2]-lp[2];
    return x*x + y*y + z*z < 30.0f*30.0f;
}

/* Class discovery. */

static int ascii_at(uint64_t ptr, char* out, size_t n) {
    out[0] = 0;
    if (!PL(ptr)) return 0;
    static const size_t tries[] = { 96, 64, 32, 16, 8 };
    char tmp[96];
    int ok = 0;
    for (size_t t = 0; t < sizeof(tries) / sizeof(tries[0]); t++)
        if (rr_read(ptr, tmp, tries[t])) { ok = 1; break; }
    if (!ok) return 0;
    size_t i = 0;
    while (i + 1 < sizeof(tmp) && i + 1 < n && tmp[i]) {
        unsigned char c = (unsigned char)tmp[i];
        if (c < 32 || c > 126) return 0;
        out[i++] = tmp[i];
    }
    out[i] = 0;
    return i > 0;
}

/* UnityPlayer's GOM and native component layout are build-specific. Treat the
 * dump as a hint: bound every walk and verify all managed types and links. */
#define RR_UNITY_GOM_RVA 0x2277BB8u
typedef struct { uint64_t world, battle, camera, battle_model, views; } ENTRY_ROOTS;

static uint64_t entry_component(uint64_t object) {
    uint64_t array = rr_u64(object + 0x20);
    int count = rr_i32(object + 0x30);
    if (!PL(array) || count < 1 || count > 256) return 0;
    for (int i = 0; i < count; ++i) {
        uint64_t native = rr_u64(array + (uint64_t)i * 0x10 + 8);
        if (!PL(native)) continue;
        uint64_t handle = rr_u64(native + 0x18) & ~7ULL;
        uint64_t managed = PL(handle) ? rr_u64(handle) : 0;
        if (u_is(managed, "UnityEntry")) return managed;
        managed = rr_u64(native + 0x28);
        if (u_is(managed, "UnityEntry")) return managed;
    }
    return 0;
}

/* Cached GameObjectManager pointer and its dynamic discovery. */
static uint64_t g_gom = 0;

static int gom_node_named(uint64_t gom, unsigned off) {
    uint64_t node = rr_u64(gom + off);
    uint64_t end = rr_u64(gom + off - 8);
    for (int n = 0; n < 4 && PL(node) && node != end; ++n) {
        uint64_t object = rr_u64(node + 0x10);
        char name[64] = {0};
        if (PL(object) && ascii_at(rr_u64(object + 0x50), name, sizeof(name))) return 1;
        uint64_t next = rr_u64(node + 8);
        if (!PL(next) || next == node) break;
        node = next;
    }
    return 0;
}

static int gom_lists_ok(uint64_t gom) {
    return gom_node_named(gom, 0x18) || gom_node_named(gom, 0x28) || gom_node_named(gom, 0x08);
}

static uint64_t find_gom_dynamic(uint64_t module) {
    uint8_t dos[0x40];
    if (!rr_read(module, dos, sizeof(dos))) return 0;
    int32_t e = 0;
    memcpy(&e, dos + 0x3C, 4);
    if (e <= 0 || e > 0x1000) return 0;
    uint16_t nsec = 0, opt = 0;
    rr_read(module + (uint64_t)e + 6, &nsec, 2);
    rr_read(module + (uint64_t)e + 0x14, &opt, 2);
    uint64_t sec = module + (uint64_t)e + 24 + opt;
    static uint8_t buf[0x10000];
    for (int i = 0; i < nsec && i < 96; ++i) {
        uint8_t sh[40];
        if (!rr_read(sec + (uint64_t)i * 40, sh, sizeof(sh))) break;
        uint32_t vsize = 0, vaddr = 0, chars = 0;
        memcpy(&vsize, sh + 8, 4);
        memcpy(&vaddr, sh + 12, 4);
        memcpy(&chars, sh + 36, 4);
        if (!(chars & 0x80000000u)) continue;          /* writable only */
        if (vsize == 0 || vsize > 0x2000000u) continue;
        for (uint64_t off = 0; off + 8 <= vsize; off += sizeof(buf)) {
            size_t n = (size_t)((vsize - off) < sizeof(buf) ? (vsize - off) : sizeof(buf));
            if (!rr_read(module + vaddr + off, buf, n)) continue;
            for (size_t k = 0; k + 8 <= n; k += 8) {
                uint64_t v = 0;
                memcpy(&v, buf + k, 8);
                if (!PL(v) || (v & 7)) continue;
                if (gom_lists_ok(v)) return v;
            }
        }
    }
    return 0;
}

static uint64_t object_component_class_named(uint64_t object, const char* want) {
    if (!PL(object)) return 0;
    for (uint32_t off = 0x10; off <= 0x80; off += 8) {
        uint64_t v = rr_u64(object + off);
        if (!PL(v)) continue;
        if (u_is(v, want)) return v;
        uint64_t inner = rr_u64(v + 0x10);
        if (PL(inner) && u_is(inner, want)) return inner;
    }
    return 0;
}

/* Same as entry_component(), but for any managed component type. The scene
 * updaters (BattleEntitiesUpdater / BattleAimTargetUpdater) are MonoBehaviours
 * in the GOM list; reading them there is bounded and needs no heap-region VAD
 * walk, which is empty on the mapped-driver transport (status reg=0). */
static uint64_t gom_component_named(uint64_t object, const char* want) {
    if (!PL(object) || !want || !want[0]) return 0;
    uint64_t array = rr_u64(object + 0x20);
    int count = rr_i32(object + 0x30);
    if (PL(array) && count > 0 && count <= 256) {
        for (int i = 0; i < count; ++i) {
            uint64_t native = rr_u64(array + (uint64_t)i * 0x10 + 8);
            if (!PL(native)) continue;
            uint64_t handle = rr_u64(native + 0x18) & ~7ULL;
            uint64_t managed = PL(handle) ? rr_u64(handle) : 0;
            if (PL(managed) && class_name_contains(u_klass(managed), want)) return managed;
            managed = rr_u64(native + 0x28);
            if (PL(managed) && class_name_contains(u_klass(managed), want)) return managed;
        }
    }
    for (uint32_t off = 0x10; off <= 0x80; off += 8) {
        uint64_t v = rr_u64(object + off);
        if (!PL(v) || !class_name_contains(u_klass(v), want)) continue;
        return v;
    }
    return 0;
}

/* Walk the GameObjectManager lists once. Bounded by the same limits as
 * entry_roots_gom(); the lists are small on this build. */
static int gom_collect_components(const char* want, uint64_t* out, int cap) {
    const uint64_t gom = g_gom;
    int n = 0;
    if (!PL(gom) || !want || !out || cap <= 0) return 0;
    const unsigned lists[] = { 0x18, 0x28, 0x08, 0x20, 0x30 };
    for (unsigned l = 0; l < sizeof(lists) / sizeof(lists[0]) && n < cap; ++l) {
        uint64_t node = rr_u64(gom + lists[l]);
        const uint64_t end = rr_u64(gom + lists[l] - 8);
        for (int k = 0; PL(node) && node != end && k < 256 && n < cap; ++k) {
            uint64_t object = rr_u64(node + 0x10);
            if (PL(object)) {
                uint64_t array = rr_u64(object + 0x20);
                int count = rr_i32(object + 0x30);
                if (PL(array) && count > 0 && count <= 256) {
                    for (int i = 0; i < count && n < cap; ++i) {
                        uint64_t native = rr_u64(array + (uint64_t)i * 0x10 + 8);
                        if (!PL(native)) continue;
                        uint64_t handle = rr_u64(native + 0x18) & ~7ULL;
                        uint64_t managed = PL(handle) ? rr_u64(handle) : 0;
                        if (!PL(managed)) managed = rr_u64(native + 0x28);
                        if (PL(managed) && class_name_contains(u_klass(managed), want)) {
                            int dup = 0;
                            for (int j = 0; j < n; ++j) if (out[j] == managed) { dup = 1; break; }
                            if (!dup) out[n++] = managed;
                        }
                    }
                }
                for (uint32_t off = 0x10; off <= 0x80 && n < cap; off += 8) {
                    uint64_t v = rr_u64(object + off);
                    if (!PL(v) || !class_name_contains(u_klass(v), want)) continue;
                    int dup = 0;
                    for (int j = 0; j < n; ++j) if (out[j] == v) { dup = 1; break; }
                    if (!dup) out[n++] = v;
                }
            }
            uint64_t next = rr_u64(node + 8);
            if (!PL(next) || next == node) break;
            node = next;
        }
    }
    return n;
}

static uint64_t gom_find_component(const char* want) {
    const uint64_t gom = g_gom;
    if (!PL(gom) || !want || !want[0]) return 0;
    const unsigned lists[] = { 0x18, 0x28, 0x08, 0x20, 0x30 };
    for (unsigned l = 0; l < sizeof(lists) / sizeof(lists[0]); ++l) {
        uint64_t node = rr_u64(gom + lists[l]);
        const uint64_t end = rr_u64(gom + lists[l] - 8);
        for (int n = 0; PL(node) && node != end && n < 256; ++n) {
            uint64_t object = rr_u64(node + 0x10);
            if (PL(object)) {
                uint64_t found = gom_component_named(object, want);
                if (PL(found)) return found;
            }
            uint64_t next = rr_u64(node + 8);
            if (!PL(next) || next == node) break;
            node = next;
        }
    }
    return 0;
}

static int entry_roots_gom(ENTRY_ROOTS* roots) {
    uint64_t module = 0; uint32_t size = 0;
    memset(roots, 0, sizeof(*roots));
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &module, &size)) { dlog("[gom] no engine"); return 0; }

    if (!PL(g_gom)) {
        uint64_t fixed = (size > RR_UNITY_GOM_RVA + 8) ? rr_u64(module + RR_UNITY_GOM_RVA) : 0;
        if (PL(fixed) && gom_lists_ok(fixed)) g_gom = fixed;
        else g_gom = find_gom_dynamic(module);
    }
    uint64_t gom = g_gom;
    if (!PL(gom)) { dlog("[gom] manager unresolved"); return 0; }

    /* Live shape (2026-12-12): the object list is a node chain whose nodes
     * carry the managed object at +0x10, the name string at +0x50 and the
     * links at +0x00/+0x08. The entry object is not always *named*
     * "UnityEntry" (the active one often is not), so accept it by component
     * class as well, and accept the game pointer whether it hangs off the
     * entry object or the component. */
    const unsigned lists[] = { 0x18, 0x28, 0x08, 0x20, 0x30 };
    int seen = 0, named = 0;
    for (unsigned l = 0; l < sizeof(lists)/sizeof(lists[0]); ++l) {
        uint64_t node = rr_u64(gom + lists[l]);
        uint64_t end  = rr_u64(gom + lists[l] - 8);
        for (int n = 0; PL(node) && node != end && n < 96; ++n) {
            uint64_t object = rr_u64(node + 0x10);
            seen++;
            if (!PL(object)) { node = rr_u64(node + 8); if (!node) break; continue; }
            char name[64] = {0};
            ascii_at(rr_u64(object + 0x50), name, sizeof(name));
            int is_entry = (name[0] && !strcmp(name, "UnityEntry"));
            uint64_t entry = is_entry ? entry_component(object) : object_component_class_named(object, "UnityEntry");
            if (!entry && !is_entry) { node = rr_u64(node + 8); if (!node) break; continue; }
            if (is_entry) named++;
            uint64_t game = PL(entry) ? rr_u64(entry + RR_OFF_ENTRY_GAME) : 0;
            if (!u_is(game, "Game")) {
                /* fall back: some builds hang _game off the object itself */
                uint64_t g2 = rr_u64(object + RR_OFF_ENTRY_GAME);
                if (u_is(g2, "Game")) game = g2;
            }
            if (!u_is(game, "Game")) { node = rr_u64(node + 8); if (!node) break; continue; }
            g_game = game;
            uint64_t model = rr_u64(game + RR_OFF_GAME_MODEL);
            if (!u_is(model, "GameModel")) { node = rr_u64(node + 8); if (!node) break; continue; }
            uint64_t battle_model = rr_u64(model + RR_OFF_GAME_BATTLE);
            if (!u_is(battle_model, "BattleModel")) { node = rr_u64(node + 8); if (!node) break; continue; }
            /* Direct world slot first (verified 0x518 in this build), then the
             * legacy entities hop. */
            uint64_t world = rr_u64(battle_model + RR_OFF_BATTLE_WORLD_B);
            /* Keep the scene container even when the direct world slot was
             * used: the character-view dictionary and the native rig walk hang
             * off BattleEntitiesModel, and a zero g_battle disabled both
             * (live rig-probe: views=0, mapped=0, skeleton fell back). */
            uint64_t battle = rr_u64(battle_model + RR_OFF_BATTLE_ENTITIES);
            if (!class_name_contains(u_klass(battle), "BattleEntitiesModel")) {
                /* The slot holds an interface implementation whose leaf name
                 * may be a proxy; accept it when its own world link matches. */
                uint64_t linked = PL(battle) ? rr_u64(battle + RR_OFF_BATTLE_WORLD) : 0;
                if (!PL(linked) || (PL(world) && linked != world)) battle = 0;
            }
            {
                char ng[48] = {0}, nm[48] = {0}, nb[48] = {0}, nw[48] = {0};
                if (PL(game)) u_class_name(rr_u64(game), ng, sizeof ng);
                if (PL(model)) u_class_name(rr_u64(model), nm, sizeof nm);
                if (PL(battle_model)) u_class_name(rr_u64(battle_model), nb, sizeof nb);
                if (PL(world)) u_class_name(rr_u64(world), nw, sizeof nw);
                dlog("[gom] hop obj='%s' game=0x%llx'%s' model=0x%llx'%s' bm=0x%llx'%s' w=0x%llx'%s'",
                     name, (unsigned long long)game, ng, (unsigned long long)model, nm,
                     (unsigned long long)battle_model, nb, (unsigned long long)world, nw);
            }
            if (!u_is(world, "WorldEntitiesModel") && battle)
                world = rr_u64(battle + RR_OFF_BATTLE_WORLD);
            if (!u_is(world, "WorldEntitiesModel")) { node = rr_u64(node + 8); if (!node) break; continue; }
            roots->world = world;
            roots->battle = battle;
            roots->battle_model = battle_model;
            uint64_t camera = rr_u64(battle_model + RR_OFF_BATTLE_CAMERA);
            if (camera_validate(camera)) roots->camera = camera;
            dlog("[gom] ok node=%llx obj='%s' game=%llx model=%llx bm=%llx world=%llx",
                 (unsigned long long)node, name, (unsigned long long)game,
                 (unsigned long long)model, (unsigned long long)battle_model,
                 (unsigned long long)world);
            return 1;
        }
    }
    dlog("[gom] no entry seen=%d named=%d gom=%llx", seen, named, (unsigned long long)gom);
    return 0;
}

/* Diagnostic: dump the area around the fixed GameObjectManager RVA and probe
 * whether nearby pointers look like GOM list nodes (managed class GameObject). */
void game_gom_list_diag(FILE* f) {
    if (!f) return;
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) { fprintf(f, "no engine\n"); return; }
    static const unsigned rvas[2] = { 0x22309A0u, 0x22309A8u };
    for (int r = 0; r < 2; ++r) {
        uint64_t g = rr_u64(up + rvas[r]);
        fprintf(f, "manager[0x%X]=0x%llX\n", rvas[r], (unsigned long long)g);
        if (!PL(g)) continue;
        uint8_t hdr[0x60];
        if (!rr_read(g, hdr, sizeof(hdr))) { fprintf(f, " manager read failed\n"); continue; }
        for (int o = 0; o < 0x60; o += 8) {
            uint64_t v = 0;
            memcpy(&v, hdr + o, 8);
            fprintf(f, " m[%02X]=0x%llX", o, (unsigned long long)v);
            if (PL(v) && (v & 7) == 0) {
                char cn[96] = {0};
                uint64_t cls = rr_u64(v);
                if (PL(cls)) u_class_name(cls, cn, sizeof(cn));
                fprintf(f, " class='%s'", cn);
            }
            fputc('\n', f);
        }
        uint64_t data = rr_u64(g + 0x18);
        fprintf(f, " data=0x%llX\n", (unsigned long long)data);
        if (!PL(data)) continue;
        for (int i = 0; i < 8; ++i) {
            uint64_t obj = rr_u64(data + (uint64_t)i * 8);
            char cn[96] = {0}, nm[64] = {0};
            uint64_t cls = PL(obj) ? rr_u64(obj) : 0;
            if (PL(cls)) u_class_name(cls, cn, sizeof(cn));
            if (PL(obj)) ascii_at(rr_u64(obj + 0x50), nm, sizeof(nm));
            fprintf(f, "  elem[%d]=0x%llX class='%s' name='%s'\n", i,
                    (unsigned long long)obj, cn, nm);
        }
    }
}

/* The root at UnityPlayer+0x2230768 is a hash table from a type key to a
 * circular list of instances: [root] = entries, [root+8] = mask, entry stride
 * 0x18 with key at +8 and list sentinel at +0x10; a node has next at +8 and the
 * object at +0x10. Enumerating it finds a class instance without the
 * GameObjectManager and without calling engine code. */
static uint64_t typeinfo_find(const char* want, FILE* f) {
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) return 0;
    uint64_t root = rr_u64(up + 0x2230768ULL);
    if (!PL(root)) return 0;
    uint64_t entries = rr_u64(root);
    uint32_t mask = rr_u32(root + 8);
    if (f) fprintf(f, "typeinfo root=0x%llX entries=0x%llX mask=0x%X\n",
                   (unsigned long long)root, (unsigned long long)entries, mask);
    if (!PL(entries) || mask == 0 || mask > 0x40000) return 0;
    uint64_t cap = (uint64_t)mask + 1;
    uint64_t bytes = cap * 0x18ULL;
    static uint8_t buf[0x10000];
    int checked = 0;
    for (uint64_t off = 0; off < bytes; off += sizeof(buf)) {
        size_t n = (size_t)((bytes - off) < sizeof(buf) ? (bytes - off) : sizeof(buf));
        n -= n % 0x18;
        if (n < 0x18) break;
        if (!rr_read(entries + off, buf, n)) continue;
        for (size_t i = 0; i + 0x18 <= n; i += 0x18) {
            uint32_t key = 0;
            memcpy(&key, buf + i + 8, 4);
            if (key == 0xFFFFFFFFu) continue;
            uint64_t value = 0;
            memcpy(&value, buf + i + 0x10, 8);
            if (!PL(value)) continue;
            uint64_t node = rr_u64(value + 8);
            if (!PL(node) || node == value) continue;
            for (int step = 0; step < 64 && PL(node) && node != value; ++step) {
                uint64_t payload = rr_u64(node + 0x10);
                if (PL(payload)) {
                    uint64_t cls = rr_u64(payload);
                    char cn[96] = {0};
                    if (PL(cls)) u_class_name(cls, cn, sizeof(cn));
                    if (f && checked <= 40) {
                        char nm[64] = {0};
                        ascii_at(rr_u64(payload + 0x50), nm, sizeof(nm));
                        fprintf(f, "  entry key=%u payload=0x%llX class='%s' name='%s'\n",
                                key, (unsigned long long)payload, cn, nm);
                    }
                    ++checked;
                    if (PL(cls) && class_named(cls, want)) {
                        if (f) fprintf(f, "typeinfo hit key=%u sentinel=0x%llX object=0x%llX\n",
                                       key, (unsigned long long)value,
                                       (unsigned long long)payload);
                        return payload;
                    }
                }
                uint64_t next = rr_u64(node + 8);
                if (!PL(next) || next == node) break;
                node = next;
            }
        }
    }
    if (f) fprintf(f, "typeinfo no hit for '%s' (%d payloads checked)\n", want, checked);
    return 0;
}

static uint64_t typeinfo_find_named(const char* want, FILE* f) {
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) return 0;
    uint64_t root = rr_u64(up + 0x2230768ULL);
    if (!PL(root)) return 0;
    uint64_t entries = rr_u64(root);
    uint32_t mask = rr_u32(root + 8);
    if (!PL(entries) || mask == 0 || mask > 0x40000) return 0;
    uint64_t cap = (uint64_t)mask + 1;
    uint64_t bytes = cap * 0x18ULL;
    static uint8_t buf[0x10000];
    for (uint64_t off = 0; off < bytes; off += sizeof(buf)) {
        size_t n = (size_t)((bytes - off) < sizeof(buf) ? (bytes - off) : sizeof(buf));
        n -= n % 0x18;
        if (n < 0x18) break;
        if (!rr_read(entries + off, buf, n)) continue;
        for (size_t i = 0; i + 0x18 <= n; i += 0x18) {
            uint32_t key = 0;
            memcpy(&key, buf + i + 8, 4);
            if (key == 0xFFFFFFFFu) continue;
            uint64_t value = 0;
            memcpy(&value, buf + i + 0x10, 8);
            if (!PL(value)) continue;
            uint64_t node = rr_u64(value + 8);
            for (int step = 0; step < 64 && PL(node) && node != value; ++step) {
                uint64_t payload = rr_u64(node + 0x10);
                if (PL(payload)) {
                    char nm[64] = {0};
                    if (ascii_at(rr_u64(payload + 0x50), nm, sizeof(nm)) &&
                        strstr(nm, want)) {
                        if (f) fprintf(f, "named hit key=%u payload=0x%llX name='%s'\n",
                                       key, (unsigned long long)payload, nm);
                        return payload;
                    }
                }
                uint64_t next = rr_u64(node + 8);
                if (!PL(next) || next == node) break;
                node = next;
            }
        }
    }
    return 0;
}

void game_objlist_diag(FILE* f) {
    if (!f) return;
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) { fprintf(f, "no engine\n"); return; }
    uint64_t root = rr_u64(up + 0x2230768ULL);
    if (!PL(root)) { fprintf(f, "no root\n"); return; }
    uint64_t entries = rr_u64(root);
    uint32_t mask = rr_u32(root + 8);
    fprintf(f, "root=0x%llX entries=0x%llX mask=0x%X\n",
            (unsigned long long)root, (unsigned long long)entries, mask);
    if (!PL(entries) || mask == 0 || mask > 0x40000) return;
    uint64_t cap = (uint64_t)mask + 1;
    uint64_t bytes = cap * 0x18ULL;
    static uint8_t buf[0x10000];
    int lines = 0;
    for (uint64_t off = 0; off < bytes && lines < 20000; off += sizeof(buf)) {
        size_t n = (size_t)((bytes - off) < sizeof(buf) ? (bytes - off) : sizeof(buf));
        n -= n % 0x18;
        if (n < 0x18) break;
        if (!rr_read(entries + off, buf, n)) continue;
        for (size_t i = 0; i + 0x18 <= n && lines < 20000; i += 0x18) {
            uint32_t key = 0;
            memcpy(&key, buf + i + 8, 4);
            if (key == 0xFFFFFFFFu) continue;
            uint64_t value = 0;
            memcpy(&value, buf + i + 0x10, 8);
            if (!PL(value)) continue;
            uint64_t node = rr_u64(value + 8);
            for (int step = 0; step < 64 && PL(node) && node != value && lines < 20000; ++step) {
                uint64_t payload = rr_u64(node + 0x10);
                if (PL(payload)) {
                    char nm[64] = {0}, cn[96] = {0};
                    ascii_at(rr_u64(payload + 0x50), nm, sizeof(nm));
                    uint64_t cls = rr_u64(payload);
                    if (PL(cls)) u_class_name(cls, cn, sizeof(cn));
                    fprintf(f, "key=%u obj=0x%llX class='%s' name='%s'\n",
                            key, (unsigned long long)payload, cn, nm);
                    ++lines;
                }
                uint64_t next = rr_u64(node + 8);
                if (!PL(next) || next == node) break;
                node = next;
            }
        }
    }
    fprintf(f, "total %d\n", lines);
}

static uint64_t resolve_named_class(const char* name, const char* field);
static uint64_t find_instance_of(uint64_t klass, unsigned want_off,
                                 const char* want_field_class);
static uint64_t gom_entry(void);

void game_chain_diag(FILE* f) {
    if (!f) return;
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) { fprintf(f, "no engine\n"); return; }
    find_heap_regions();
    fprintf(f, "regions enumerated\n");
    uint64_t root = rr_u64(up + 0x2230768ULL);
    fprintf(f, "root=0x%llX\n", (unsigned long long)root);
    fprintf(f, "gom_entry=0x%llX\n", (unsigned long long)gom_entry());
    if (!PL(root)) return;
    uint64_t ue = typeinfo_find("UnityEntry", f);
    if (!PL(ue)) {
        uint64_t named = typeinfo_find_named("UnityEntry", f);
        if (PL(named)) fprintf(f, "named UnityEntry object=0x%llX\n",
                               (unsigned long long)named);
        uint64_t klass = resolve_named_class("UnityEntry", "_game");
        fprintf(f, "resolved UnityEntry class=0x%llX\n", (unsigned long long)klass);
        if (PL(klass)) {
            uint64_t inst = find_instance_of(klass, 0x28, "Game");
            fprintf(f, "scanned UnityEntry instance=0x%llX\n", (unsigned long long)inst);
            if (PL(inst)) {
                uint64_t game = rr_u64(inst + 0x28);
                uint64_t model = 0;
                for (int offi = 0; offi < 2 && !PL(model); ++offi) {
                    unsigned off = offi ? 0xD8u : 0xD0u;
                    uint64_t cand = PL(game) ? rr_u64(game + off) : 0;
                    if (PL(cand) && class_named(rr_u64(cand), "GameModel")) model = cand;
                }
                uint64_t bm = PL(model) ? rr_u64(model + 0x10ULL) : 0;
                uint64_t be = PL(bm) ? rr_u64(bm + 0x90ULL) : 0;
                uint64_t w1 = PL(be) ? rr_u64(be + 0x60ULL) : 0;
                uint64_t w2 = PL(bm) ? rr_u64(bm + RR_OFF_BATTLE_WORLD_B) : 0;
                char cm[128] = {0}, cb[128] = {0}, ce[128] = {0};
                char cw1[128] = {0}, cw2[128] = {0};
                if (PL(model)) u_class_name(rr_u64(model), cm, sizeof(cm));
                if (PL(bm)) u_class_name(rr_u64(bm), cb, sizeof(cb));
                if (PL(be)) u_class_name(rr_u64(be), ce, sizeof(ce));
                if (PL(w1)) u_class_name(rr_u64(w1), cw1, sizeof(cw1));
                if (PL(w2)) u_class_name(rr_u64(w2), cw2, sizeof(cw2));
                fprintf(f, "class chain game=0x%llX model=0x%llX '%s' bm=0x%llX '%s' "
                           "be=0x%llX '%s' w60=0x%llX '%s' w510=0x%llX '%s'\n",
                        (unsigned long long)game, (unsigned long long)model, cm,
                        (unsigned long long)bm, cb, (unsigned long long)be, ce,
                        (unsigned long long)w1, cw1, (unsigned long long)w2, cw2);
                if (PL(w1) && class_named(rr_u64(w1), "WorldEntitiesModel"))
                    fprintf(f, "CHAIN OK world=0x%llX (be+0x60)\n", (unsigned long long)w1);
                else if (PL(w2) && class_named(rr_u64(w2), "WorldEntitiesModel"))
                    fprintf(f, "CHAIN OK world=0x%llX (bm+0x518)\n", (unsigned long long)w2);
            }
        }
    }
    if (PL(ue)) {
        uint64_t game = rr_u64(ue + RR_OFF_ENTRY_GAME);
        uint64_t model = PL(game) ? rr_u64(game + RR_OFF_GAME_MODEL) : 0;
        uint64_t bm = PL(model) ? rr_u64(model + RR_OFF_GAME_BATTLE) : 0;
        uint64_t be = PL(bm) ? rr_u64(bm + RR_OFF_BATTLE_ENTITIES) : 0;
        uint64_t w1 = PL(be) ? rr_u64(be + RR_OFF_BATTLE_WORLD) : 0;
        uint64_t w2 = PL(bm) ? rr_u64(bm + RR_OFF_BATTLE_WORLD_B) : 0;
        char cm[128] = {0}, cb[128] = {0}, ce[128] = {0}, cw1[128] = {0}, cw2[128] = {0};
        if (PL(model)) u_class_name(rr_u64(model), cm, sizeof(cm));
        if (PL(bm)) u_class_name(rr_u64(bm), cb, sizeof(cb));
        if (PL(be)) u_class_name(rr_u64(be), ce, sizeof(ce));
        if (PL(w1)) u_class_name(rr_u64(w1), cw1, sizeof(cw1));
        if (PL(w2)) u_class_name(rr_u64(w2), cw2, sizeof(cw2));
        fprintf(f, "chain ue=0x%llX game=0x%llX model=0x%llX '%s' bm=0x%llX '%s' "
                   "be=0x%llX '%s' w60=0x%llX '%s' w510=0x%llX '%s'\n",
                (unsigned long long)ue, (unsigned long long)game,
                (unsigned long long)model, cm, (unsigned long long)bm, cb,
                (unsigned long long)be, ce, (unsigned long long)w1, cw1,
                (unsigned long long)w2, cw2);
    }
    uint64_t cand[2] = { rr_u64(root + 0xD0ULL), rr_u64(root + 0xD8ULL) };
    for (int i = 0; i < 2; ++i) {
        uint64_t g = cand[i];
        char nm[128] = {0};
        if (PL(g)) u_class_name(rr_u64(g), nm, sizeof(nm));
        fprintf(f, "cand%d=0x%llX class='%s'\n", i, (unsigned long long)g, nm);
        if (!PL(g)) continue;
        uint64_t model = 0;
        if (!strcmp(nm, "Game")) model = rr_u64(g + 0xD8ULL);
        else model = g;
        char mm[128] = {0};
        if (PL(model)) u_class_name(rr_u64(model), mm, sizeof(mm));
        fprintf(f, "  model=0x%llX '%s'\n", (unsigned long long)model, mm);
        if (!PL(model)) continue;
        uint64_t battle = rr_u64(model + 0x10ULL);
        char bm[128] = {0};
        if (PL(battle)) u_class_name(rr_u64(battle), bm, sizeof(bm));
        uint64_t be = PL(battle) ? rr_u64(battle + 0x90ULL) : 0;
        char ben[128] = {0};
        if (PL(be)) u_class_name(rr_u64(be), ben, sizeof(ben));
        uint64_t w1 = PL(be) ? rr_u64(be + 0x60ULL) : 0;
        uint64_t w2 = PL(battle) ? rr_u64(battle + RR_OFF_BATTLE_WORLD_B) : 0;
        char nw1[128] = {0}, nw2[128] = {0};
        if (PL(w1)) u_class_name(rr_u64(w1), nw1, sizeof(nw1));
        if (PL(w2)) u_class_name(rr_u64(w2), nw2, sizeof(nw2));
        fprintf(f, "  battle=0x%llX '%s' be=0x%llX '%s' w60=0x%llX '%s' w510=0x%llX '%s'\n",
                (unsigned long long)battle, bm, (unsigned long long)be, ben,
                (unsigned long long)w1, nw1, (unsigned long long)w2, nw2);
    }
}

void game_gom_diag(FILE* f) {
    if (!f) return;
    uint64_t module = 0; uint32_t size = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &module, &size)) { fprintf(f, "no engine\n"); return; }
    fprintf(f, "module=0x%llX size=0x%X fixed_rva=0x%X\n",
            (unsigned long long)module, size, RR_UNITY_GOM_RVA);
    uint64_t center = module + RR_UNITY_GOM_RVA;
    uint64_t base = center - 0x100;
    uint8_t raw[0x200];
    if (!rr_read(base, raw, sizeof(raw))) { fprintf(f, "read failed\n"); return; }
    for (int i = 0; i < (int)(0x200 / 8); ++i) {
        uint64_t v = 0;
        memcpy(&v, raw + i * 8, 8);
        uint64_t addr = base + (uint64_t)i * 8;
        fprintf(f, "[%+04llX] 0x%016llX", (long long)(addr - center), (unsigned long long)v);
        if (PL(v) && (v & 7) == 0) {
            uint64_t obj = rr_u64(v + 0x10);
            char nm[96] = {0};
            uint64_t cls = PL(obj) ? rr_u64(obj) : 0;
            if (PL(cls)) u_class_name(cls, nm, sizeof(nm));
            fprintf(f, "  obj=0x%llX class='%s'", (unsigned long long)obj, nm);
            if (nm[0] && !strcmp(nm, "GameObject")) {
                for (int off = 0x48; off <= 0x60; off += 8) {
                    uint64_t s = rr_u64(obj + off);
                    char txt[64] = {0};
                    if (PL(s) && u_string(s, txt, sizeof(txt)) > 0)
                        fprintf(f, " name@%X='%s'", off, txt);
                }
            }
        }
        fputc('\n', f);
    }

    /* The .data global at the fixed RVA may still point at the manager even if
     * the RVA shifted: dump the pointed-to structure and probe each qword as a
     * possible intrusive-list node. */
    uint64_t gom = rr_u64(module + RR_UNITY_GOM_RVA);
    fprintf(f, "gom_ptr=0x%llX\n", (unsigned long long)gom);
    if (PL(gom)) {
        uint8_t g[0x100];
        if (rr_read(gom, g, sizeof(g))) {
            for (int i = 0; i < (int)(sizeof(g) / 8); ++i) {
                uint64_t v = 0;
                memcpy(&v, g + i * 8, 8);
                fprintf(f, "  gom[%+03X] 0x%016llX", i * 8, (unsigned long long)v);
                if (PL(v) && (v & 7) == 0) {
                    uint64_t obj = rr_u64(v + 0x10);
                    char nm[96] = {0};
                    uint64_t cls = PL(obj) ? rr_u64(obj) : 0;
                    if (PL(cls)) u_class_name(cls, nm, sizeof(nm));
                    fprintf(f, "  node_obj=0x%llX class='%s'",
                            (unsigned long long)obj, nm);
                    if (nm[0] && !strcmp(nm, "GameObject")) {
                        for (int off = 0x40; off <= 0x68; off += 8) {
                            uint64_t s = rr_u64(obj + off);
                            char txt[64] = {0};
                            if (PL(s) && u_string(s, txt, sizeof(txt)) > 0)
                                fprintf(f, " name@%X='%s'", off, txt);
                        }
                    }
                }
                fputc('\n', f);
            }
        }

        uint64_t nodes[4] = { rr_u64(gom + 0x18), rr_u64(gom + 0x20),
                              rr_u64(gom + 0x30), rr_u64(gom + 0x60) };
        for (int ni = 0; ni < 4; ++ni) {
            uint64_t nd = nodes[ni];
            if (!PL(nd)) continue;
            uint8_t nb[0x40];
            if (!rr_read(nd, nb, sizeof(nb))) continue;
            fprintf(f, "node[0x%llX]:\n", (unsigned long long)nd);
            for (int i = 0; i < 8; ++i) {
                uint64_t w = 0;
                memcpy(&w, nb + i * 8, 8);
                char cn[96] = {0};
                if (PL(w)) {
                    uint64_t cls = rr_u64(w);
                    if (PL(cls)) u_class_name(cls, cn, sizeof(cn));
                }
                fprintf(f, "   [%02X] 0x%016llX class='%s'\n", i * 8,
                        (unsigned long long)w, cn);
            }
        }

        /* Validate statically-ranked writable globals as GameObject managers: a
         * candidate pointer whose structure holds a list whose node points at an
         * object of managed class GameObject. */
        FILE* cands = fopen("gomcands.txt", "r");
        if (cands) {
            char line[64];
            while (fgets(line, sizeof(line), cands)) {
                unsigned long long rva = strtoull(line, NULL, 0);
                if (!rva) continue;
                uint64_t v = rr_u64(module + rva);
                if (!PL(v) || (v & 7)) continue;
                uint8_t hdr[0x60];
                if (!rr_read(v, hdr, sizeof(hdr))) continue;
                for (int o = 0; o < 0x60; o += 8) {
                    uint64_t head = 0;
                    memcpy(&head, hdr + o, 8);
                    if (!PL(head) || (head & 7)) continue;
                    uint8_t nb[0x30];
                    if (!rr_read(head, nb, sizeof(nb))) continue;
                    for (int x = 0; x < 0x30; x += 8) {
                        uint64_t obj = 0;
                        memcpy(&obj, nb + x, 8);
                        if (!PL(obj) || (obj & 7)) continue;
                        uint64_t cls = rr_u64(obj);
                        char nm[96] = {0};
                        if (PL(cls)) u_class_name(cls, nm, sizeof(nm));
                        if (nm[0] && !strcmp(nm, "GameObject"))
                            fprintf(f, "HIT rva=0x%llX gom=0x%llX list_off=%X node=0x%llX obj_off=%X obj=0x%llX\n",
                                    rva, (unsigned long long)v, o,
                                    (unsigned long long)head, x, (unsigned long long)obj);
                    }
                }
            }
            fclose(cands);
        }

        /* Walk the strongest candidate list and try to read GameObject names,
         * which reveals the node->object and name offsets. */
        {
            uint64_t v = rr_u64(module + 0x22309A0);
            if (PL(v)) {
                fprintf(f, "walk gom=0x%llX\n", (unsigned long long)v);
                uint64_t node = rr_u64(v + 0x18);
                for (int k = 0; k < 64 && PL(node); ++k) {
                    uint8_t nb[0x30];
                    if (!rr_read(node, nb, sizeof(nb))) break;
                    uint64_t obj = 0;
                    memcpy(&obj, nb + 0x20, 8);
                    char nm[96] = {0};
                    if (PL(obj)) {
                        uint64_t cls = rr_u64(obj);
                        if (PL(cls)) u_class_name(cls, nm, sizeof(nm));
                    }
                    fprintf(f, " walk[%d] node=0x%llX obj=0x%llX class='%s'",
                            k, (unsigned long long)node, (unsigned long long)obj, nm);
                    if (PL(obj)) {
                        for (int off = 0x40; off <= 0x70; off += 8) {
                            uint64_t s = rr_u64(obj + off);
                            char txt[64] = {0};
                            if (PL(s) && u_string(s, txt, sizeof(txt)) > 0)
                                fprintf(f, " name@%X='%s'", off, txt);
                        }
                    }
                    fputc('\n', f);
                    uint64_t next = 0;
                    memcpy(&next, nb, 8);
                    if (!PL(next) || next == node) memcpy(&next, nb + 8, 8);
                    if (!PL(next) || next == node) break;
                    node = next;
                }
            }
        }

        /* Direct root chain from the supplied header:
         * GOM/Root + 0xD0 (or 0xD8) -> GameModel -> +0x10 BattleModel
         * -> +0x90 BattleEntities -> +0x60 (or BattleModel +0x518) World.
         * Try both modules: the offset may be a GameAssembly RVA. */
        {
            uint64_t ga = 0; uint32_t gasz = 0;
            rr_module("GameAssembly.dll", &ga, &gasz);
            uint64_t roots[2] = { PL(ga) ? rr_u64(ga + 0x2230768ULL) : 0,
                                  rr_u64(module + 0x2230768ULL) };
            const char* names[2] = { "GameAssembly", nx_join2("UnityPla","yer") };
            for (int r = 0; r < 2; ++r) {
                uint64_t root = roots[r];
                fprintf(f, "chain[%s] root=0x%llX\n", names[r], (unsigned long long)root);
                if (!PL(root)) continue;
                for (int a = 0; a < 2; ++a) {
                    uint64_t gm = rr_u64(root + (a ? 0xD8ULL : 0xD0ULL));
                    char nm[96] = {0};
                    if (PL(gm)) u_class_name(rr_u64(gm), nm, sizeof(nm));
                    fprintf(f, "  A%d gm=0x%llX class='%s'\n", a,
                            (unsigned long long)gm, nm);
                    if (!PL(gm)) continue;
                    uint64_t bm = rr_u64(gm + 0x10);
                    char nb[96] = {0};
                    if (PL(bm)) u_class_name(rr_u64(bm), nb, sizeof(nb));
                    uint64_t be = PL(bm) ? rr_u64(bm + 0x90) : 0;
                    char ne[96] = {0};
                    if (PL(be)) u_class_name(rr_u64(be), ne, sizeof(ne));
                    uint64_t w1 = PL(be) ? rr_u64(be + 0x60) : 0;
                    uint64_t w2 = PL(bm) ? rr_u64(bm + RR_OFF_BATTLE_WORLD_B) : 0;
                    char nw1[96] = {0}, nw2[96] = {0};
                    if (PL(w1)) u_class_name(rr_u64(w1), nw1, sizeof(nw1));
                    if (PL(w2)) u_class_name(rr_u64(w2), nw2, sizeof(nw2));
                    fprintf(f, "    bm=0x%llX '%s' be=0x%llX '%s' w60=0x%llX '%s' w510=0x%llX '%s'\n",
                            (unsigned long long)bm, nb, (unsigned long long)be, ne,
                            (unsigned long long)w1, nw1, (unsigned long long)w2, nw2);
                }
            }
        }

        /* Focused layout probe: walk the two GOM candidates assuming the object
         * pointer is at node+0x20, then try the UnityEntry component chain. */
        {
            static const unsigned rvas[2] = { 0x22309A0u, 0x22309A8u };
            for (int ri = 0; ri < 2; ++ri) {
                uint64_t g = rr_u64(module + rvas[ri]);
                fprintf(f, "probe rva=0x%X g=0x%llX\n", rvas[ri], (unsigned long long)g);
                if (!PL(g)) continue;
                uint64_t node = rr_u64(g + 0x18);
                fprintf(f, "  head=0x%llX\n", (unsigned long long)node);
                for (int k = 0; k < 8 && PL(node) && (node & 7) == 0; ++k) {
                    uint8_t nb[0x40];
                    if (!rr_read(node, nb, sizeof(nb))) break;
                    uint64_t obj = 0;
                    memcpy(&obj, nb + 0x20, 8);
                    char cn[96] = {0};
                    if (PL(obj)) {
                        uint64_t cls = rr_u64(obj);
                        if (PL(cls)) u_class_name(cls, cn, sizeof(cn));
                    }
                    fprintf(f, "   n%d node=0x%llX obj=0x%llX '%s'",
                            k, (unsigned long long)node, (unsigned long long)obj, cn);
                    if (PL(obj)) {
                        char an[64] = {0};
                        if (ascii_at(rr_u64(obj + 0x50), an, sizeof(an)))
                            fprintf(f, " native50='%s'", an);
                        uint64_t ue = entry_component(obj);
                        fprintf(f, " entry=0x%llX", (unsigned long long)ue);
                        if (PL(ue)) {
                            uint64_t game = rr_u64(ue + RR_OFF_ENTRY_GAME);
                            uint64_t model = PL(game) ? rr_u64(game + RR_OFF_GAME_MODEL) : 0;
                            uint64_t bm = PL(model) ? rr_u64(model + RR_OFF_GAME_BATTLE) : 0;
                            uint64_t be = PL(bm) ? rr_u64(bm + RR_OFF_BATTLE_ENTITIES) : 0;
                            uint64_t world = PL(be) ? rr_u64(be + RR_OFF_BATTLE_WORLD) : 0;
                            char w[96] = {0};
                            if (PL(world)) u_class_name(rr_u64(world), w, sizeof(w));
                            fprintf(f, " game=0x%llX model=0x%llX bm=0x%llX be=0x%llX world=0x%llX '%s'",
                                    (unsigned long long)game, (unsigned long long)model,
                                    (unsigned long long)bm, (unsigned long long)be,
                                    (unsigned long long)world, w);
                        }
                    }
                    fputc('\n', f);
                    uint64_t next = 0;
                    memcpy(&next, nb + 8, 8);
                    if (!PL(next) || next == node) memcpy(&next, nb + 0x10, 8);
                    if (!PL(next) || next == node) break;
                    node = next;
                }
            }
        }

        /* Layout probe: which node qword points to another node, and what the
         * GameObject's component container looks like. */
        {
            uint64_t g = rr_u64(module + 0x22309A0u);
            uint64_t head = PL(g) ? rr_u64(g + 0x18) : 0;
            fprintf(f, "walkprobe g=0x%llX head=0x%llX\n",
                    (unsigned long long)g, (unsigned long long)head);
            uint8_t nb[0x40];
            if (PL(head) && rr_read(head, nb, sizeof(nb))) {
                for (int o = 0; o < 0x40; o += 8) {
                    uint64_t w = 0;
                    memcpy(&w, nb + o, 8);
                    fprintf(f, " nb[%02X]=0x%016llX", o, (unsigned long long)w);
                    if (PL(w) && (w & 7) == 0) {
                        uint64_t obj = rr_u64(w + 0x20);
                        char nm[96] = {0};
                        if (PL(obj)) {
                            uint64_t cls = rr_u64(obj);
                            if (PL(cls)) u_class_name(cls, nm, sizeof(nm));
                        }
                        if (nm[0] && !strcmp(nm, "GameObject"))
                            fprintf(f, " NODE obj=0x%llX", (unsigned long long)obj);
                    }
                    fputc('\n', f);
                }
                uint64_t obj = 0;
                memcpy(&obj, nb + 0x20, 8);
                if (PL(obj)) {
                    fprintf(f, "object 0x%llX ptr fields:\n", (unsigned long long)obj);
                    uint8_t ob[0x90];
                    if (rr_read(obj, ob, sizeof(ob))) {
                        for (int o = 0; o < 0x90; o += 8) {
                            uint64_t w = 0;
                            memcpy(&w, ob + o, 8);
                            if (!PL(w) || (w & 7)) continue;
                            char nm[96] = {0};
                            uint64_t cls = rr_u64(w);
                            if (PL(cls)) u_class_name(cls, nm, sizeof(nm));
                            fprintf(f, " obj[%02X]=0x%llX class='%s'",
                                    o, (unsigned long long)w, nm);
                            int cnt = rr_i32(w + 0x18);
                            uint64_t items = rr_u64(w + 0x10);
                            if (cnt > 0 && cnt < 64 && PL(items)) {
                                fprintf(f, " list cnt=%d", cnt);
                                for (int k = 0; k < 3 && k < cnt; ++k) {
                                    uint64_t it = rr_u64(items + 0x20 + (uint64_t)k * 8);
                                    char inm[96] = {0};
                                    uint64_t ic = PL(it) ? rr_u64(it) : 0;
                                    if (PL(ic)) u_class_name(ic, inm, sizeof(inm));
                                    fprintf(f, " [%d]0x%llX '%s'", k,
                                            (unsigned long long)it, inm);
                                }
                            }
                            int alen = rr_i32(w + 0x18);
                            uint64_t adata = rr_u64(w + 0x20);
                            if (alen > 0 && alen < 64 && PL(adata)) {
                                fprintf(f, " array len=%d", alen);
                                for (int k = 0; k < 3 && k < alen; ++k) {
                                    uint64_t it = rr_u64(adata + (uint64_t)k * 8);
                                    char inm[96] = {0};
                                    uint64_t ic = PL(it) ? rr_u64(it) : 0;
                                    if (PL(ic)) u_class_name(ic, inm, sizeof(inm));
                                    fprintf(f, " [%d]0x%llX '%s'", k,
                                            (unsigned long long)it, inm);
                                }
                            }
                            fputc('\n', f);
                        }
                    }
                }
            }
        }

        /* Walk the list with the discovered node layout (next at +0x00,
         * GameObject at +0x20) and print names to locate UnityEntry. */
        {
            uint64_t g = rr_u64(module + 0x22309A0u);
            uint64_t node = PL(g) ? rr_u64(g + 0x18) : 0;
            fprintf(f, "listwalk g=0x%llX\n", (unsigned long long)g);
            for (int k = 0; k < 32 && PL(node) && (node & 7) == 0; ++k) {
                uint8_t nb[0x40];
                if (!rr_read(node, nb, sizeof(nb))) break;
                uint64_t obj = 0;
                memcpy(&obj, nb + 0x20, 8);
                char nm[64] = {0}, s18[64] = {0}, s38[64] = {0};
                if (PL(obj)) {
                    ascii_at(rr_u64(obj + 0x50), nm, sizeof(nm));
                    uint64_t s = rr_u64(obj + 0x18);
                    if (PL(s)) u_string(s, s18, sizeof(s18));
                    s = rr_u64(obj + 0x38);
                    if (PL(s)) u_string(s, s38, sizeof(s38));
                }
                fprintf(f, " n%d node=0x%llX obj=0x%llX name='%s' s18='%s' s38='%s'\n",
                        k, (unsigned long long)node, (unsigned long long)obj, nm, s18, s38);
                uint64_t next = 0;
                memcpy(&next, nb, 8);
                if (!PL(next) || next == node) break;
                node = next;
            }
        }

        /* Brute-force the list layout over high-vote globals: require a run of
         * consecutive managed GameObjects with a printable native name. */
        {
            static const unsigned cand[15] = {
                0x2230758u, 0x2230760u, 0x2230768u, 0x2230D80u, 0x2230E08u,
                0x2231B50u, 0x2231BA0u, 0x2254010u, 0x21D85B0u, 0x2152AE0u,
                0x212D1C0u, 0x21DDE50u, 0x22309A0u, 0x22309A8u, 0x2136600u
            };
            static const int nexts[4] = { 0x00, 0x08, 0x10, 0x18 };
            static const int objs[5]  = { 0x08, 0x10, 0x18, 0x20, 0x28 };
            for (int ci = 0; ci < 15; ++ci) {
                uint64_t g = rr_u64(module + cand[ci]);
                if (!PL(g) || (g & 7)) continue;
                for (int lo = 0; lo <= 0x40; lo += 8) {
                    uint64_t head = rr_u64(g + lo);
                    if (!PL(head) || (head & 7)) continue;
                    for (int ni = 0; ni < 4; ++ni) {
                        for (int oi = 0; oi < 5; ++oi) {
                            uint64_t node = head;
                            int ok = 0;
                            char firstName[64] = {0};
                            for (int k = 0; k < 4; ++k) {
                                uint8_t nb[0x30];
                                if (!PL(node) || (node & 7) || !rr_read(node, nb, sizeof(nb))) break;
                                uint64_t obj = 0;
                                memcpy(&obj, nb + objs[oi], 8);
                                if (!PL(obj)) break;
                                char nm[96] = {0};
                                uint64_t cls = rr_u64(obj);
                                if (PL(cls)) u_class_name(cls, nm, sizeof(nm));
                                if (strcmp(nm, "GameObject")) break;
                                char native[64] = {0};
                                if (!ascii_at(rr_u64(obj + 0x50), native, sizeof(native))) break;
                                if (k == 0) snprintf(firstName, sizeof(firstName), "%s", native);
                                ++ok;
                                uint64_t nx = 0;
                                memcpy(&nx, nb + nexts[ni], 8);
                                if (!PL(nx) || nx == node) break;
                                node = nx;
                            }
                            if (ok >= 4)
                                fprintf(f, "HITLAYOUT g_rva=0x%X g=0x%llX list=%X next=%X obj=%X first='%s'\n",
                                        cand[ci], (unsigned long long)g, lo,
                                        nexts[ni], objs[oi], firstName);
                        }
                    }
                }
            }
        }
    }
}

static int entry_roots_class(ENTRY_ROOTS* roots);   /* defined below */

/* Entry discovery: the native GameObjectManager walk first, then the managed
 * UnityEntry singleton chain (class scan + one instance scan), which does not
 * depend on the engine's native manager layout. */
static int entry_roots(ENTRY_ROOTS* roots) {
    /* Native manager first: it is one pointer-plus-node walk (microseconds)
     * and it is the only path that proved it can anchor the live world on this
     * build. The managed UnityEntry scan below is a multi-second heap sweep and
     * is kept only as a fallback. */
    if (entry_roots_gom(roots)) { dlog("[roots] anchor=gom"); return 1; }
    memset(roots, 0, sizeof(*roots));
    int ok = entry_roots_class(roots);
    dlog("[roots] anchor=class ok=%d world=%llx", ok, (unsigned long long)roots->world);
    return ok;
}

int game_entry_probe(uint64_t* world, uint64_t* battle, uint64_t* camera) {
    ENTRY_ROOTS roots;
    int ok = entry_roots(&roots);
    if (world) *world = roots.world;
    if (battle) *battle = roots.battle;
    if (camera) *camera = roots.camera;
    return ok;
}

static int class_plausible(uint64_t k, const char* want) {
    /* Do not require an image or namespace string: valid global-namespace
     * classes may lack them. Check the class name here and validate discovered
     * instances separately.
     */
    if (!PL(k)) return 0;
    return class_named(k, want);
}

static int find_names(const char* name, uint64_t* out, int max) {
    size_t len = strlen(name);
    uint8_t pat[128];
    if (len + 2 > sizeof(pat) || max <= 0) return 0;
    pat[0] = 0;
    memcpy(pat + 1, name, len);
    pat[len + 1] = 0;
    size_t plen = len + 2;

    static uint8_t buf[0x10000];
    static uint8_t win[0x10000 + 128];
    size_t winlen = 0;
    int found = 0;
    for (uint64_t a = g_name_lo; a < g_name_hi; a += sizeof(buf)) {
        size_t n = (size_t)((g_name_hi - a) < sizeof(buf) ? (g_name_hi - a) : sizeof(buf));
        if (!rr_read(a, buf, n)) { winlen = 0; continue; }
        memcpy(win + winlen, buf, n);
        size_t total = winlen + n;
        uint64_t base = a - (uint64_t)winlen;
        for (size_t i = 0; i + plen <= total && found < max; i++)
            if (memcmp(win + i, pat, plen) == 0)
                out[found++] = base + i + 1;
        size_t k = (total < plen - 1) ? total : plen - 1;
        memmove(win, win + total - k, k);
        winlen = k;
    }
    return found;
}

static uint64_t find_class(const char* name) {
    uint64_t names[8];
    int n = find_names(name, names, 8);
    if (!n) return 0;
    static uint8_t buf[0x10000];
    for (int c = 0; c < n; c++) {
        uint64_t nameptr = names[c];
        for (uint64_t a = g_name_lo; a < g_name_hi; a += sizeof(buf)) {
            size_t sz = (size_t)((g_name_hi - a) < sizeof(buf) ? (g_name_hi - a) : sizeof(buf));
            if (!rr_read(a, buf, sz)) continue;
            for (size_t i = 0; i + 8 <= sz; i += 8) {
                uint64_t v;
                memcpy(&v, buf + i, 8);
                if (v != nameptr) continue;
                uint64_t k = a + i - 0x10;
                if (class_plausible(k, name)) return k;
            }
        }
    }
    return 0;
}

/* Character scan. */

/* Resolve only a live, explicitly referenced hiding object in this world.
 * Managed field offsets are generated from the supplied CppSDK; replication of this
 * state for other players still needs live verification. */
static int hidden_object_find(uint64_t character, HIDE_OBJECT* out) {
    uint64_t world = g_world;
    if (!PL(world) || rr_u64(world) != g_k_world) return 0;
    uint64_t state = rr_u64(character + RR_OFF_CHAR_STATE);
    if (!u_is(state, "BattleCharacterStateModel")) return 0;
    uint64_t hidden = rr_u64(state + RR_OFF_STATE_HIDDEN);
    if (!u_is(hidden, "CharacterHideObjectStateModel")) return 0;
    uint64_t data = rr_u64(hidden + RR_OFF_HIDDEN_ID_DATA);
    if (!u_is(data, "BattleEntityIdData") && !u_is(data, "IntData")) return 0;
    int32_t id = -1;
    if (!rr_read(data + RR_OFF_PRIM_VALUE, &id, sizeof(id)) || id < 0) return 0;
    uint64_t dict = rr_u64(world + RR_OFF_WEM_HIDE_OBJECTS), entries = 0;
    int n = 0, stride = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n > 4096 || stride != 0x18) return 0;
    for (int i = 0; i < n; ++i) {
        uint8_t entry[0x18]; int32_t key,hash; uint64_t obj;
        if (!rr_read(entries + (uint64_t)i * 0x18, entry, sizeof(entry))) return 0;
        memcpy(&key, entry + 8, sizeof(key));
        memcpy(&hash,entry,4);if(hash<0)continue;
        memcpy(&obj, entry + 0x10, sizeof(obj));
        if (key != id || !u_is(obj, "HideObjectModel")) continue;
        return rr_hide_object_read(obj,id,out)&&world==g_world&&rr_u64(world)==g_k_world;
    }
    return 0;
}
static int hidden_object_position(uint64_t character,RR_V3* out) {
    HIDE_OBJECT object;if(!hidden_object_find(character,&object))return 0;
    *out=object.pos;return 1;
}

/* Server -> simulated model pairs from BattleEntitiesModel._models. The
 * simulated model is the client-interpolated copy the renderer draws, so its
 * transform and skeleton move smoothly between replication ticks. Identity and
 * the local-player flag stay on the server model. */
typedef struct { uint64_t server, sim; } SIM_PAIR;
static SIM_PAIR g_sim_pair[512];
static int g_nsim_pair;

static void build_sim_map(void) {
    g_nsim_pair = 0;
    if (!PL(g_battle) || !g_k_char) return;
    uint64_t dict = rr_u64(g_battle + RR_OFF_BATTLE_MODELS);
    int n = 0, stride = 0;
    uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride)) return;
    if (n <= 0 || n > 4096 || stride < 0x18) return;
    static uint8_t buf[0x10000];
    size_t bytes = (size_t)n * (size_t)stride;
    if (bytes > sizeof(buf)) bytes = sizeof(buf);
    int per = (int)(bytes / (size_t)stride);
    if (per <= 0 || !rr_read(entries, buf, bytes)) return;
    for (int i = 0; i < per && g_nsim_pair < (int)(sizeof(g_sim_pair) / sizeof(g_sim_pair[0])); ++i) {
        uint64_t ent = 0;
        memcpy(&ent, buf + (size_t)i * (size_t)stride + 0x10, 8);
        if (!PL(ent)) continue;
        uint64_t ek = rr_u64(ent);
        if (!ek || !class_named(ek, "BattleCharacterEntityModel")) continue;
        uint64_t server = rr_u64(ent + 0x28);
        uint64_t sim = rr_u64(ent + 0x30);
        if (!PL(server) || !PL(sim) || rr_u64(sim) != g_k_char) continue;
        g_sim_pair[g_nsim_pair].server = server;
        g_sim_pair[g_nsim_pair].sim = sim;
        ++g_nsim_pair;
    }
}

static uint64_t sim_for_server(uint64_t server) {
    if (!PL(server)) return 0;
    for (int i = 0; i < g_nsim_pair; ++i)
        if (g_sim_pair[i].server == server) return g_sim_pair[i].sim;
    return 0;
}

static unsigned world_gen(void) { static volatile LONG g; return (unsigned)InterlockedIncrement(&g); }

/* Publish a staged roster. Takes the cache lock, stamps every row with the new
 * generation and swaps the count in, so a reader can reject rows from an older
 * publication with one comparison.
/* Set once any roster has been published in this process. Gates the
 * name-tolerant roster fallback: before the first roster, an empty exact scan
 * in battle means "the slot-seeded class pointer is a stale/runtime-copy
 * mismatch" (fullscan evidence 2026-12-08: instance_scan n=0 with the
 * slot class while a roster existed); after it, empty means "no characters
 * present" and the slow name pass must not churn the menu/lobby. */
static int g_ever_roster;
static void publish_cache(const ENT_CACHE* src, int n) {
    unsigned gen = ++g_roster_gen;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    for (int i = 0; i < n; ++i) { g_cache[i] = src[i]; g_cache[i].gen = gen; }
    g_ncache = n;
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    if (n) { g_anchor = g_cache[0].obj; g_ever_roster = 1; }
}

/* PrimitiveModel<T>/PrimitiveData<T>: the payload is at +0x18; some wrappers
 * store the PrimitiveData object at +0x10, so follow one hop. */
static int prim_int_value(uint64_t obj, int* out) {
    int v = 0;
    if (!PL(obj) || !out) return 0;
    if (rr_read(obj + 0x18, &v, sizeof v) && v >= -1 && v <= 100000) { *out = v; return 1; }
    uint64_t data = rr_u64(obj + 0x10);
    if (PL(data) && rr_read(data + 0x18, &v, sizeof v) && v >= -1 && v <= 100000) { *out = v; return 1; }
    return 0;
}

static int prim_string_value(uint64_t obj, char* out, size_t n) {
    if (!PL(obj) || !out || n < 2) return 0;
    uint64_t s = rr_u64(obj + 0x18);
    if (PL(s) && u_string(s, out, n) > 0) return 1;
    uint64_t data = rr_u64(obj + 0x10);
    s = PL(data) ? rr_u64(data + 0x18) : 0;
    if (PL(s) && u_string(s, out, n) > 0) return 1;
    /* Generic value stored as a reference: one more dereference. */
    s = PL(s) ? rr_u64(s + 0x18) : 0;
    return PL(s) && u_string(s, out, n) > 0;
}

static void fill_entry_impl(ENT_CACHE* c, uint64_t p, unsigned gen) {
    memset(c, 0, sizeof(*c));
    c->obj = p;
    c->gen = gen;
    c->armor = -1;
    c->crouch = -1;
    c->health = -1;
    c->max_health = 0;
    c->vehicle_id = -1;
    c->local = PL(rr_u64(p + RR_OFF_CHAR_PBM));

    uint8_t head[0x60];
    if (!rr_read(p, head, sizeof(head))) { c->obj = 0; InterlockedIncrement(&g_rej_read); return; }
    c->priv = rr_u64(p + RR_OFF_CHAR_PRIVATE);
    /* Recheck the class pointer before using a cached object. Freed objects
     * can retain readable bytes until the allocator reuses their storage.
     */
    /* The class pointer is a runtime copy that is freed and reallocated, so an
     * exact compare rejects live characters once it goes stale (the world uses
     * the same tolerant check). Fall back to the class name.
     */
    {
        uint64_t klass = 0;
        memcpy(&klass, head, 8);
        if (!PL(klass)) { c->obj = 0; return; }
        if (klass != g_k_char) {
            if (class_named(klass, "BattleCharacterModel")) g_k_char = klass;
            else { c->obj = 0; InterlockedIncrement(&g_rej_class); return; }
        }
    }
    memcpy(&c->id, head + RR_OFF_CHAR_ID, 4);
    memcpy(&c->tr, head + RR_OFF_CHAR_TRANSFORM, 8);
    /* SkeletonModel is at +0x138, outside the 0x60-byte header read. */
    c->skel = rr_u64(p + RR_OFF_CHAR_SKELETON);
    /* Use the interpolated model for transform and skeleton: that is what the
     * renderer draws, so the box tracks the animated body instead of the
     * replicated pose. Missing sim entries used to fall back to the replica,
     * which steps at the network rate and is what made tags drift behind the
     * character on the move. Track the sim object and, once it is known, never
     * write the replica transform back.
     */
    {
        uint64_t sim = sim_for_server(p);
        c->sim = sim;
        if (PL(sim)) {
            uint64_t tr = rr_u64(sim + RR_OFF_CHAR_TRANSFORM);
            uint64_t sk = rr_u64(sim + RR_OFF_CHAR_SKELETON);
            if (PL(tr)) c->tr = tr;
            if (PL(sk)) c->skel = sk;
        }
    }
    if (!c->local || br_get()->show_self) {
        HIDE_OBJECT hidden;
        if(hidden_object_find(p,&hidden)) {
            c->hidden_in_object=1;c->hidden_pos=hidden.pos;c->hidden_anchor=hidden.anchor;
        }
    }
    /* The object scan also matches class-reference array slots (static
     * metadata whose qword equals the class pointer). Those survive the
     * header checks above because their +0x58 slot holds a metadata pointer
     * in the valid range. A real character's transform points at an object
     * whose class name mentions Transform; require that unless hidden. */
    if (PL(c->tr) && !c->hidden_in_object) {
        char tn[64] = {0};
        if (!u_class_name(rr_u64(c->tr), tn, sizeof tn) ||
            (!strstr(tn, "Transform") && !strstr(tn, "transform"))) {
            c->tr = 0;
        }
    }
    if (!PL(c->tr) && !c->hidden_in_object) { c->obj = 0; InterlockedIncrement(&g_rej_tr); return; }

    uint64_t data = rr_u64(p + RR_OFF_CHAR_DATA);
    if (PL(data)) {
        uint64_t common = rr_u64(data + RR_OFF_DATA_COMMON);
        uint64_t pub = rr_u64(data + RR_OFF_DATA_PUBLIC);
        if (PL(common)) {
            uint64_t ref = rr_u64(common + RR_OFF_COMMON_ROLE);
            uint64_t desc = PL(ref) ? rr_u64(ref + RR_OFF_REF_VALUE) : 0;
            uint64_t str = PL(desc) ? rr_u64(desc + RR_OFF_DESC_NAME) : 0;
            if (PL(str)) u_string(str, c->role, sizeof(c->role));
            c->role[sizeof(c->role) - 1] = 0;
            /* Require a replicated role to reject templates and unspawned objects
             * that would otherwise appear as stationary markers.
             */
            /* A missing role string is not proof that the character does not
             * exist: the description chain is per-build and moved. Keep the
             * entry with an empty role so the roster still covers everyone,
             * and count it so a broken chain is visible in the status line. */
            if (!c->role[0]) InterlockedIncrement(&g_rej_role);
            /* The item in hands is replicated for remote characters. */
            ref = rr_u64(common + RR_OFF_COMMON_ITEM_IN_HANDS);
            desc = PL(ref) ? rr_u64(ref + RR_OFF_REF_VALUE) : 0;
            str = PL(desc) ? rr_u64(desc + RR_OFF_DESC_NAME) : 0;
            if (PL(str)) u_string(str, c->weapon, sizeof(c->weapon));
        }
        if (PL(pub)) {
            uint64_t bd = rr_u64(pub + RR_OFF_PUBLIC_ARMOR);
            if (PL(bd)) { uint8_t b = 0; if (rr_read(bd + RR_OFF_PRIM_VALUE, &b, 1)) c->armor = b; }
            /* Remote characters carry the display name in PublicData.Nickname
             * (IPrimitiveData<string>); the model's NicknameModel is often null
             * for NPC/template rows. */
            if (!c->name[0]) prim_string_value(rr_u64(pub + 0x50), c->name, sizeof(c->name));
        }
    }
    /* Role: BattleCharacterModel.Role (0x210) is an IPrimitiveModel wrapper;
     * its enum value lives at +0x18, not at the wrapper address itself. */
    {
        static const char* const roles[] = { "CIVILIAN","POLICE","ROBBER","SWAT","ARMY","MEDIC","MECHANIC","GANGSTER" };
        uint64_t rm = rr_u64(p + RR_OFF_CHAR_ROLE);
        int rv = -1;
        if (!prim_int_value(rm, &rv) || rv < 0 || rv > 7) {
            uint64_t desc = rr_u64(rm + 0x18);
            int idx = PL(desc) ? rr_i32(desc + 0x18) : -1;
            rv = (idx >= 0 && idx <= 7) ? idx : -1;
        }
        if (rv >= 0 && rv < (int)(sizeof roles / sizeof roles[0]))
            snprintf(c->role, sizeof c->role, "%s", roles[rv]);
    }
    /* Nickname: NicknameModel (0x1C0) wraps a managed string at +0x10/+0x18/+0x20. */
    if (!c->name[0]) {
        uint64_t nk = rr_u64(p + 0x1C0u);
        if (prim_string_value(nk, c->name, sizeof c->name)) {
            for (char* q = c->name; *q; ++q)
                if ((unsigned char)*q < 0x20 || (unsigned char)*q > 0x7E) { c->name[0] = 0; break; }
        }
    }
    /* Health is replicated as BattleCharacterModel.Data 0x40 ->
     * BattleCharacterData.PrivateData 0x28 -> BattleCharacterPrivateData.Health
     * 0x38 (IPrimitiveData<int>, value at +0x10). The model-level "HealthModel
     * 0x1B0" in older notes is EnterLeaveVehicleRequestModel on this build and
     * made every bar read a wrapper pointer. Maximum: Config 0x48 ->
     * BattleCharacterConfig.MaxHealth 0x28. */
    {
        uint64_t data = rr_u64(p + RR_OFF_CHAR_DATA);
        uint64_t pdata = PL(data) ? rr_u64(data + RR_OFF_DATA_PRIVATE) : 0;
        uint64_t hprim = PL(pdata) ? rr_u64(pdata + RR_OFF_PRIVATE_HEALTH) : 0;
        int hv = -1;
        if (prim_int_value(hprim, &hv) && hv >= 0 && hv <= 100000) c->health = hv;
        /* BattleCharacterPrivateModel.Health 0x1B0 -> HealthModel; this is
         * the source the current client updates for remote characters, while
         * the Data.PrivateData copy is often null. */
        if (c->health < 0) {
            uint64_t privm = c->priv;
            uint64_t hm = PL(privm) ? rr_u64(privm + RR_OFF_PRIVATE_HEALTH_MODEL) : 0;
            if (PL(hm)) {
                uint64_t hpv = rr_u64(hm + RR_OFF_HEALTH_VALUE);
                if (prim_int_value(hpv, &hv) && hv >= 0 && hv <= 100000) c->health = hv;
                int mx = rr_i32(hm + RR_OFF_HEALTH_MAX);
                if (mx > 0 && mx < 100000) c->max_health = mx;
            }
        }
        if (c->max_health <= 0) {
            uint64_t cfg = rr_u64(p + RR_OFF_CHAR_CONFIG);
            int mx = PL(cfg) ? rr_i32(cfg + RR_OFF_CONFIG_MAXHEALTH) : 0;
            if (mx > 0 && mx < 100000) c->max_health = mx;
        }
    }
    uint64_t wm = rr_u64(p + RR_OFF_CHAR_WEAPON);
    if (!c->weapon[0] && PL(wm)) {
        uint64_t eq = rr_u64(wm + RR_OFF_WEAPON_ITEM);
        uint64_t ref = PL(eq) ? rr_u64(eq + RR_OFF_WEAPON_ITEM) : 0;
        uint64_t desc = PL(ref) ? rr_u64(ref + RR_OFF_REF_VALUE) : 0;
        uint64_t str = PL(desc) ? rr_u64(desc + RR_OFF_DESC_NAME) : 0;
        if (PL(str)) u_string(str, c->weapon, sizeof(c->weapon));
        c->weapon[sizeof(c->weapon) - 1] = 0;
    }
    /* seated in a vehicle: InVehicleModel._entityId is -1 when on foot */
    uint64_t iv = rr_u64(p + RR_OFF_CHAR_INVEH);
    if (PL(iv)) {
        uint64_t eid = rr_u64(iv + RR_OFF_INVEH_ID);
        int v = -1;
        if (PL(eid) && !rr_read(eid + 0x18, &v, sizeof(v))) v = -1;
        c->inveh = (v >= 0) ? 1 : 0;
        c->vehicle_id = v;
        if (c->inveh) {
            uint64_t vt = rr_u64(iv + RR_OFF_INVEH_TYPE);
            uint64_t d = PL(vt) ? rr_u64(vt + 0x18) : 0;
            uint64_t s = PL(d) ? rr_u64(d + 0x10) : 0;
            if (PL(s)) u_string(s, c->veh, sizeof(c->veh));
        }
    }
    uint64_t cr = rr_u64(p + RR_OFF_CHAR_CROUCH);
    if (PL(cr)) {
        uint64_t bd = rr_u64(cr + RR_OFF_CROUCH_BOOL);
        if (PL(bd)) { uint8_t b = 0; if (rr_read(bd + RR_OFF_PRIM_VALUE, &b, 1)) c->crouch = b; }
    }
}

/* SEH guard: one bad object must not take the whole overlay down. Every
 * snapshot is built from live process memory, so a single unreadable field must
 * degrade that entry instead of faulting the reader thread. */
static void fill_entry(ENT_CACHE* c, uint64_t p, unsigned gen) {
    __try {
        fill_entry_impl(c, p, gen);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        uint64_t obj = c ? c->obj : 0;
        if (c) memset(c, 0, sizeof(*c));
        InterlockedIncrement(&g_rej_fault);
        {
            static LONG n;
            if (InterlockedIncrement(&n) <= 8)
                dlog("[fault] fill_entry obj=0x%llX code=0x%08lX",
                     (unsigned long long)obj, GetExceptionCode());
        }
    }
}

typedef struct { uint64_t lo, hi; volatile LONG count; } SCAN_CTX;
static volatile LONG g_scan_idx;   /* shared across regions in one pass */

#define RR_MAX_REGIONS 32768
#define RR_MAX_HEAP 512
typedef struct { uint64_t world, battle; int nregions; RR_HEAP regions[RR_MAX_REGIONS]; } BATTLE_SCAN;
static volatile LONG g_battle_scan_busy = 0;
static volatile LONG g_diag_bf;
static volatile LONG g_diag_wf;
static volatile LONG g_phase;
static volatile LONG g_init_tries;
static volatile LONG g_diag_roster;
static volatile LONG g_diag_stage;
static volatile LONG g_diag_hits;
void game_phase_set(int phase) { InterlockedExchange(&g_phase, phase); }
int game_phase_get(void) { return (int)InterlockedCompareExchange(&g_phase, 0, 0); }
static void cursor_attach_thread(HMODULE game_module) {
    typedef void* (*DOMAIN_GET_FN)(void);
    typedef void* (*ATTACH_FN)(void*);
    DOMAIN_GET_FN domain_get = (DOMAIN_GET_FN)(void*)GetProcAddress(game_module, "il2cpp_domain_get");
    ATTACH_FN attach = (ATTACH_FN)(void*)GetProcAddress(game_module, "il2cpp_thread_attach");
    if (!domain_get || !attach) return;
    void* domain = domain_get();
    if (domain) attach(domain);
}
static HANDLE g_views_ready_event = NULL;
void game_scene_debug(uint64_t* battle, uint64_t* updater, int* scanning) {
    if (battle) *battle=g_battle;
    if (updater) *updater=g_views_updater;
    if (scanning) *scanning=(int)InterlockedCompareExchange(&g_battle_scan_busy,0,0);
}
static char g_dbg[160] = "?";
RR_HEAP g_regions[RR_MAX_REGIONS];
static int     g_nregions;
static RR_HEAP g_heap[RR_MAX_HEAP];
static int     g_nheap;
static RR_HEAP g_inst_regions[16];   /* regions that produced instances */

/* Size-ordered region list: instance heaps are the largest regions, so a
 * single-instance search finds its target sooner than an address-order sweep. */
static int g_scan_order[RR_MAX_REGIONS];
static int g_scan_order_n = 0;
static int g_scan_order_src = -1;

static void build_region_order(void) {
    if (g_scan_order_src == g_nregions && g_scan_order_n == g_nregions) return;
    g_scan_order_src = g_nregions;
    g_scan_order_n = g_nregions;
    for (int i = 0; i < g_nregions; ++i) g_scan_order[i] = i;
    for (int i = 1; i < g_nregions; ++i) {
        int idx = g_scan_order[i];
        uint64_t size = g_regions[idx].size;
        int j = i - 1;
        while (j >= 0 && g_regions[g_scan_order[j]].size < size) {
            g_scan_order[j + 1] = g_scan_order[j];
            --j;
        }
        g_scan_order[j + 1] = idx;
    }
}

/* Resolve a class by name and validate it from its field table. Retries the
 * time-boxed string scan so a cold start can cover the process over several
 * slices instead of a single 2 s pass. */
/* Name-only resolution: no reference probe, so it stays cheap. */
static uint64_t resolve_named_class(const char* name, const char* field) {
    collect_hits_reset();
    for (int attempt = 0; attempt < 8; ++attempt) {
        collect_hits(name);
        dlog("resolve_named %s attempt=%d hits=%ld", name, attempt,
             (long)(g_nhits < MAX_HITS ? g_nhits : MAX_HITS));
        if (!g_nhits) continue;
        collect_candidates(name);
        for (int i = 0; i < g_ncands; ++i) {
            if (!class_named(g_cands[i], name)) continue;
            if (!field || !*field) return g_cands[i];
            if (class_has_field(g_cands[i], field)) return g_cands[i];
        }
        /* The hit(s) did not yield a matching class; drop the hint so the next
         * attempt continues the sweep instead of rescanning the same window. */
        collect_hits_clear_hint();
    }
    return 0;
}

/* Find an instance of a class whose field at want_off points at a managed object
 * of class want_field_class. Stops at the first validated candidate. */
static uint64_t find_instance_of(uint64_t klass, unsigned want_off,
                                 const char* want_field_class) {
    if (!PL(klass)) return 0;
    build_region_order();
    static uint8_t buf[0x10000];
    for (int oi = 0; oi < g_scan_order_n; ++oi) {
        const RR_HEAP* r = &g_regions[g_scan_order[oi]];
        if (r->size < 0x1000) continue;
        for (uint64_t off = 0; off + 8 <= r->size; off += sizeof(buf)) {
            size_t n = (size_t)((r->size - off) < sizeof(buf) ? (r->size - off) : sizeof(buf));
            if (!rr_read(r->base + off, buf, n)) continue;
            for (size_t i = 0; i + 8 <= n; i += 8) {
                uint64_t v = 0;
                memcpy(&v, buf + i, 8);
                if (v != klass) continue;
                uint64_t obj = r->base + off + i;
                uint64_t ref = rr_u64(obj + want_off);
                if (!PL(ref)) continue;
                uint64_t ref_cls = rr_u64(ref);
                if (PL(ref_cls) && class_named(ref_cls, want_field_class)) return obj;
            }
        }
    }
    return 0;
}

/* Resolve the UnityEntry component through the native GameObjectManager list.
 *
 * Layout on the current build (from the community chain and validated against
 * the live GOM):
 *   gom  = [UnityPlayer + 0x2230768]
 *   head = [gom + 0x18], end = [gom + 0x10]
 *   node: next [node+0x8], GameObject [node+0x10]
 *   GameObject: native name char* [go+0x50], component array [go+0x20],
 *               component count [go+0x30], slots 0x10 bytes with the native
 *               component at +8
 *   managed: GC handle at [native+0x18] & ~7 dereferenced, or [native+0x28]
 *
 * This avoids the multi-second metadata string scan. Returns 0 when the list
 * or the component cannot be resolved; the caller then falls back to the
 * class-name scan. */
static uint64_t gom_entry(void) {
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) return 0;
    uint64_t gom = rr_u64(up + 0x2230768ULL);
    if (!PL(gom)) return 0;
    uint64_t node = rr_u64(gom + 0x18);
    uint64_t end  = rr_u64(gom + 0x10);
    if (!PL(node)) return 0;
    for (int n = 0; n < 4096; ++n) {
        if (!PL(node) || node == end) break;
        uint64_t go = rr_u64(node + 0x10);
        if (PL(go)) {
            char name[64] = {0};
            if (ascii_at(rr_u64(go + 0x50), name, sizeof(name)) && !strcmp(name, "UnityEntry")) {
                uint64_t comps = rr_u64(go + 0x20);
                int count = rr_i32(go + 0x30);
                if (PL(comps) && count > 0 && count <= 256) {
                    for (int c = 0; c < count; ++c) {
                        uint64_t native = rr_u64(comps + (uint64_t)c * 0x10 + 8);
                        if (!PL(native)) continue;
                        uint64_t handle = rr_u64(native + 0x18) & ~(uint64_t)7;
                        uint64_t managed = PL(handle) ? rr_u64(handle) : 0;
                        if (PL(managed) && class_named(rr_u64(managed), "UnityEntry")) return managed;
                        managed = rr_u64(native + 0x28);
                        if (PL(managed) && class_named(rr_u64(managed), "UnityEntry")) return managed;
                    }
                }
                return 0;
            }
        }
        uint64_t next = rr_u64(node + 8);
        if (!PL(next) || next == node) break;
        node = next;
    }
    return 0;
}

/* Resolve the UnityEntry singleton and walk its chain to the world. The entry
 * class is found by name (metadata string scan) and its instance by one
 * size-ordered scan; after that the chain is a handful of reads. */
static uint64_t g_entry_inst = 0;

static int entry_roots_class(ENTRY_ROOTS* roots) {
    /* Seeded-world shortcut: with k_world already seeded from the usage slot
     * and name-validated, the blind UnityEntry resolution below is a
     * redundant third path - its full-heap scans cost minutes per launch
     * (live 2026-12-09: discovery churned 3.5+ min, reader blocked, roster
     * served only after the churn finished). The worker's tolerant world
     * sweep owns anchoring from here. */
    if (PL(g_k_world) && class_named(g_k_world, "WorldEntitiesModel"))
        return 0;
    uint64_t inst = 0;
    /* Cached entry first: the worker re-runs this every few seconds and the GOM
     * walk is only needed once per process. */
    if (PL(g_entry_inst) && PL(g_k_entry) && rr_u64(g_entry_inst) == g_k_entry)
        inst = g_entry_inst;
    if (!PL(inst)) {
        inst = gom_entry();
        if (PL(inst)) {
            g_k_entry = rr_u64(inst);
            g_entry_inst = inst;
            dlog("entry_gom=0x%llX class=0x%llX",
                 (unsigned long long)inst, (unsigned long long)g_k_entry);
        }
    }
    if (!PL(inst)) {
        if (!PL(g_k_entry)) g_k_entry = resolve_named_class("UnityEntry", "_game");
        dlog("entry_class=0x%llX", (unsigned long long)g_k_entry);
        if (!PL(g_k_entry)) return 0;
        inst = find_instance_of(g_k_entry, 0x28, "Game");
        g_entry_inst = inst;
        dlog("entry_inst=0x%llX", (unsigned long long)inst);
    }
    if (!PL(inst)) return 0;
    uint64_t game = rr_u64(inst + 0x28);
    {
        char g1[80] = {0};
        u_class_name(rr_u64(game), g1, sizeof(g1));
        dlog("chain inst=0x%llX game=0x%llX k=0x%llX name='%s'",
             (unsigned long long)inst, (unsigned long long)game,
             (unsigned long long)rr_u64(game), g1);
    }
    if (!PL(game) || !class_named(rr_u64(game), "Game")) return 0;
    /* Report every slot with its raw class word: on this build most class
     * pointers are freed copies that do not resolve, so the dump is the only
     * way to see which slot is the model.
     */
    static LONG slotOnce;
    if (InterlockedCompareExchange(&slotOnce, 1, 0) == 0)
    for (unsigned o = 0x10; o <= 0x240; o += 8) {
        uint64_t v6 = rr_u64(game + o);
        if (!PL(v6)) continue;
        char n6[64] = {0};
        u_class_name(rr_u64(v6), n6, sizeof(n6));
        dlog("slot[%X]=0x%llX k=0x%llX '%s'", o, (unsigned long long)v6,
             (unsigned long long)rr_u64(v6), n6);
    }
    uint64_t model = 0, loose = 0;
    /* Prefer a slot whose class really is GameModel. d0 is often some other
     * model (EndGameModel on this build), so a plain "readable slot" fallback
     * would stop the chain on the wrong object; it is only used if no slot
     * matches.
     */
    for (unsigned off = 0x10; off <= 0x240 && !model; off += 8) {
        uint64_t cand = rr_u64(game + off);
        if (!PL(cand)) continue;
        if (class_named(rr_u64(cand), "GameModel")) { model = cand; break; }
        if (!loose && PL(rr_u64(cand))) loose = cand;
    }
    /* A model container is the slot whose own 0x10 points at BattleModel. d0 is
     * BuiltInModel here and only reaches the menu models, which is why the
     * battle chain stalled.
     */
    for (unsigned off = 0x10; off <= 0x260 && !model; off += 8) {
        uint64_t cand2 = rr_u64(game + off);
        if (!PL(cand2)) continue;
        /* two levels under each slot: BattleModel sits behind a container field */
        for (unsigned so = 0x10; so <= 0x80; so += 8) {
            uint64_t sub2 = rr_u64(cand2 + so);
            if (!PL(sub2)) continue;
            if (class_named(rr_u64(sub2), "BattleModel")) { model = cand2; break; }
        }
    }
    if (!model) model = rr_u64(game + RR_OFF_GAME_MODEL);
    if (!model) model = loose;
    {
        char m1[64] = {0};
        u_class_name(rr_u64(model), m1, sizeof(m1));
        uint64_t sub = rr_u64(model + 0x10);
        char s1[64] = {0};
        if (PL(sub)) u_class_name(rr_u64(sub), s1, sizeof(s1));
        dlog("modelpick model=0x%llX name='%s' sub=0x%llX subname='%s'",
             (unsigned long long)model, m1, (unsigned long long)sub, s1);
    }
    if (!PL(model)) { dlog("chain model=0 (game_model=%llX builtin=%llX)",
        (unsigned long long)rr_u64(game + RR_OFF_GAME_MODEL),
        (unsigned long long)rr_u64(game + 0xD0)); return 0; }
    /* Walk the container for BattleModel rather than assuming slot 0x10. */
    uint64_t bm = 0;
    for (unsigned mo = 0x10; mo <= 0x240 && !bm; mo += 8) {
        uint64_t c2 = rr_u64(model + mo);
        if (PL(c2) && class_named(rr_u64(c2), "BattleModel")) bm = c2;
    }
    if (!bm) {
        static LONG modelOnce;
        if (InterlockedCompareExchange(&modelOnce, 1, 0) == 0)
        for (unsigned mo = 0x10; mo <= 0x300; mo += 8) {
            uint64_t c3 = rr_u64(model + mo);
            if (!PL(c3)) continue;
            char n3[64] = {0};
            u_class_name(rr_u64(c3), n3, sizeof(n3));
            dlog("model[%X]=0x%llX k=0x%llX '%s'", mo, (unsigned long long)c3,
                 (unsigned long long)rr_u64(c3), n3);
        }
        bm = rr_u64(model + 0x10);
    }
    {
        char b1[80] = {0};
        u_class_name(rr_u64(bm), b1, sizeof(b1));
        dlog("chain model=0x%llX bm=0x%llX name='%s'", (unsigned long long)model,
             (unsigned long long)bm, b1);
    }
    if (!PL(bm) || !class_named(rr_u64(bm), "BattleModel")) {
        /* Fallback: locate a live BattleModel by scanning for objects whose class
         * is named BattleModel, then walk its BattleEntitiesModel/World chain.
         * The Game model table does not carry it in this build. */
        /* The Game model table does not carry BattleModel in this build, but the
         * Game object reaches it through some other field. Report every slot of
         * the Game object whose target is named, so the path can be read off
         * instead of guessed. */
        for (unsigned o = 0x10; o <= 0x240; o += 8) {
            uint64_t v3 = rr_u64(game + o);
            if (!PL(v3)) continue;
            char n3[64] = {0};
            if (!u_class_name(rr_u64(v3), n3, sizeof(n3))) continue;
            dlog("game[%X] obj=0x%llX class='%s'", o, (unsigned long long)v3, n3);
        }
        uint64_t kbm = 0;   /* name resolution is expensive; world sweep owns it */
        uint64_t cand = 0;
        if (PL(kbm)) cand = find_instance_of(kbm, 0x10, "BattleEntitiesModel");
        dlog("fallback kbm=0x%llX cand=0x%llX", (unsigned long long)kbm,
             (unsigned long long)cand);
        if (PL(cand)) bm = cand;
    }
    if (!PL(bm) || !class_named(rr_u64(bm), "BattleModel")) {
        /* bm moved: report every slot of GameModel whose target is named, so the
         * BattleModel field can be re-found instead of guessed. */
        for (unsigned o = 0x10; o <= 0x180; o += 8) {
            uint64_t v2 = rr_u64(model + o);
            if (!PL(v2)) continue;
            char n2[64] = {0};
            if (!u_class_name(rr_u64(v2), n2, sizeof(n2))) continue;
            dlog("model[%X] obj=0x%llX class='%s'", o, (unsigned long long)v2, n2);
        }
        return 0;
    }
    uint64_t be = rr_u64(bm + 0x90);
    if (!PL(be) || !class_named(rr_u64(be), "BattleEntitiesModel")) return 0;
    uint64_t world = rr_u64(be + 0x60);
    if (!PL(world) || !class_named(rr_u64(world), "WorldEntitiesModel")) {
        world = rr_u64(bm + RR_OFF_BATTLE_WORLD_B);
        if (!PL(world) || !class_named(rr_u64(world), "WorldEntitiesModel")) return 0;
    }
    roots->world = world;
    roots->battle = be;
    roots->battle_model = bm;
    uint64_t camera = rr_u64(bm + RR_OFF_BATTLE_CAMERA);
    if (camera_validate(camera)) roots->camera = camera;
    dlog("entry_roots_class world=0x%llX battle=0x%llX bm=0x%llX cam=0x%llX",
         (unsigned long long)world, (unsigned long long)be,
         (unsigned long long)bm, (unsigned long long)roots->camera);
    return 1;
}

/* Anchor chain with no UnityEntry walk, no GOM pointer and no name strings.
 * GameAssembly .data metadata-usage slots hold the Il2CppClass* of the type
 * they name once game code has resolved it; they live in the module image,
 * which stayed readable in every live session even after the metadata mapping
 * degraded and the name scans went blind for the rest of the day (hits=0 all
 * afternoon, roster dead until relaunch). Slot RVAs from dump build 27148287
 * script.json ScriptMetadata: Game.GameModel_TypeInfo = 0x81D55D0; the
 * BattleCameraModel slot equals RR_SF_BATTLECAMERAMODEL. Field offsets
 * verified against the same dump: GameModel._battleModel 0x10,
 * BattleModel.BattleEntitiesModel 0x90, BattleEntitiesModel._worldEntitiesModel
 * 0x60, BattleModel.BattleCameraModel 0x358. The GameModel instance must have
 * a BattleModel at +0x10, so in the main menu this chain correctly returns 0
 * and no roster is published. */
static int entry_roots_statics(ENTRY_ROOTS* roots) {
    memset(roots, 0, sizeof(*roots));
    if (!PL(g_module)) {
        uint32_t msz = 0; uint64_t mbase = 0;
        if (rr_module("GameAssembly.dll", &mbase, &msz)) { g_module = mbase; g_module_size = msz; }
    }
    if (!PL(g_module)) return 0;
    /* Battle indicator first: the BattleCameraModel usage slot populates only
     * once battle code has initialized in this process. In the main menu it
     * reads 0 and this function returns without touching the heap. The
     * GameModel instance DOES exist in the menu (its _battleModel field is
     * null there), so without this gate the instance sweep below would walk
     * the whole heap on every entry retry while the game idles in its menu -
     * the same memory-bandwidth storm the retry backoff was added to stop. */
    static uint64_t k_bcam;
    if (!class_token_any(k_bcam)) {
        uint64_t kc = rr_u64(g_module + RR_SF_BATTLECAMERAMODEL);
        if (class_token_any(kc)) k_bcam = kc;
    }
    if (!PL(k_bcam)) return 0;
    if (!PL(g_k_cam)) g_k_cam = k_bcam;
    static uint64_t k_gamemodel;
    if (!class_token_any(k_gamemodel)) {
        uint64_t k = rr_u64(g_module + 0x81D55D0ull);   /* GameModel_TypeInfo usage slot */
        if (class_token_any(k)) k_gamemodel = k;
    }
    if (!PL(k_gamemodel)) return 0;
    static uint64_t gm_inst;
    if (!(PL(gm_inst) && rr_u64(gm_inst) == k_gamemodel))
        gm_inst = find_instance_of(k_gamemodel, 0x10, "BattleModel");
    if (!PL(gm_inst)) return 0;
    uint64_t bm = rr_u64(gm_inst + 0x10);           /* GameModel._battleModel */
    if (!PL(bm) || !class_named(u_klass(bm), "BattleModel")) return 0;
    uint64_t be = rr_u64(bm + 0x90);                /* BattleModel.BattleEntitiesModel */
    if (!PL(be) || !class_named(u_klass(be), "BattleEntitiesModel")) return 0;
    uint64_t world = rr_u64(be + 0x60);             /* BE._worldEntitiesModel */
    if (!PL(world) || !class_named(u_klass(world), "WorldEntitiesModel")) return 0;
    roots->world = world;
    roots->battle = be;
    roots->battle_model = bm;
    uint64_t camera = rr_u64(bm + RR_OFF_BATTLE_CAMERA);
    if (camera_validate(camera)) roots->camera = camera;
    dlog("entry_roots_statics world=0x%llX battle=0x%llX bm=0x%llX cam=0x%llX",
         (unsigned long long)world, (unsigned long long)be,
         (unsigned long long)bm, (unsigned long long)roots->camera);
    return 1;
}
static int     g_ninst_regions;
/* The heap fallback is bounded so a scan can never hold the worker (and the
 * world re-check at the top of its loop) for minutes. Regions are visited from
 * a rotating cursor, so consecutive passes eventually cover all of them. */
#define SCAN_BUDGET_MS 3000
static volatile LONG g_scan_deadline;
static volatile LONG g_world_cursor;   /* rotating heap position for world sweeps */   /* GetTickCount deadline, 0 = none */
static volatile LONG g_region_cursor;

/* Discovery sweeps are background work. At normal priority the 8-thread,
 * 20-second heap passes take cores from the game and the menu - felt as
 * game and menu lag exactly while the roster is empty (the state that runs
 * them continuously). Run the sweep bodies below normal and restore the
 * previous level afterwards: the internal build reuses pool threads, and a
 * frame-critical job (per-frame transform reads) must not inherit this. */
static int rr_bg_priority_enter(void) {
    int prev = GetThreadPriority(GetCurrentThread());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    return prev;
}
static void rr_bg_priority_leave(int prev) {
    if (prev != THREAD_PRIORITY_ERROR_RETURN)
        SetThreadPriority(GetCurrentThread(), prev);
}

static DWORD char_scan_body(SCAN_CTX* s);
static DWORD WINAPI char_scan_thread(LPVOID param) {
    SCAN_CTX* s = (SCAN_CTX*)param;
    int prev = rr_bg_priority_enter();
    DWORD r = char_scan_body(s);
    rr_bg_priority_leave(prev);
    return r;
}
static DWORD char_scan_body(SCAN_CTX* s) {
    static __declspec(thread) uint8_t buf[0x10000];
    for (uint64_t a = s->lo; a < s->hi; a += sizeof(buf)) {
        LONG deadline = InterlockedCompareExchange(&g_scan_deadline, 0, 0);
        if (deadline && (DWORD)GetTickCount() >= (DWORD)deadline) return 0;
        size_t n = (size_t)((s->hi - a) < sizeof(buf) ? (s->hi - a) : sizeof(buf));
        if (!rr_read(a, buf, n)) continue;
        for (size_t i = 0; i + 8 <= n; i += 8) {
            uint64_t v;
            memcpy(&v, buf + i, 8);
            if (v != g_k_char) continue;
            /* The exact compare only matches the resolved class pointer.
             * Instances can hold runtime copies of the class (allocated and
             * freed per scene), so also accept a qword whose target is an
             * object of that class name. One string read per exact match is
             * cheap; the name read is what catches the copies. */
            uint64_t p = a + i;
            if (PL(rr_u64(p))) {
                LONG idx = InterlockedIncrement(&g_scan_idx) - 1;   /* shared across regions */
                if (idx < RR_MAX_PLAYERS) fill_entry(&g_stage[idx], p, 0);
            }
        }
    }
    return 0;
}

/* Name-based object scan: for each aligned qword that looks like a heap
 * pointer, read the class name of its target and compare with the wanted
 * class. This is the only scan that finds instances whose class word is a
 * runtime copy (v1.3.0 keeps re-allocating class objects), and it is the
 * same match rule the world sweep uses. */
static int name_scan_region(uint64_t lo, uint64_t hi, const char* want) {
    static __declspec(thread) uint8_t buf[0x10000];
    int found = 0;
    size_t wl = strlen(want);
    for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
        LONG deadline = InterlockedCompareExchange(&g_scan_deadline, 0, 0);
        if (deadline && (DWORD)GetTickCount() >= (DWORD)deadline) return found;
        size_t n = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
        n &= ~(size_t)7;
        if (n < 8) break;
        /* Skip unreadable chunks (guard pages, uncommitted tails), do not
         * abort the region: a `break` here ended the whole scan at the first
         * failed 64 KB read, which in practice was almost immediately -
         * char_scan_body already used continue for the same reason. */
        if (!rr_read(a, buf, n)) continue;
        for (size_t i = 0; i + 8 <= n; i += 8) {
            uint64_t v;
            memcpy(&v, buf + i, 8);
            if (!PL(v) || (v & 7)) continue;
            /* v might be an object: [v] = class, [class+U_CLASS_NAME] = "..." */
            uint64_t cls = rr_u64(v);
            if (!PL(cls)) continue;
            uint64_t np = rr_u64(cls + U_CLASS_NAME);
            if (!PL(np)) continue;
            char kn[48] = {0};
            if (!rr_cstr(np, kn, sizeof kn)) continue;
            if (strncmp(kn, want, wl) != 0) continue;
            /* The qword's address is the object start. */
            uint64_t p = a + i;
            if (!PL(rr_u64(p))) continue;
            fill_entry(&g_stage[0], p, 0);   /* template validate */
            if (!PL(g_stage[0].obj)) continue;
            LONG idx = InterlockedIncrement(&g_scan_idx) - 1;
            if (idx < RR_MAX_PLAYERS) g_stage[idx] = g_stage[0];
            ++found;
        }
    }
    return found;
}

static int scan_window(uint64_t lo, uint64_t hi) {
    if (lo >= hi) return 0;
    LONG before = g_scan_idx;          /* the shared counter is the tally */
    SCAN_CTX s[SCAN_THREADS];
    HANDLE th[SCAN_THREADS];
    uint64_t span = (hi - lo) / SCAN_THREADS;
    if (span < 0x10000) span = 0x10000;
    for (int i = 0; i < SCAN_THREADS; i++) {
        s[i].lo = lo + span * (uint64_t)i;
        s[i].hi = (i == SCAN_THREADS - 1) ? hi : lo + span * (uint64_t)(i + 1);
        s[i].count = 0;
        th[i] = CreateThread(NULL, 0, char_scan_thread, &s[i], 0, NULL);
    }
    WaitForMultipleObjects(SCAN_THREADS, th, TRUE, INFINITE);
    for (int i = 0; i < SCAN_THREADS; i++) CloseHandle(th[i]);
    return (int)(g_scan_idx - before);
}

static int cache_from_world(void);
static int cache_from_entities(void);
static uint64_t find_world_instance(void);
static DWORD WINAPI battle_scan_worker(LPVOID p);
static void cache_vehicles(void);
static void cache_loot(int kind);
static int views_updater_valid(uint64_t updater, uint64_t battle);
static int battle_live(void);   /* defined below; gates the roster fallback */

static int instance_scan(uint64_t lo, uint64_t hi) {
    { static LONG o; if (InterlockedIncrement(&o) <= 4)
        dlog("instscan kc=0x%llX w=0x%llX", (unsigned long long)g_k_char,
             (unsigned long long)g_world); }
    /* A fresh overlay can start with no class seed while the runtime file
     * still holds a valid world. fill_entry adopts the class from the first
     * roster object, so the world path must run before this gate. */
    if (!g_k_char && !PL(g_world)) return 0;
    if (PL(g_world)) {
        /* Refresh the server -> simulated pairs before rebuilding the roster,
         * so entries pick up the interpolated transform and skeleton. */
        build_sim_map();
        /* The world dictionary is authoritative for identity and for the local
         * player. The entity-map roster (SimulatedModel) is only a fallback:
         * taking it first can lose the local player, which invalidates the
         * camera and hides every world-space ESP layer while the FOV circle
         * keeps drawing. */
        int wc = cache_from_world();
        if (wc < 0) wc = cache_from_entities();
        if (wc >= 0) {
            InterlockedExchange(&g_world_rejects, 0);
            return wc;
        }
        LONG rejects = InterlockedIncrement(&g_world_rejects);
        if (wc == -2 && rejects <= 10) {
            /* An incomplete read is not proof that the world was destroyed. */
            if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
            int count = g_ncache;
            if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
            return count;
        }
        /* Keep the anchor while the rejections could still be a scene load:
         * the roster reader can miss transiently and clearing here made every
         * retry start from zero. A genuinely recycled pointer is re-validated
         * by cache_from_world - and by the drop below when it never stops
         * failing. */
        if (rejects <= 10) {
            if (!g_k_world) g_world = 0;
            /* Keep the last good roster published. Clearing it here made the
             * whole ESP layer blank for every transient read failure (scene
             * load, GC move, one bad frame) and the layer only came back on
             * the next successful pass - the visible flicker. The anchor drop
             * below still clears everything once the world is really dead. */
            if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
            int keep = g_ncache;
            if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
            return keep;
        }
        /* Ten consecutive rejections: the anchor is a freed object, not a
         * scene load. Drop it (kept as the re-sweep hint - replacements
         * allocate nearby), open the fallback gate (wmiss >= 2 also selects
         * the 20 s scan budget), and rebuild the roster from the heap in this
         * same call instead of waiting for the next worker cycle. Without
         * this drop the kept-stale-anchor deadlock never resolves: the heap
         * fallback only runs when g_world is clear, and only a clear g_world
         * lets the name sweep run its failing passes that grow wmiss. */
        InterlockedExchange(&g_world_rejects, 0);
        dlog("world anchor dead after %ld rejects - dropping 0x%llX",
             (long)rejects, (unsigned long long)g_world);
        g_saved_world = g_world;
        g_world = 0;
        g_cam_obj = 0;
        memset(g_motion, 0, sizeof(g_motion));  /* poses belong to the dead scene */
        InterlockedExchange(&g_world_misses, 2);
        /* Fall through: the no-world branch below rescans characters now. */
    }
    /* Cold start (live evidence, two sessions on the current client): the
     * world name-sweep NEVER finds WorldEntitiesModel (world=0 with wmiss=11
     * and 101 while the roster is served fine by the character heap scan,
     * isc=1, n=181..232). The old gate kept that fallback shut behind six
     * 20-second failing sweeps - two-plus minutes of "0 players" after every
     * launch, which is exactly the reported symptom. One full-budget sweep
     * gets the best shot at the world; after it fails, let the character
     * fallback serve players while shorter 2 s sweeps keep looking in the
     * background. */
    if (g_k_world && !g_entry_ever_ok &&
        InterlockedCompareExchange(&g_world_misses, 0, 0) < 2)
        return 0; /* wait for the current world's roster */
    /* World chain broken for this build (see g_world_misses): scan
     * objects directly so the roster still populates. */
    /* Authoritative path: the game's own roster dictionary. Object scanning is
     * only the fallback - it also finds pre-allocated, not-spawned characters,
     * which show up as markers on people who are not in the world. */
    int total = 0;
    if (g_nregions > 0) {
        InterlockedIncrement(&g_inst_scan_count);
        int start = (int)((DWORD)InterlockedCompareExchange(&g_region_cursor, 0, 0) % (DWORD)g_nregions);
        /* Broken-world fallback needs real coverage: 3 s touches a fraction of
         * the multi-GB heap and the cursor takes hours to come around. The
         * normal path keeps the short budget because the dictionary read is
         * cheap and does not scan at all. */
        DWORD deadline = GetTickCount() + (g_world_misses >= 2 ? 20000 : SCAN_BUDGET_MS);
        InterlockedExchange(&g_scan_deadline, (LONG)deadline);
        for (int k = 0; k < g_nregions; k++) {
            int i = (start + k) % g_nregions;
            total += scan_window(g_regions[i].base, g_regions[i].base + g_regions[i].size);
            if ((DWORD)GetTickCount() >= deadline) {
                InterlockedExchange(&g_region_cursor, (LONG)((i + 1) % g_nregions));
                break;
            }
        }
        InterlockedExchange(&g_scan_deadline, 0);
        /* Name-tolerant fallback (cold start only): the slot-seeded g_k_char
         * is the class the metadata-usage slot pointed at when battle code
         * initialized; instances carry their own runtime copies (v1.3.0
         * reallocates Il2CppClass per scene), so the exact scan can find
         * nothing while characters exist. The name pass validates objects by
         * class NAME and fill_entry adopts the instance's own class word as
         * the new g_k_char, after which the fast exact scan takes over.
         * Bounded to 4 s per cycle over its own rotating cursor; stops after
         * a handful of finds - adoption is the goal, completion is not. */
        if (total == 0 && !g_ever_roster && battle_live() && g_nregions > 0) {
            static LONG name_cursor;
            int start2 = (int)((DWORD)name_cursor % (DWORD)g_nregions);
            DWORD nd = GetTickCount() + 4000;
            InterlockedExchange(&g_scan_deadline, (LONG)nd);
            for (int k = 0; k < g_nregions; k++) {
                int i = (start2 + k) % g_nregions;
                const RR_HEAP* r = &g_regions[i];
                if (r->size < 0x1000) continue;
                if (r->base >= g_module && r->base < g_module + (uint64_t)g_module_size) continue;
                total += name_scan_region(r->base, r->base + r->size, "BattleCharacterModel");
                if ((DWORD)GetTickCount() >= nd) { InterlockedExchange(&name_cursor, (LONG)((i + 1) % g_nregions)); break; }
                if (total >= 8) break;
            }
            InterlockedExchange(&g_scan_deadline, 0);
        }
    } else {
        total = scan_window(lo, hi);
    }

    int limit = (total < RR_MAX_PLAYERS) ? total : RR_MAX_PLAYERS;
    int n = 0;
    for (int i = 0; i < limit; i++) {
        if (!g_stage[i].obj) continue;
        /* Dedupe by object: the same entity is reachable through several
         * heap qwords (dict entries, arrays, references held by other
         * objects), and every match used to land in the roster - the same
         * player then drew 2-3 overlapping boxes and doubled labels
         * ("129 m 129 m"). First occurrence wins. */
        int dup = 0;
        for (int j = 0; j < n; ++j)
            if (g_stage[j].obj == g_stage[i].obj) { dup = 1; break; }
        if (dup) continue;
        if (n != i) g_stage[n] = g_stage[i];
        n++;
    }
    g_stage_n = n;

    publish_cache(g_stage, n);
    return n;
}

static uint64_t find_camera_scan(void);

/* Menu-idle backoff (live 2026-12-08: wmiss grew 1.27/s while the game sat
 * in its main menu). Three worker sites retried the 8-thread world sweep -
 * one of them had no timer at all and ran a VAD walk + sweep every ~250 ms
 * cycle. In the menu there is no WorldEntitiesModel to find, so this was a
 * permanent heap-streaming storm: it saturated memory bandwidth (the game
 * lagged) and starved the overlay-owned low-level mouse hook thread (the
 * whole system's mouse lagged). Battle signal: the BattleCameraModel usage
 * slot populates only when battle code has initialized in this process, so
 * it separates "in a match, keep retrying fast" from "in the menu, nothing
 * to find" without first trusting that any class resolved (g_k_char is 0 on
 * a degraded-metadata session, which made the old check pin the cadence at
 * 20 s even while in-world). */
static int battle_live(void) {
    if (!PL(g_module)) return 0;
    return class_token_any(rr_u64(g_module + RR_SF_BATTLECAMERAMODEL));
}

static DWORD world_retry_ms(void) {
    if (g_ncache > 0) return 4000;              /* live roster: stay sharp */
    if (battle_live()) return 4000;             /* in battle: fast retries */
    return 20000;                              /* menu/lobby: nothing to find */
}

/* Refresh the roster on a worker thread so long scans do not block
 * position sampling.
 */
static DWORD WINAPI scan_worker(LPVOID p) {
    (void)p;
    DWORD last_full = GetTickCount();
    DWORD last_camera_scan = GetTickCount() - 5000;
    DWORD last_battle_scan = GetTickCount() - 30000;
    DWORD last_world_scan = GetTickCount() - 8000;
    DWORD last_loot_scan = GetTickCount() - 2000;
    DWORD last_markers_scan = GetTickCount() - 2000;
    DWORD last_hide_scan = GetTickCount() - 10000;
    DWORD last_entry_scan = GetTickCount() - 8000;
    int entry_fail_count = 0;
    DWORD last_entry_success = 0;
    int entry_seen = 0;
    for (;;) {
        /* Worker cadence. The dictionary rebuild is a handful of reads, so with a
         * live world it runs at the game tick (16 ms) and tags track characters
         * instead of lagging half a second behind them. The heap fallback costs
         * far more, so it stays slow while no world anchor exists.
         */
        if (PL(g_world) && g_ncache > 0) Sleep(16);
        else if (PL(g_world)) Sleep(32);
        else Sleep(250);
        DWORD now = GetTickCount();
        static DWORD last_world_try;
        if (InterlockedExchange(&g_rescan_req, 0)) {
            /* Focus return / scene switch: do not trust the previous anchor or
             * any row published from it. Re-find the world and force a fresh
             * roster pass. The handoff below keeps the old rows until the new
             * dictionary is read, so the ESP does not blank during the sweep. */
            last_world_try = now - 4000;
            last_full = now - 40000;
            InterlockedExchange(&g_world_misses, 2);
            if (PL(g_world)) {
                uint64_t w = find_world_instance();
                if (PL(w)) { g_world = w; g_k_world = u_klass(w); }
            }
        }
        /* Without a world anchor the fallback scan cannot produce a roster, so
         * run it periodically instead of on every pass: the entry_roots check
         * above must stay the fast path that notices a loading match. */
        /* A periodic full pass only while a world anchor exists or the
         * roster is empty: with a broken world chain (v1.3.0) a populated
         * roster is refreshed by the fast path below (the regions that hold
         * the found instances), so a 20 s heap sweep every 40 s would burn a
         * core forever for contacts the fast path already tracks. */
        int full = (now - last_full >= 40000 && (PL(g_world) || g_ncache == 0)) ||
                   (PL(g_world) && g_ncache == 0);
        /* A full pass that produced nothing must not repeat every worker
         * cycle: with a stale world anchor and an empty roster the second arm
         * above armed `full` unconditionally, so the worker ran a 20 s
         * 8-thread heap sweep back to back (Sleep(250) between) — ~one full
         * core continuously, which the game felt as lag after every scene
         * change. Back off 5 s after an empty result; the 4 s world retry
         * and the 30 s entry_roots cadence still drive discovery. */
        static DWORD last_empty_full;
        if (full && last_empty_full && now - last_empty_full < 5000) full = 0;

        /* Back off a repeatedly failing entry chain: on builds where
         * UnityEntry never resolves (v1.3.0), an 8 s cadence burned ~80 s
         * of every worker cycle on class scans that always fail, delaying
         * the fallback by many minutes. */
        if (now - last_entry_scan >= (entry_seen ? 8000 : (entry_fail_count >= 5 ? 120000 : 30000))) {
            ENTRY_ROOTS roots;
            last_entry_scan = now;
            if (entry_roots(&roots)) {
                last_entry_success = now;
                entry_seen = 1;
                if (roots.world != g_world) {
                    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
                    g_ncache = 0;
                    g_nvehicles = 0;
                    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
                    /* Poses and view mappings belong to the previous scene; a
                     * recycled object address must not reuse its old anchor. */
                    memset(g_motion, 0, sizeof(g_motion));
                    g_world = roots.world;
                    g_k_world = u_klass(roots.world);
                    InterlockedExchange64((volatile LONG64*)&g_views_updater, 0);
                    InterlockedExchange64((volatile LONG64*)&g_aim_updater, 0);
                    g_cam_obj = 0;
                    last_battle_scan = now - 30000;
                    full = 1;
                }
                InterlockedExchange64((volatile LONG64*)&g_battle, (LONG64)roots.battle);
                InterlockedExchange64((volatile LONG64*)&g_battle_model,(LONG64)roots.battle_model);
                if (roots.camera) g_cam_obj = roots.camera;
                entry_fail_count = 0;
                InterlockedExchange(&g_entry_ever_ok, 1);
            } else {
                ++entry_fail_count;
            }
        }

        /* Re-seed the anchor classes from the usage slots every cycle (six
         * reads): in a fresh process game_init seeds before battle code has
         * populated them, so without this the classes stay unresolved until
         * the next game_init - which the reader never re-runs once attached.
         * When battle code initializes, the slots fill and the classes resolve
         * on the very next cycle, before any scan. */
        if (PL(g_module)) {
            if (!PL(g_k_char)) {
                uint64_t k = rr_u64(g_module + RR_SF_BATTLECHARACTERMODEL);
                if (class_token_any(k)) { class_token_learn("BattleCharacterModel", k); g_k_char = k; full = 1; }
            }
            if (!PL(g_k_world)) {
                uint64_t k = rr_u64(g_module + RR_SF_WORLDENTITIESMODEL);
                if (class_token_any(k)) { class_token_learn("WorldEntitiesModel", k); g_k_world = k; }
            }
            if (!PL(g_k_cam)) {
                uint64_t k = rr_u64(g_module + RR_SF_BATTLECAMERAMODEL);
                if (class_token_any(k)) { class_token_learn(nx_join2("BattleC","ameraModel"), k); g_k_cam = k; }
            }
        }

        /* Re-validate the class after a scene change; cheap when it holds.
         * The name re-resolution is a full-region 8-thread sweep with no
         * deadline, so a missing class must not re-arm it every worker cycle
         * (that was a second sweep storm whenever discovery was blind). The
         * shared retry cadence stretches it in the menu, and fill_entry
         * adopts the class by token from the first roster entry anyway. */
        static DWORD last_class_try;
        if (!PL(g_k_char) || !class_named(g_k_char, "BattleCharacterModel")) {
            if (now - last_class_try >= world_retry_ms()) {
                last_class_try = now;
                uint64_t k = resolve_class("BattleCharacterModel");
                if (k) { g_k_char = k; full = 1; }
            }
        }

        /* World objects are recycled during scene changes. Stop publishing the
         * old roster and locate the new one before reading characters again. */
        uint64_t world_class = 0;
        int world_invalid = !PL(g_world);
        if (!world_invalid && rr_read(g_world, &world_class, sizeof(world_class)))
            /* A retained class word is a runtime copy and easily stale, so a
             * mismatch alone must not discard the anchor: the roster reader
             * re-validates it and adopts the instance's own class word.
             */
            world_invalid = 0;
        /* The class can resolve while no instance address is known yet (the
         * UnityEntry chain fails on this build). Retry here instead of only in
         * game_init, otherwise the overlay sits at world=0 forever. */
        if (g_k_world && !PL(g_world) && now - last_world_try > 4000) {
            last_world_try = now;
            uint64_t w = find_world_instance();
            dlog("worker world_retry=0x%llX", (unsigned long long)w);
            if (PL(w)) { g_world = w; world_invalid = 0; full = 1; }
            { static LONG o; if (InterlockedIncrement(&o) <= 3)
                dlog("worker set world=0x%llX invalid=%d gk=0x%llX", (unsigned long long)g_world,
                     world_invalid, (unsigned long long)g_k_world); }
        }

        if (g_k_world && world_invalid) {
            /* Keep the old address as the hint: find_world_instance() looks
             * near it first instead of sweeping the heap. */
            uint64_t was = g_world;
            if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
            g_ncache = 0;
            g_nvehicles = 0;
            if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
            memset(g_motion, 0, sizeof(g_motion));
            g_cam_obj = 0;
            if (PL(was)) g_saved_world = was;
            find_heap_regions();
            /* Do not clear first: the fresh sweep usually has no budget left
             * after the region walk and returns 0, which then wiped a world the
             * name sweep had just found. Keep the previous value when this
             * attempt misses; the retry above owns locating a new one.
             */
            g_world = find_world_instance();
            if (!PL(g_world) && PL(was)) g_world = was;
            /* Cancel the full pass only while the world chain still has a
             * chance. Unconditionally refreshing last_full here (the first
             * version of this guard) made now-last_full stay under 40 s, so
             * the full branch never armed and the fallback never scanned.
             * When the pass is kept, leave last_full alone so the branch
             * below sees it due. */
            LONG wm_now = InterlockedCompareExchange(&g_world_misses, 0, 0);
            if (wm_now < 6 && !InterlockedCompareExchange(&g_entry_ever_ok, 0, 0)) {
                last_full = GetTickCount();
                full = 0;
            }
        }

        /* The world dictionary is authoritative and cheap. Refresh it on its
         * own cadence so a player who joins after the initial scan appears
         * without restarting the overlay; the region fallback below is only a
         * legacy path and used to publish an old roster. */
        static DWORD last_roster_refresh;
        int roster_fresh = 0;
        if (PL(g_world) && now - last_roster_refresh >= 100) {
            last_roster_refresh = now;
            if (cache_from_world() >= 0) roster_fresh = 1;
        }
        if (full) {
            last_full = now;
            find_heap_regions();                 /* VAD walk + all regions */
            instance_scan(0, 0);
            if (g_ncache == 0) last_empty_full = GetTickCount();
        } else if (g_ninst_regions > 0 && !roster_fresh) {
            /* Fast path: only the regions that held instances last time. */
            g_scan_idx = 0;
            int total = 0;
            for (int i = 0; i < g_ninst_regions; i++)
                total += scan_window(g_inst_regions[i].base,
                                     g_inst_regions[i].base + g_inst_regions[i].size);
            int limit = (total < RR_MAX_PLAYERS) ? total : RR_MAX_PLAYERS;
            int n = 0;
            for (int i = 0; i < limit; i++) {
                if (!g_stage[i].obj) continue;
                /* Same dedupe as the full scan: one roster row per entity. */
                int dup = 0;
                for (int j = 0; j < n; ++j)
                    if (g_stage[j].obj == g_stage[i].obj) { dup = 1; break; }
                if (dup) continue;
                if (n != i) g_stage[n] = g_stage[i];
                n++;
            }
            publish_cache(g_stage, n);
        } else if (!roster_fresh) {
            if (PL(g_world)) instance_scan(0, 0);
        }
        now = GetTickCount();
        if (PL(g_world) && now - last_hide_scan >= 500) {
            last_hide_scan = now;
            cache_hide_objects();
        }
        if (!g_ncache && g_k_world && now - last_world_scan >= 2000 &&
            (!entry_seen || now - last_entry_success >= 12000)) {
            last_world_scan = now;
            uint64_t current = find_world_instance();
            if (PL(current) && current != g_world) {
                g_world = current;
                if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
                g_nvehicles = 0;
                if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
                instance_scan(0, 0);
                last_battle_scan = GetTickCount() - 30000;
                last_camera_scan = GetTickCount() - 5000;
            }
        }
        int scan_vehicles = br_get()->vehicle_chams || br_get()->show_vehicle_markers;
#ifdef RR_PORT_DIAGNOSTICS
        scan_vehicles |= br_get()->show_vehicles;
#endif
        if (scan_vehicles) cache_vehicles();
        if ((br_get()->show_loot || br_get()->show_loot_nodes) && now - last_loot_scan >= 2000) {
            last_loot_scan = now;
            if (br_get()->show_loot) cache_loot(1);
            if (br_get()->show_loot_nodes) cache_loot(2);
        }

        if ((br_get()->show_containers || br_get()->show_doors || br_get()->show_dropped_loot || br_get()->show_vehicle_loot) && now - last_markers_scan >= 2000) {
            last_markers_scan = now;
            cache_world_markers();
        }

        /* Resolve the scene's slot table on the background worker, once per
         * world. Validate the world link whenever the cached object is used. */
        now = GetTickCount();
        if (PL(g_views_updater) && PL(g_battle) && !views_updater_valid(g_views_updater, g_battle)) {
            InterlockedExchange64((volatile LONG64*)&g_views_updater, 0);
            last_battle_scan = now - 5000;
        }
        if (PL(g_aim_updater) && (rr_u64(g_aim_updater + RR_OFF_AIM_BATTLE) != g_battle ||
            !class_named(rr_u64(g_aim_updater), "BattleAimTargetUpdater")))
            InterlockedExchange64((volatile LONG64*)&g_aim_updater, 0);
        if (PL(g_world) && (!PL(g_battle) || rr_u64(g_battle + RR_OFF_BATTLE_WORLD) != g_world ||
            !PL(g_views_updater) || !PL(g_aim_updater)) &&
            now - last_battle_scan >= 5000 &&
            InterlockedCompareExchange(&g_battle_scan_busy, 1, 0) == 0) {
            last_battle_scan = now;
            BATTLE_SCAN* scan = (BATTLE_SCAN*)malloc(sizeof(*scan));
            if (scan) {
                scan->world = g_world; scan->battle = g_battle; scan->nregions = g_nregions;
                memcpy(scan->regions, g_regions, sizeof(RR_HEAP) * (size_t)g_nregions);
                HANDLE thread = CreateThread(NULL, 0, battle_scan_worker, scan, 0, NULL);
                if (thread) CloseHandle(thread);
                else { free(scan); InterlockedExchange(&g_battle_scan_busy, 0); }
            } else InterlockedExchange(&g_battle_scan_busy, 0);
        }

        /* The active battle model owns the actual camera; a proximity scan can
         * otherwise select a dormant camera that happens to be nearby. */
        if (PL(g_views_updater) && PL(g_battle) &&
            views_updater_valid(g_views_updater, g_battle) && rr_u64(g_battle + RR_OFF_BATTLE_WORLD) == g_world) {
            uint64_t model = rr_u64(g_views_updater + RR_OFF_VIEWS_MODEL);
            uint64_t timing = rr_u64(model + 0x38);
            if (u_is(timing, "TimeModel")) {
                InterlockedExchange64(&g_time_model, (LONG64)timing);
                InterlockedExchange64(&g_time_world, (LONG64)g_world);
            }
            uint64_t scene_camera = rr_u64(model + RR_OFF_BATTLE_CAMERA);
            if (camera_validate(scene_camera)) g_cam_obj = scene_camera;
        }
        int camera_state = camera_near_local(g_cam_obj);
        now = GetTickCount();
        if (g_ncache && camera_state == 0 && now - last_camera_scan >= 5000) {
            last_camera_scan = now;
            find_heap_regions(); /* scene changes can allocate new regions */
            g_cam_obj = find_camera_scan();
            camera_state = camera_near_local(g_cam_obj);
            if (camera_state == 1) runtime_save();
        }
        char msg[320];
        /* The format below names five rejection counters. They were missing
         * from the argument list after a status-line rewrite, so %s consumed an
         * integer and vsnprintf called strnlen on g_ncache. That is the
         * C0000005 at rva 0x148A71 (strnlen <- scan_worker). Keep the format
         * and the arguments in one block; the SEH guard is the last line of
         * defence for a future drift. */
        __try {
            snprintf(msg, sizeof(msg),
                     "characters=%d rej=%ld/%ld/%ld/%ld f=%ld cam=%s ex=%ld markers=%d loot=%d/%d veh=%d "
                     "wm=%d/%d/%d/%d fr=%u/%u/%u/%u pose=%d/%d/%d/%d "
                     "battle=%llX views=%llX sim=%d wmiss=%ld isc=%d cur=%d [%s]",
                     g_ncache,
                     (long)InterlockedCompareExchange(&g_rej_class, 0, 0),
                     (long)InterlockedCompareExchange(&g_rej_tr, 0, 0),
                     (long)InterlockedCompareExchange(&g_rej_role, 0, 0),
                     (long)InterlockedCompareExchange(&g_rej_read, 0, 0),
                     (long)InterlockedCompareExchange(&g_rej_fault, 0, 0),
                     camera_state == 1 ? "model" : "local",
                     (long)InterlockedCompareExchange(&g_ex_count, 0, 0),
                     g_nworld_markers, g_nloot[0], g_nloot[1], g_nvehicles,
                     g_wm_dicts, g_wm_entries, g_wm_kinds, g_wm_pos,
                     rr_frame_timing(0), rr_frame_timing(1), rr_frame_timing(2),
                     rr_frame_timing(3),
                     /* fresh / reused / rig changes / oldest reuse, milliseconds */
                     rr_pose_stat(0), rr_pose_stat(1), rr_pose_stat(2), rr_pose_stat(3),
                     (unsigned long long)g_battle, (unsigned long long)g_views_updater, g_nsim_pair,
                     (long)InterlockedCompareExchange((volatile LONG*)&g_world_misses, 0, 0),
                     (int)InterlockedCompareExchange(&g_inst_scan_count, 0, 0),
                     (int)(g_nregions > 0 ? (DWORD)InterlockedCompareExchange(&g_region_cursor, 0, 0) % (DWORD)g_nregions : -1),
                     g_dbg);
            set_status("%s", msg);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            set_status("status-format-fault");
        }
    }
    return 0;
}

/* Camera scan. */

typedef struct { uint64_t lo, hi; volatile LONG found; uint64_t addr; } CAM_CTX;

static DWORD WINAPI cam_scan_thread(LPVOID param) {
    CAM_CTX* c = (CAM_CTX*)param;
    static __declspec(thread) uint8_t buf[0x10000];
    for (uint64_t a = c->lo; a < c->hi; a += sizeof(buf)) {
        if (InterlockedCompareExchange(&c->found, 0, 0)) return 0;
        size_t n = (size_t)((c->hi - a) < sizeof(buf) ? (c->hi - a) : sizeof(buf));
        if (!rr_read(a, buf, n)) continue;
        for (size_t i = 0; i + 8 <= n; i += 8) {
            uint64_t v;
            memcpy(&v, buf + i, 8);
            if (v != g_k_cam) continue;
            uint64_t p = a + i;
            if (camera_validate(p)) { c->addr = p; InterlockedExchange(&c->found, 1); return 0; }
        }
    }
    return 0;
}

static uint64_t find_camera_scan(void) {
    if (!g_k_cam) return 0;

    /* Use distance from the local player as a camera-selection heuristic to
     * reduce matches on dormant preview cameras.
     */
    float lp[3];
    int have_lp = 0;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    for (int i = 0; i < g_ncache; i++) {
        if (!g_cache[i].local) continue;
        if (rr_read(g_cache[i].tr + RR_OFF_CTM_X, lp, sizeof(lp))) have_lp = 1;
        break;
    }
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    if (!have_lp) return 0;

    uint64_t best = 0;
    float best_d = 1e30f;
    static uint8_t buf[0x10000];
    /* The live camera usually shares the active world's heap neighborhood.
     * Search it first; fall back to all regions when it is elsewhere. */
    for (int pass = 0; pass < 2; ++pass) {
      uint64_t radius = 512ULL << 20;
      uint64_t near_lo = g_world > radius ? g_world - radius : 0;
      uint64_t near_hi = g_world + radius;
      for (int r = 0; r < g_nregions; r++) {
        uint64_t lo = g_regions[r].base, hi = lo + g_regions[r].size;
        if (g_regions[r].size < 0x1000) continue;
        if (pass == 0 && PL(g_world)) {
            if (lo < near_lo) lo = near_lo;
            if (hi > near_hi) hi = near_hi;
            if (lo >= hi) continue;
        } else if (pass == 0) continue;
        for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
            size_t sz = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
            if (!rr_read(a, buf, sz)) continue;
            for (size_t i = 0; i + 8 <= sz; i += 8) {
                uint64_t v;
                memcpy(&v, buf + i, 8);
                if (v != g_k_cam) continue;
                uint64_t c = a + i;
                if (!camera_validate(c)) continue;
                float cp[3];
                if (!rr_read(c + RR_OFF_CAM_POS, cp, sizeof(cp))) continue;
                float d;
                if (have_lp) {
                    float dx = cp[0] - lp[0], dy = cp[1] - lp[1], dz = cp[2] - lp[2];
                    d = sqrtf(dx * dx + dy * dy + dz * dz);
                } else {
                    d = 0.0f;              /* no local entity: first valid wins */
                }
                if (d < best_d) { best_d = d; best = c; }
            }
        }
      }
      if (best && best_d < 30.0f) break;
    }
    if (best_d >= 30.0f) best = 0;
    if (best) snprintf(g_dbg, sizeof(g_dbg), "cam=%llX d=%.1f", (unsigned long long)best, best_d);
    return best;
}

/* World/dictionary. */
/* The authoritative roster is WorldEntitiesModel._battleCharacters (+0x18).
 * Scanning for character objects also finds the pre-allocated "not spawned"
 * set, which reads as markers on people who are not in the world. */

/* A roster container is a Dictionary: a class pointer, then the array and count
 * pair. The name check can miss when the class pointer is a freed runtime copy,
 * so the shape is checked first and only the name is treated as optional. */
static int dict_looks_valid(uint64_t dict) {
    if (!PL(dict)) return 0;
    uint64_t arr = rr_u64(dict + U_DICT_ENTRIES);
    int count = rr_i32(dict + U_DICT_COUNT);
    if (!PL(arr) || count <= 0 || count > 8192) return 0;
    uint64_t k = rr_u64(dict);
    char nm[64] = {0};
    if (PL(k)) u_class_name(k, nm, sizeof(nm));
    if (nm[0]) return strstr(nm, "Dictionary") != NULL;
    return 1;   /* shape matched, name unreadable */
}

/* The roster header is valid when the entries array and the count are both
 * readable. Unlike dict_looks_valid this accepts an empty dictionary, because
 * a live world in the lobby legitimately has a zero-count roster. */
static int dict_header_ok(uint64_t dict, int* used) {
    if (!PL(dict)) return 0;
    /* A fresh dictionary may keep a null _entries array until the first
     * insert; count 0 with a readable header is still a live (empty) roster. */
    int count = 0;
    if (!rr_read(dict + U_DICT_COUNT, &count, sizeof(count)) ||
        count < 0 || count > 8192) return 0;
    if (count > 0 && !PL(rr_u64(dict + U_DICT_ENTRIES))) return 0;
    if (used) *used = count;
    return 1;
}

/* Resolve the battle roster. Live-verified order: the fixed slot first, then
 * the legacy shape scan. The scan alone latched unrelated dictionaries from
 * world+0x10..0xC0 and published an empty roster while the real one sat at
 * 0x488, which is the "world valid, characters=0" regression. */
static uint64_t world_roster_dict(uint64_t world, uint64_t* off_out, int* used_out) {
    int used = 0;
    if (!PL(world)) return 0;
    uint64_t dict = rr_u64(world + RR_OFF_WEM_BATTLE_CHARS);
    if (dict_header_ok(dict, &used)) {
        if (off_out) *off_out = RR_OFF_WEM_BATTLE_CHARS;
        if (used_out) *used_out = used;
        dlog("[roster] w=%llx o=488 d=%llx used=%d",
             (unsigned long long)world, (unsigned long long)dict, used);
        return dict;
    }
    dlog("[roster] w=%llx 488=%llx bad n480=%llx n490=%llx",
         (unsigned long long)world, (unsigned long long)dict,
         (unsigned long long)rr_u64(world + 0x480),
         (unsigned long long)rr_u64(world + 0x490));
    for (uint64_t o = 0x10; o <= 0xC0; o += 8) {
        uint64_t cand = rr_u64(world + o);
        if (!dict_looks_valid(cand) || !dict_header_ok(cand, &used)) continue;
        if (off_out) *off_out = o;
        if (used_out) *used_out = used;
        return cand;
    }
    return 0;
}

/* Il2CppClass metadata layout for this build. Verified against a live process
 * with the --layout probe: the FieldInfo table is at +0x78, entries are 0x18
 * apart and the name pointer is the first member. The count stays a low word at
 * +0x120. The previous build had the table at +0x80 with a 0x20 stride, which
 * is why the field-based validation silently rejected every candidate after the
 * metadata revision. */
#define U_CLASS_FIELDS 0x78u
#define U_FIELD_STRIDE 0x18u
#define U_CLASS_FIELD_COUNT 0x120u

/* Look for a field name in a class's metadata. Property fields appear as
 * compiler-generated backing fields such as "<Transform>k__BackingField", so
 * the stem is matched rather than the exact name. */
/* Field names live in the metadata blob inside GameAssembly.dll, so both the
 * FieldInfo array and every name pointer it holds are module addresses. The
 * slot, the entry stride and the name offset inside an entry all moved with the
 * metadata revision, so the search is structural rather than fixed: try every
 * pointer slot, every plausible stride and both name offsets, and keep the
 * first run that yields several in-module name pointers. */
static int class_has_field(uint64_t klass, const char* want) {
    static const int strides[] = { 0x18, 0x20, 0x10, 0x28 };
    int count = (int)(rr_u32(klass + U_CLASS_FIELD_COUNT) & 0xFFFFu);
    if (count <= 0 || count > 512) count = 96;
    if (count > 64) count = 64;
    if (!PL(klass)) return 0;
    for (uint64_t off = 0x30; off <= 0x160; off += 8) {
        uint64_t tbl = rr_u64(klass + off);
        /* The slot can hold the class itself (self-reference), so follow one
         * level when it does and search that view instead. */
        uint64_t inner = PL(tbl) ? rr_u64(tbl + U_CLASS_FIELDS) : 0;
        uint64_t views[2];
        int nviews = 0;
        if (tbl >= g_module && tbl < g_module + (uint64_t)g_module_size) views[nviews++] = tbl;
        if (inner >= g_module && inner < g_module + (uint64_t)g_module_size) views[nviews++] = inner;
        for (int vi = 0; vi < nviews; ++vi) {
        tbl = views[vi];
        for (size_t z = 0; z < sizeof(strides) / sizeof(strides[0]); ++z) {
            for (int nameOff = 0; nameOff <= 0x10; nameOff += 0x10) {
                int names = 0, hit = 0;
                for (int i = 0; i < count; ++i) {
                    uint64_t np = rr_u64(tbl + (uint64_t)i * (uint64_t)strides[z] + (uint64_t)nameOff);
                    if (np < g_module || np >= g_module + (uint64_t)g_module_size) break;
                    char name[96] = {0};
                    if (rr_cstr(np, name, sizeof(name)) <= 0) break;
                    unsigned char c0 = (unsigned char)name[0];
                    if (c0 < 0x20 || c0 > 0x7E) break;
                    if (++names >= 6 && !hit) {
                        /* Wrong combinations fizzle out after one or two entries. */
                        break;
                    }
                    if (strstr(name, want)) { hit = 1; break; }
                }
                if (hit) return 1;
                if (names >= 6) return 0;   /* real table, field absent */
            }
        }
        }
    }
    return 0;
}

static int probe_world_class(uint64_t klass) {
    /* Static metadata check instead of hunting for an instance. The previous
     * full-address-space sweep took tens of seconds on a cold process and ran
     * once per candidate class. The field names uniquely identify the model. */
    char nm[128] = {0};
    u_class_name(klass, nm, sizeof(nm));
    int name_ok = _stricmp(nm, "WorldEntitiesModel") == 0;
    int battles = class_has_field(klass, "_battleCharacters");
    int others = class_has_field(klass, "_vehicles") || class_has_field(klass, "_loots");
    /* Same reasoning as probe_class: the name is the signal, field names are
     * corroboration only, and they no longer resolve after the metadata move. */
    (void)battles; (void)others;
    if (!name_ok) {
        dlog("probe_world reject 0x%llX name='%s' fields=0x%llX count=%d bc=%d o=%d",
             (unsigned long long)klass, nm, (unsigned long long)rr_u64(klass + 0x80),
             (int)(rr_u32(klass + 0x120) & 0xFFFFu), battles, others);
        return 0;
    }
    return 1;
}

/* True when some object in the last scan carries `klass` as its class word. */
/* True when a live object carries `klass` as its class word. A real class is
 * referenced by instances; the freed copies are not. Only the roster-bearing
 * objects matter here, so the probe looks straight at their class word.
 */
/* A world is live when its roster dictionary holds at least one entry. */
static int roster_live(uint64_t w, uint64_t* arrOut, int* cntOut) {
    for (uint64_t o = 0x10; o <= 0xC0; o += 8) {
        uint64_t d = rr_u64(w + o);
        if (!dict_looks_valid(d)) continue;
        int n = 0, st = 0;
        uint64_t e = 0;
        if (!u_dict(d, &n, &e, &st) || n <= 0) continue;
        if (arrOut) *arrOut = e;
        if (cntOut) *cntOut = n;
        return 1;
    }
    return 0;
}

/* Cheap check: is `klass` the class word of an object that also carries a live
 * roster? Only the handful of name-hit neighbourhoods is inspected, so this is
 * affordable per candidate.
 */
static int class_referenced(uint64_t klass) {
    LONG n = g_nhits < MAX_HITS ? g_nhits : MAX_HITS;
    if (n > 8) n = 8;   /* a handful of neighbourhoods is enough */
    for (LONG i = 0; i < n; i++) {
        /* Hits point at the name string; the owning object is nearby, so probe a
         * small window instead of the whole heap. */
        uint64_t base = g_hits[i] & ~(uint64_t)0xF;
        for (uint64_t o = 0; o < 0x40; o += 8) {
            uint64_t obj = base - o;
            if (!PL(obj)) continue;
            if (rr_u64(obj) != klass) continue;
            for (uint64_t d = 0x10; d <= 0xC0; d += 8)
                if (dict_looks_valid(rr_u64(obj + d))) return 1;
        }
    }
    return 0;
}

static uint64_t resolve_world_class(void) {
    /* Retry across slices like resolve_named_class: a single pass stops at
     * whatever hits the first window, and a name that only appears further on
     * would be missed. */
    for (int attempt = 0; attempt < 6; ++attempt) {
        collect_hits("WorldEntitiesModel");
        dlog("resolve_world attempt=%d hits=%ld", attempt,
             (long)(g_nhits < MAX_HITS ? g_nhits : MAX_HITS));
        if (!g_nhits) continue;
        collect_candidates("WorldEntitiesModel");
        /* Prefer the most class-like candidate: a real Il2CppClass carries a
         * plausible instance size and a readable statics blob, while a stray
         * object that merely carries the name carries neither. Accepting the
         * first name match picked such a stray and the scanner then waited for a
         * class word that never appears.
         */
        int best = -1, best_score = -1;
        for (int i = 0; i < g_ncands; i++) {
            if (!probe_world_class(g_cands[i])) continue;
            uint32_t inst = rr_u32(g_cands[i] + U_CLASS_INST_SIZE);
            uint64_t st = rr_u64(g_cands[i] + U_CLASS_STATIC);
            int score = (inst > 0x20 && inst < 0x4000) ? 2 : 0;
            if (PL(st)) score++;
            if (st >= g_module && st < g_module + (uint64_t)g_module_size) score += 2;
            /* Strongest signal: a live object actually carries this pointer as its
             * class word. The accepted candidates are runtime copies, and only the
             * one referenced by an instance is the class the game is using.
             */
            if (class_referenced(g_cands[i])) score += 8;
            /* Strongest signal of a real Il2CppClass: a readable FieldInfo
             * array at +0x80 (0x20-stride entries whose name pointers resolve
             * to printable strings). Stray name-carrying objects from a heap
             * copy of the metadata score high on the checks above but never
             * have this, which is how a wrong class got picked after the
             * v1.3.0 update. */
            {
                uint64_t flds = rr_u64(g_cands[i] + 0x80);
                if (PL(flds)) {
                    int good = 0;
                    for (int f = 0; f < 6; ++f) {
                        uint64_t np = rr_u64(flds + (uint64_t)f * 0x20);
                        char fb[24] = {0};
                        if (PL(np) && rr_cstr(np, fb, sizeof fb) && fb[0] >= 0x20 &&
                            (unsigned char)fb[0] <= 0x7E)
                            ++good;
                    }
                    if (good >= 4) score += 16;
                }
            }
            if (score > best_score) { best_score = score; best = i; }
        }
        if (best >= 0) {
            for (int i = 0; i < g_ncands; i++)
                if (probe_world_class(g_cands[i]))
                    dlog("resolve_world cand=0x%llX inst=%X statics=%llX",
                         (unsigned long long)g_cands[i], rr_u32(g_cands[i] + U_CLASS_INST_SIZE),
                         (unsigned long long)rr_u64(g_cands[i] + U_CLASS_STATIC));
            dlog("resolve_world chosen=0x%llX score=%d",
                 (unsigned long long)g_cands[best], best_score);
            return g_cands[best];
        }
        collect_hits_clear_hint();
    }
    dlog("resolve_world no candidate accepted");
    return 0;
}

/* Scan one address range for a world instance. Split out so the hinted pass
 * below reuses exactly the same validation rather than keeping a second copy. */
/* Overall deadline for one world resolution attempt. Each stage shares it, so
 * a scene change cannot hold the worker through several full sweeps. */
static DWORD g_world_scan_deadline = 0;
/* Next address of the fallback sweep, so attempts resume instead of restarting. */
static uint64_t g_world_scan_next = 0;
/* Region-based fallback: address gaps between regions (including the DLL space
 * near the top of the address range) would otherwise be walked 64 MB at a time
 * and the sweep would never reach the game's heaps. */
static volatile LONG g_world_region_cursor = 0;
static uint64_t      g_world_slice_off = 0;

typedef struct {
    volatile LONG stop;
    volatile LONG found;
    uint64_t      result;
    volatile LONG best_live;
    uint64_t      best;
    DWORD         deadline;
} WORLD_SCAN;

typedef struct { WORLD_SCAN* shared; uint64_t lo, hi; } WORLD_RANGE;

static DWORD WINAPI world_scan_thread(LPVOID arg) {
    WORLD_RANGE* r = (WORLD_RANGE*)arg;
    WORLD_SCAN* s = r->shared;
    static __declspec(thread) uint8_t buf[0x10000];
    for (uint64_t a = r->lo; a < r->hi; a += sizeof(buf)) {
        if (InterlockedCompareExchange(&s->stop, 0, 0)) break;
        if (s->deadline && (DWORD)GetTickCount() > s->deadline) break;
        size_t sz = (size_t)((r->hi - a) < sizeof(buf) ? (r->hi - a) : sizeof(buf));
        if (!rr_read(a, buf, sz)) continue;
        for (size_t i = 0; i + 8 <= sz; i += 8) {
            uint64_t v;
            memcpy(&v, buf + i, 8);

            /* Two match modes.
             *
             * Class word: the object at `v` starts with the class pointer. That
             * is the cheap path, but the accepted class pointer is itself a
             * freed-and-reallocated runtime copy (it differs every spawn and its
             * own +0x00 is zero), so an exact compare misses the live instances.
             *
             * Structure: the object at `v` has a Dictionary at any field slot
             * holding a live BattleCharacterModel. That is what actually
             * identifies a roster owner and does not depend on the class value.
             */
            uint64_t w = v;
            uint64_t dict = 0;
            uint64_t dictOff = 0;
            int byClass = (v == g_k_world);

            for (uint64_t o = 0x10; o <= 0xC0 && !dict; o += 8) {
                uint64_t cand2 = rr_u64(w + o);
                if (dict_looks_valid(cand2)) { dict = cand2; dictOff = o; }
            }
            if (!dict && byClass) {
                if (!dict_looks_valid(dict)) continue;
            }
            if (!dict) continue;
            {
                static LONG seen;
                if (InterlockedCompareExchange(&seen, 1, 0) == 0)
                    dlog("world_scan found w=0x%llX off=0x%llX byClass=%d gk=0x%llX",
                         (unsigned long long)w, (unsigned long long)dictOff,
                         byClass, (unsigned long long)g_k_world);
            }
            {
                int n = 0, stride = 0, live = 0, has_local = 0;
                uint64_t entries = 0;
                if (!u_dict(dict, &n, &entries, &stride) || n > 4096) continue;
                {
                    static LONG st;
                    if (stride != 0x18 && InterlockedIncrement(&st) <= 3)
                        dlog("world_scan badstride=%d n=%d w=0x%llX", stride, n,
                             (unsigned long long)w);
                }
                if (stride != 0x18) continue;
                for (int k = 0; k < n; ++k) {
                    uint64_t obj = rr_u64(entries + (uint64_t)k * stride + 0x10);
                    if (!PL(obj) || rr_u64(obj) != g_k_char) continue;
                    ++live;
                    if (PL(rr_u64(obj + RR_OFF_CHAR_PBM))) has_local = 1;
                }
                if (live == 0) {
                    static LONG lv;
                    if (InterlockedIncrement(&lv) <= 3)
                        dlog("world_scan nolive n=%d w=0x%llX", n, (unsigned long long)w);
                    continue;
                }
                if (has_local) {
                    if (InterlockedCompareExchange(&s->found, 1, 0) == 0) s->result = w;
                    InterlockedExchange(&s->stop, 1);
                    return 0;
                }
                if (live > s->best_live) { s->best_live = live; s->best = w; }
            }
        }
    }
    return 0;
}

static uint64_t world_scan_range(uint64_t lo, uint64_t hi) {
    if (!g_k_world || hi <= lo) return 0;
    uint8_t buf[0x10000];
    uint64_t best = 0;
    LONG best_n = -1;
    int best_local = 0;
    for (int r = 0; r < g_nregions; r++) {
        uint64_t rlo = g_regions[r].base, rhi = rlo + g_regions[r].size;
        if (g_regions[r].size < 0x1000) continue;
        if (rhi <= lo || rlo >= hi) continue;
        uint64_t a0 = (rlo > lo ? rlo : lo) & ~(uint64_t)7;
        uint64_t a1 = rhi < hi ? rhi : hi;
        for (uint64_t a = a0; a < a1; a += sizeof(buf)) {
            if ((DWORD)GetTickCount() > g_world_scan_deadline) return best;
            size_t sz = (size_t)((a1 - a) < sizeof(buf) ? (a1 - a) : sizeof(buf));
            if (!rr_read(a, buf, sz)) continue;
            for (size_t i = 0; i + 8 <= sz; i += 8) {
                uint64_t v;
                memcpy(&v, buf + i, 8);
                if (v != g_k_world) continue;
                uint64_t w = a + i;
                uint64_t dict = rr_u64(w + RR_OFF_WEM_BATTLE_CHARS);
                if (!dict_looks_valid(dict)) continue;
                int n = 0, stride = 0, live = 0, has_local = 0;
                uint64_t entries = 0;
                if (!u_dict(dict, &n, &entries, &stride) || n > 4096 || stride != 0x18) continue;
                for (int k = 0; k < n; ++k) {
                    uint64_t obj = rr_u64(entries + (uint64_t)k * stride + 0x10);
                    if (!PL(obj) || rr_u64(obj) != g_k_char) continue;
                    ++live;
                    if (PL(rr_u64(obj + RR_OFF_CHAR_PBM))) has_local = 1;
                }
                if (has_local > best_local || (has_local == best_local && live > best_n)) {
                    best_local = has_local; best_n = live; best = w;
                }
            }
        }
    }
    return best_local ? best : 0;
}

/* Parallel world sweep: the single-threaded pass covered a fraction of the
 * multi-GB heap per 20 s budget, which is what made warmup take minutes
 * after every game restart. Workers pull regions from an atomic index and
 * each returns its own best candidate; the merge below prefers a world
 * whose roster contains the local player, then the largest live roster.
 */
typedef struct {
    volatile LONG next_region;   /* atomic region index */
    int nregions;
    const RR_HEAP* regions;
    DWORD deadline;              /* absolute GetTickCount cutoff */
    uint64_t k_world;
    uint64_t k_char;
    uint64_t module_base, module_end;
    uint64_t best;               /* per-worker best candidate */
    int best_local, best_n;
    LONG regions_done;           /* for cursor bookkeeping */
    int last_region;
} WORLD_SWEEP_CTX;

static int world_candidate_ok(uint64_t w, uint64_t k_char,
                               int* out_local, int* out_n) {
    uint64_t dict = rr_u64(w + RR_OFF_WEM_BATTLE_CHARS);
    if (!dict_looks_valid(dict)) return 0;
    int n = 0, stride = 0, live = 0, has_local = 0;
    uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n > 4096 || stride != 0x18) return 0;
    for (int k = 0; k < n; ++k) {
        uint64_t obj = rr_u64(entries + (uint64_t)k * stride + 0x10);
        if (!PL(obj) || rr_u64(obj) != k_char) continue;
        ++live;
        if (PL(rr_u64(obj + RR_OFF_CHAR_PBM))) has_local = 1;
    }
    *out_local = has_local;
    *out_n = live;
    return live > 0;
}

static DWORD world_sweep_body(WORLD_SWEEP_CTX* c);
static DWORD WINAPI world_sweep_thread(LPVOID p) {
    WORLD_SWEEP_CTX* c = (WORLD_SWEEP_CTX*)p;
    int prev = rr_bg_priority_enter();
    DWORD r = world_sweep_body(c);
    rr_bg_priority_leave(prev);
    return r;
}
static DWORD world_sweep_body(WORLD_SWEEP_CTX* c) {
    uint8_t buf[0x10000];
    for (;;) {
        int r = InterlockedIncrement(&c->next_region) - 1;
        if (r >= c->nregions) break;
        if ((DWORD)GetTickCount() > c->deadline) break;
        const RR_HEAP* rg = &c->regions[r];
        if (rg->size < 0x10000) continue;
        if (rg->base >= c->module_base && rg->base < c->module_end) continue;
        /* Per-region slice so one huge region cannot eat the whole pass. */
        DWORD regionDeadline = GetTickCount() + 600;
        for (uint64_t o = 0; o < rg->size; o += sizeof(buf)) {
            if ((DWORD)GetTickCount() > regionDeadline ||
                (DWORD)GetTickCount() > c->deadline) break;
            size_t n = (size_t)((rg->size - o) < sizeof(buf) ? (rg->size - o) : sizeof(buf));
            if (!rr_read(rg->base + o, buf, n)) break;
            for (size_t i = 0; i + 8 <= n; i += 8) {
                uint64_t kk;
                memcpy(&kk, buf + i, 8);
                if (!PL(kk)) continue;
                /* Exact class compare first (the common case); the resolved
                 * class can be a freed runtime copy, so a qword that fails it
                 * still gets the name test before being rejected - the same
                 * tolerance the old serial sweep had. */
                if (kk != c->k_world) {
                    uint64_t np5 = rr_u64(kk + U_CLASS_NAME);
                    if (!PL(np5)) continue;
                    char kn[40] = {0};
                    if (!rr_cstr(np5, kn, sizeof kn)) continue;
                    if (strcmp(kn, "WorldEntitiesModel") != 0) continue;
                }
                uint64_t w = rg->base + o + i;
                int loc = 0, live = 0;
                if (!world_candidate_ok(w, c->k_char, &loc, &live)) continue;
                if (loc > c->best_local || (loc == c->best_local && live > c->best_n)) {
                    c->best_local = loc; c->best_n = live; c->best = w;
                }
            }
        }
        InterlockedIncrement(&c->regions_done);
        c->last_region = r;
    }
    return 0;
}

/* Choose a validated world candidate using its roster size.
 * Search near the previous address first because scene replacements may be
 * allocated nearby; fall back to committed regions if the local search fails.
 * This is a discovery heuristic, not proof that a candidate is active.
 */
static uint64_t find_world_instance(void) {
    if (!g_k_world) {
        /* The class resolving to zero is itself a broken-chain data point:
         * game_reattach_reset clears it on transient visibility failures and
         * this exit previously did not count, which kept the fallback gate
         * closed indefinitely. */
        InterlockedIncrement(&g_world_misses);
        return 0;
    }
    /* Only trust the saved address when it came from this same process: after
     * a game restart it is a stale pointer into a dead heap and the window
     * sweep would be wasted work. */
    uint64_t hint = PL(g_world) ? g_world
                                : (g_saved_pid == g_rr_pid ? g_saved_world : 0);
    if (PL(hint)) {
        const uint64_t window = 0x08000000ull;   /* 128 MB either side */
        uint64_t lo = hint > window ? hint - window : 0;
        /* Own budget: the hint window is stale after a respawn and would
         * otherwise leave nothing for the sweep below.
         */
        g_world_scan_deadline = GetTickCount() + 700;
        uint64_t found = world_scan_range(lo, hint + window);
        if (found) return found;
    }
    /* Name-based sweep from a rotating cursor. The class pointer is a runtime
     * copy that differs per spawn, so an exact compare walks past the live
     * instances; matching the object's own class name does not. The cursor is
     * needed because a 3 s budget cannot cover a multi-GB heap in one pass.
     */
    /* A broken chain (many misses) still needs a sweep that can actually
     * finish the rotation: at 2 s the workers covered only a few hundred MB
     * per cycle while the heap is multi-GB, so the live world was reached
     * only after hours of cycling (observed wmiss=100+ with world=0 the
     * whole session). 8 s keeps the pass bounded but lets the cursor
     * rotation converge in minutes; the roster fill continues after the
     * wait since the worker loop runs on its own cadence. */
    g_world_scan_deadline = GetTickCount() +
        (InterlockedCompareExchange(&g_world_misses, 0, 0) >= 1 ? 8000 : 20000);
    if (g_nregions <= 0) { InterlockedIncrement(&g_world_misses); return 0; }
    static LONG sweeps;
    if (InterlockedIncrement(&sweeps) <= 8)
        dlog("world_sweep start regs=%d cur=%ld", g_nregions,
             (long)InterlockedCompareExchange(&g_world_cursor, 0, 0));
    /* Parallel pass: workers share the region list through an atomic index.
     * The old serial loop spent its 20 s budget on a handful of regions; with
     * SCAN_THREADS workers the same budget covers the heap ~8x faster, which
     * is what turns a multi-minute warmup into a single pass. */
    WORLD_SWEEP_CTX c;
    memset(&c, 0, sizeof c);
    LONG sweep_cur = (LONG)(DWORD)InterlockedCompareExchange(&g_world_cursor, 0, 0);
    if (g_nregions > 0) sweep_cur %= g_nregions;
    c.next_region = sweep_cur;
    c.nregions = g_nregions;
    c.regions = g_regions;
    c.deadline = g_world_scan_deadline;
    c.k_world = g_k_world;
    c.k_char = g_k_char;
    c.module_base = g_module;
    c.module_end = g_module + (uint64_t)g_module_size;
    HANDLE th[SCAN_THREADS];
    int started = 0;
    for (int i = 0; i < SCAN_THREADS; i++) {
        th[i] = rr_thread_start(world_sweep_thread, &c);
        if (th[i]) ++started;
    }
    if (!started) world_sweep_thread(&c);   /* degraded single-thread path */
    for (int i = 0; i < SCAN_THREADS; i++)
        if (th[i]) { WaitForSingleObject(th[i], INFINITE); CloseHandle(th[i]); }
    if (PL(c.best)) {
        /* Adopt the instance's own class word: the resolved class is a freed
         * copy, so leaving it set makes every later compare fail. */
        g_k_world = rr_u64(c.best);
        static LONG once3;
        if (InterlockedCompareExchange(&once3, 1, 0) == 0)
            dlog("world_by_name w=0x%llX local=%d n=%d k=0x%llX",
                 (unsigned long long)c.best, c.best_local, c.best_n,
                 (unsigned long long)g_k_world);
        InterlockedExchange(&g_world_cursor, 0);
        InterlockedExchange(&g_world_misses, 0);
        return c.best;
    }
    /* Advance, don't reset: the cursor is what makes a short-budget sweep
     * cover the heap over successive cycles. Resetting to 0 after a failure
     * re-scanned the same region prefix every 2 s cycle (misses >= 6 shrink
     * the budget) and never reached the live world instance - the overlay
     * stayed worldless forever after a game update moved it. Park the
     * cursor where the workers actually stopped. */
    InterlockedExchange(&g_world_cursor,
        (LONG)(DWORD)InterlockedCompareExchange(&c.next_region, 0, 0));
    InterlockedIncrement(&g_world_misses);
    dlog("world_sweep done none");
    return 0;
}

/* Fill the cache from the roster dictionary. */
/* Battle scene entities. */
/* BattleEntitiesModel is the scene-level container: it holds the entity map at
 * +0x50, a reference to the world entities model at +0x60 and the local player
 * at +0xD0. Reading that map avoids depending on which WorldEntitiesModel
 * instance happens to be current. */
static uint64_t g_k_battle = 0;

static int views_updater_valid(uint64_t updater, uint64_t battle) {
    /* Shape-first: the class name is a per-scene runtime copy and can be
     * unreadable while the object is live. The slot links and the character
     * view dictionary are enough to identify the updater. */
    if (!PL(updater) || !PL(battle) || rr_u64(updater + RR_OFF_VIEWS_BATTLE) != battle) return 0;
    uint64_t model=rr_u64(updater+RR_OFF_VIEWS_MODEL);
    if (!PL(model)) return 0;
    uint64_t model_battle = rr_u64(model + RR_OFF_BATTLE_ENTITIES);
    if (PL(model_battle) && model_battle != battle) return 0;
    uint64_t dict = rr_u64(updater + RR_OFF_VIEWS_CHARACTERS);
    int n = 0, stride = 0; uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride) || stride != 0x18 || n < 0 || n > 4096) return 0;
    return 1;
}

/* Live BattleCharacterEntityView objects, read from the same dictionary the
 * roster walk uses. In-game chams needs the managed view pointers, and Unity's
 * scene queries (Object.FindObjectsByType) are main-thread only: calling them
 * from an injected worker faults inside the scene graph. This is memory reads
 * against the game's own container, so it is safe from any thread. */
int rr_character_views(uint64_t* out, int capacity) {
    if (!out || capacity <= 0) return 0;
    uint64_t updater = g_views_updater, battle = g_battle;
    if (!views_updater_valid(updater, battle) || rr_u64(battle + RR_OFF_BATTLE_WORLD) != g_world)
        return 0;
    uint64_t dict = rr_u64(updater + RR_OFF_VIEWS_CHARACTERS), entries = 0;
    int n = 0, stride = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n > 4096 || stride != 0x18) return 0;
    int count = 0;
    for (int i = 0; i < n && count < capacity; ++i) {
        uint8_t e[0x18]; uint64_t view;
        if (!rr_read(entries + (uint64_t)i * 0x18, e, sizeof(e))) continue;
        memcpy(&view, e + 0x10, 8);
        if (!PL(view) || !class_named(rr_u64(view), "BattleCharacterEntityView")) continue;
        int seen = 0;
        for (int k = 0; k < count; ++k) if (out[k] == view) { seen = 1; break; }
        if (!seen) out[count++] = view;
    }
    return count;
}

typedef struct { uint64_t needle, world, result; int updater; volatile LONG found; } SCENE_SEARCH;
typedef struct { SCENE_SEARCH* shared; uint64_t lo, hi; } SCENE_RANGE;
static DWORD WINAPI scene_search_thread(LPVOID arg) {
    SCENE_RANGE* range=(SCENE_RANGE*)arg; SCENE_SEARCH* q=range->shared;
    uint8_t buf[0x10000];
    for (uint64_t a=range->lo; a<range->hi; a+=sizeof(buf)) {
        if (InterlockedCompareExchange(&q->found,0,0) || q->world!=g_world) break;
        size_t n=(size_t)((range->hi-a)<sizeof(buf)?range->hi-a:sizeof(buf));
        if (!rr_read(a,buf,n)) continue;
        for (size_t i=0;i+8<=n;i+=8) {
            uint64_t value; memcpy(&value,buf+i,8);
            uint64_t off=q->updater==2?RR_OFF_AIM_BATTLE:
                (q->updater==3?RR_OFF_VIEWS_MODEL:(q->updater?RR_OFF_VIEWS_BATTLE:RR_OFF_BATTLE_WORLD));
            if (value!=q->needle || a+i<off) continue;
            uint64_t obj=a+i-off;
            int valid=q->updater==2 ? (class_named(rr_u64(obj),"BattleAimTargetUpdater") &&
                                      class_named(rr_u64(rr_u64(obj+RR_OFF_AIM_BRAIN)),"CinemachineBrain"))
                : q->updater ? (views_updater_valid(obj,g_battle) && PL(rr_u64(obj+RR_OFF_VIEWS_CHARACTERS)))
                : (class_named(rr_u64(obj),"BattleEntitiesModel") && PL(rr_u64(obj+RR_OFF_BATTLE_SLOTS)));
            if (valid && q->world==g_world && InterlockedCompareExchange(&q->found,1,0)==0) { q->result=obj; return 0; }
        }
    }
    return 0;
}
static uint64_t scene_search(const BATTLE_SCAN* scan, uint64_t needle, int updater) {
    if (!PL(needle)) return 0;
    for (int pass=0;pass<2;++pass) for (int r=0;r<scan->nregions;++r) {
        uint64_t lo=scan->regions[r].base, hi=lo+scan->regions[r].size;
        uint64_t nearlo=needle>0x40000000ULL?needle-0x40000000ULL:0, nearhi=needle+0x40000000ULL;
        if (pass==0) { if (lo<nearlo) lo=nearlo; if (hi>nearhi) hi=nearhi; }
        else if (lo>=nearlo && hi<=nearhi) continue;
        if (hi<=lo || hi-lo<8) continue;
        SCENE_SEARCH q={0}; q.needle=needle; q.world=scan->world; q.updater=updater;
        if (hi-lo < 0x100000) {
            SCENE_RANGE one={&q,lo,hi}; scene_search_thread(&one);
            if (q.result) return q.result;
            if (scan->world!=g_world) return 0;
            continue;
        }
        SCENE_RANGE ranges[SCAN_THREADS]; HANDLE threads[SCAN_THREADS]={0};
        uint64_t words=(hi-lo)/8;
        for (int i=0;i<SCAN_THREADS;++i) {
            ranges[i].shared=&q; ranges[i].lo=lo+(words*(uint64_t)i/SCAN_THREADS)*8;
            ranges[i].hi=lo+(words*(uint64_t)(i+1)/SCAN_THREADS)*8;
            threads[i]=rr_thread_start(scene_search_thread,&ranges[i]);
            if (!threads[i]) scene_search_thread(&ranges[i]);
        }
        for (int i=0;i<SCAN_THREADS;++i) if (threads[i]) { WaitForSingleObject(threads[i],INFINITE); CloseHandle(threads[i]); }
        if (q.result) return q.result;
        if (scan->world!=g_world) return 0;
    }
    return 0;
}
static uint64_t find_battle_for_world(const BATTLE_SCAN* scan) { return scene_search(scan,scan->world,0); }
/* Scan a bounded window around the battle model for a managed instance.
 * The updater is allocated next to the battle heap; this avoids the 1.2 TB
 * VAD walk that made find_heap_regions unusable on a fresh attach. */
static uint64_t find_instance_near(uint64_t klass, uint64_t center, uint64_t span) {
    if (!PL(klass) || !PL(center)) return 0;
    uint64_t lo = center > span ? center - span : 0x10000;
    uint64_t hi = center + span;
    static uint8_t buf[0x10000];
    for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
        size_t n = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
        if (!rr_read(a, buf, n)) continue;
        for (size_t i = 0; i + 8 <= n; i += 8) {
            uint64_t v = 0; memcpy(&v, buf + i, 8);
            if (v != klass) continue;
            uint64_t obj = a + i;
            uint64_t ref = rr_u64(obj + 0x18);
            if (PL(ref) && class_named(rr_u64(ref), "BattleEntitiesModel"))
                return obj;
        }
    }
    return 0;
}

/* Class-agnostic fallback: scan a bounded window for a pointer to the battle
 * entities model at the updater's +0x18 slot and validate the rest of the
 * shape. Works when resolve_class("BattleEntitiesUpdater") returns 0 and the
 * heap-region list is empty (status reg=0). */
static uint64_t find_views_by_battle(uint64_t battle, uint64_t center) {
    if (!PL(battle) || !PL(center)) return 0;
    const uint64_t span = 0x4000000ULL;
    uint64_t lo = center > span ? center - span : 0x10000;
    uint64_t hi = center + span;
    static uint8_t buf[0x10000];
    for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
        size_t n = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
        if (!rr_read(a, buf, n)) continue;
        for (size_t i = 0; i + 8 <= n; i += 8) {
            uint64_t v = 0; memcpy(&v, buf + i, 8);
            if (v != battle) continue;
            uint64_t hit = a + i;
            if (hit < RR_OFF_VIEWS_BATTLE) continue;
            uint64_t obj = hit - RR_OFF_VIEWS_BATTLE;
            uint64_t model = rr_u64(obj + RR_OFF_VIEWS_MODEL);
            if (!PL(model)) continue;
            uint64_t mb = rr_u64(model + RR_OFF_BATTLE_ENTITIES);
            if (PL(mb) && mb != battle) continue;
            uint64_t dict = rr_u64(obj + RR_OFF_VIEWS_CHARACTERS);
            int n2 = 0, stride = 0; uint64_t entries = 0;
            if (!u_dict(dict, &n2, &entries, &stride) || stride != 0x18 || n2 < 0 || n2 > 4096) continue;
            return obj;
        }
    }
    return 0;
}

static uint64_t g_upd_seen[256];
static int g_upd_seen_n;

static int upd_seen_once(uint64_t p) {
    for (int i = 0; i < g_upd_seen_n; ++i) if (g_upd_seen[i] == p) return 0;
    if (g_upd_seen_n < (int)(sizeof g_upd_seen / sizeof g_upd_seen[0])) g_upd_seen[g_upd_seen_n++] = p;
    return 1;
}

static uint64_t scan_updater_graph(uint64_t up, uint64_t battle, int depth) {
    if (!PL(up) || depth > 3 || !upd_seen_once(up)) return 0;
    if (rr_u64(up + RR_OFF_VIEWS_BATTLE) == battle && views_updater_valid(up, battle))
        return up;
    for (unsigned off = 0x10; off <= 0x200; off += 8) {
        uint64_t cand = rr_u64(up + off);
        if (!PL(cand)) continue;
        if (views_updater_valid(cand, battle)) return cand;
        uint64_t items = 0;
        int n = u_list(cand, &items);
        if (n > 0 && n < 128) {
            for (int i = 0; i < n; ++i) {
                uint64_t item = rr_u64(items + (uint64_t)i * 8);
                uint64_t r = scan_updater_graph(item, battle, depth + 1);
                if (r) return r;
            }
        } else {
            uint64_t r = scan_updater_graph(cand, battle, depth + 1);
            if (r) return r;
        }
    }
    return 0;
}

static uint64_t find_views_updater(const BATTLE_SCAN* scan, uint64_t battle) {
    /* Direct graph: Game._updaters (List<IUpdater>) contains the BattleUpdater,
     * whose +0x90 slot is the BattleEntitiesUpdater. Walk only that list and
     * test each updater's pointer fields against the validated shape. */
    if (PL(g_game)) {
        uint64_t list = rr_u64(g_game + 0x20), items = 0;
        int n = u_list(list, &items);
        g_upd_seen_n = 0;
        static LONG u_log;
        if (InterlockedIncrement(&u_log) <= 4)
            dlog("[upd] game=%llx list=%llx n=%d", (unsigned long long)g_game,
                 (unsigned long long)list, n);
        for (int i = 0; i < n && i < 64; ++i) {
            uint64_t up = rr_u64(items + (uint64_t)i * 8);
            if (!PL(up)) continue;
            {
                uint64_t deep = scan_updater_graph(up, battle, 0);
                if (deep) return deep;
            }
            for (unsigned off = 0x10; off <= 0x200; off += 8) {
                uint64_t cand = rr_u64(up + off);
                if (!PL(cand)) continue;
                if (rr_u64(cand + RR_OFF_VIEWS_BATTLE) == battle) {
                    static LONG c_log;
                    if (InterlockedIncrement(&c_log) <= 8) {
                        uint64_t cm = rr_u64(cand + RR_OFF_VIEWS_MODEL);
                        uint64_t cd = rr_u64(cand + RR_OFF_VIEWS_CHARACTERS);
                        int cn = 0, cs = 0; uint64_t ce = 0;
                        int ok = u_dict(cd, &cn, &ce, &cs);
                        dlog("[upd] cand=%llx up=%llx off=%X model=%llx mb=%llx dict=%llx n=%d st=%X ok=%d",
                             (unsigned long long)cand, (unsigned long long)up, off,
                             (unsigned long long)cm,
                             (unsigned long long)(PL(cm) ? rr_u64(cm + RR_OFF_BATTLE_ENTITIES) : 0),
                             (unsigned long long)cd, cn, cs, ok);
                    }
                }
                if (views_updater_valid(cand, battle)) return cand;
                for (unsigned off2 = 0x10; off2 <= 0x100; off2 += 8) {
                    uint64_t cand2 = rr_u64(cand + off2);
                    if (PL(cand2) && views_updater_valid(cand2, battle)) return cand2;
                }
            }
        }
    }
    /* Bounded GOM walk first: it works without a heap-region list (reg=0 on
     * the mapped transport) and reaches the component by class, not by a raw
     * pointer scan. */
    {
        uint64_t gom_views = gom_find_component("BattleEntitiesUpdater");
        if (PL(gom_views) && views_updater_valid(gom_views, battle)) return gom_views;
    }
    const uint64_t model = g_battle_model;
    if (u_is(model, "BattleModel") && rr_u64(model + RR_OFF_BATTLE_ENTITIES) == battle) {
        const uint64_t views = scene_search(scan, model, 3);
        if (views) return views;
    }
    {
        uint64_t views = scene_search(scan, battle, 1);
        if (views) return views;
    }
    {
        static DWORD last_sweep;
        DWORD now = GetTickCount();
        uint64_t views = 0;
        if (!last_sweep || now - last_sweep >= 30000) {
            last_sweep = now;
            views = find_views_by_battle(battle, battle);
            if (!views && PL(g_battle_model)) views = find_views_by_battle(battle, g_battle_model);
        }
        if (views) return views;
    }
    static volatile LONG tried;
    if (InterlockedCompareExchange(&tried, 1, 0) == 0) {
        uint64_t klass = resolve_class("BattleEntitiesUpdater");
        uint64_t inst = find_instance_near(klass, battle, 0x4000000ULL);
        if (inst && views_updater_valid(inst, battle)) return inst;
    }
    return 0;
}

static DWORD battle_scan_body(BATTLE_SCAN* scan);
static DWORD WINAPI battle_scan_worker(LPVOID p) {
    BATTLE_SCAN* scan = (BATTLE_SCAN*)p;
    int prev = rr_bg_priority_enter();
    DWORD r = battle_scan_body(scan);
    rr_bg_priority_leave(prev);
    return r;
}
static DWORD battle_scan_body(BATTLE_SCAN* scan) {
    uint64_t battle = scan->battle;
    if (!PL(battle) || rr_u64(battle + RR_OFF_BATTLE_WORLD) != scan->world)
        battle = find_battle_for_world(scan);
    if (battle && scan->world == g_world) {
        InterlockedExchange64((volatile LONG64*)&g_battle, (LONG64)battle);
        if (!views_updater_valid(g_views_updater, battle) &&
            PL(g_saved_views) && views_updater_valid(g_saved_views, battle))
            InterlockedExchange64((volatile LONG64*)&g_views_updater, (LONG64)g_saved_views);
        uint64_t updater = g_views_updater;
        if (!views_updater_valid(updater, battle)) updater = find_views_updater(scan, battle);
        if (updater && scan->world == g_world && battle == g_battle) {
            const uint64_t model = rr_u64(updater + RR_OFF_VIEWS_MODEL);
            if (u_is(model, "BattleModel") && rr_u64(model + RR_OFF_BATTLE_ENTITIES) == battle)
                InterlockedExchange64((volatile LONG64*)&g_battle_model, (LONG64)model);
        }
        if (updater && updater != g_views_updater && scan->world == g_world && battle == g_battle) {
            InterlockedExchange64((volatile LONG64*)&g_views_updater, (LONG64)updater);
            if (g_views_ready_event) SetEvent(g_views_ready_event);
        }
        uint64_t aim = updater && !PL(g_aim_updater) ? scene_search(scan, battle, 2) : 0;
        if (!PL(aim)) {
            uint64_t gom_aim = gom_find_component("BattleAimTargetUpdater");
            if (PL(gom_aim) && rr_u64(gom_aim + RR_OFF_AIM_BATTLE) == battle)
                aim = gom_aim;
        }
        if (aim && scan->world == g_world && battle == g_battle)
            InterlockedExchange64((volatile LONG64*)&g_aim_updater, (LONG64)aim);
    }
    free(scan);
    InterlockedExchange(&g_battle_scan_busy, 0);
    return 0;
}

/* Match both entity IDs before using the roster identity. */
static void cache_roster_identity(ENT_CACHE* stage, int count) {
    uint64_t battle = g_battle;
    if (!PL(battle) || rr_u64(battle + RR_OFF_BATTLE_WORLD) != g_world) return;
    uint64_t slots = rr_u64(battle + RR_OFF_BATTLE_SLOTS);
    uint64_t dict = PL(slots) ? rr_u64(slots + 0x18) : 0;
    int n = 0, stride = 0; uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n > 4096 || stride != 0x18) return;
    for (int i = 0; i < n; ++i) {
        uint8_t e[0x18];
        if (!rr_read(entries + (uint64_t)i * 0x18, e, sizeof(e))) continue;
        int32_t key; uint64_t slot;
        memcpy(&key, e + 8, 4); memcpy(&slot, e + 0x10, 8);
        if (!PL(slot)) continue;
        int j; for (j = 0; j < count && stage[j].id != key; ++j) {}
        if (j == count) continue;
        uint64_t data = rr_u64(slot + 0x10);
        uint64_t idref = PL(data) ? rr_u64(data + 0x20) : 0;
        int id = -1;
        /* IPrimitiveData<int> stores the payload at +0x10 on this build, not
         * only +0x18. The old direct read skipped every slot, so every remote
         * row stayed nameless and looked like an id-only ghost. */
        if (!prim_int_value(idref, &id) || id != key) continue;
        /* Nickname and ClanTag are IPrimitiveData<string> on SlotData, not
         * direct strings on the SlotModel. */
        uint64_t nref = PL(data) ? rr_u64(data + RR_OFF_SLOT_NICKNAME) : 0;
        prim_string_value(nref, stage[j].name, sizeof(stage[j].name));
        uint64_t cref = PL(data) ? rr_u64(data + RR_OFF_SLOT_CLAN_TAG) : 0;
        prim_string_value(cref, stage[j].clan_tag, sizeof(stage[j].clan_tag));
    }
}

/* Seated labels and bounds both need the rendered pose while the car moves. */
static int needs_mesh_pose(const BR_Config* cfg, int seated) {
    if (cfg->enabled && br_local_esp_enabled(cfg)) return 1;
#ifdef RR_INTERNAL
    if (seated && cfg->enabled) return 1;
#else
    (void)seated;
#endif
    return 1; /* always discover: toggling a feature must not gate the data path */
}

/* Rig discovery counters. One shot per session, written next to the internal
 * log by probe_rig_log() once a roster exists, so a build that maps nothing
 * leaves evidence instead of a silent empty box. */
static int g_rig_seen, g_rig_class, g_rig_anchors, g_rig_root, g_rig_mapped;
static int g_cham_ok, g_cham_fail, g_rig_logged, g_rig_skel, g_rig_tr;

/* Rig layout probe: dumps the exact chain mesh_from_native_transform walks,
 * for one live character. Run with --rigprobe while in a match; if the rig
 * still does not map, this shows whether the transform wrapper, the native
 * hierarchy header or the joint slot array moved. */
static void rig_dump_qwords(FILE* f, const char* tag, uint64_t base, unsigned bytes) {
    unsigned char buf[0x80];
    if (bytes > sizeof(buf)) bytes = sizeof(buf);
    if (!PL(base) || !rr_read(base, buf, bytes)) {
        fprintf(f, "  %s 0x%llX unreadable\n", tag, (unsigned long long)base);
        return;
    }
    for (unsigned i = 0; i + 8 <= bytes; i += 8) {
        uint64_t v;
        memcpy(&v, buf + i, 8);
        fprintf(f, "  %s+0x%02X = 0x%llX\n", tag, i, (unsigned long long)v);
    }
}


/* World-marker probe: dump the raw shape of a few entries per world
 * dictionary so the position carrier is measured, not guessed. */
int game_wm_probe(FILE* f) {
    static const unsigned offs[] = {
        RR_OFF_WEM_BATTLE_CHARS,
        RR_OFF_WEM_CONTAINERS, RR_OFF_WEM_DOORS, RR_OFF_WEM_DROPPED_LOOT,
        RR_OFF_WEM_LOOT_NODES, RR_OFF_WEM_STORAGES, RR_OFF_WEM_PLOT_CONTAINERS,
        RR_OFF_WEM_CARS, RR_OFF_WEM_VEHICLES, RR_OFF_WEM_HELIS,
        RR_OFF_WEM_CARGOS, RR_OFF_WEM_MONEY_WB
    };
    static const char* names[] = {
        "BattleCharacters","Containers","Doors","DroppedLoot","LootNodes","Storages","PlotContainers",
        "Cars","Vehicles","Helis","Cargos","MoneyWB"
    };
    if (!f) return 0;
    HANDLE worker = CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)(void*)game_init, NULL, 0, NULL);
    for (int i = 0; i < 90; ++i) {
        if (PL(g_world)) break;
        if (worker && WaitForSingleObject(worker, 150) == WAIT_OBJECT_0) break;
    }
    if (worker) CloseHandle(worker);
    fprintf(f, "wmprobe world=0x%llX k_world=0x%llX cam=0x%llX\n",
            (unsigned long long)g_world, (unsigned long long)g_k_world,
            (unsigned long long)g_cam_obj);
    if (!PL(g_world)) { fprintf(f, "wmprobe: no world\n"); return 0; }

    for (size_t s = 0; s < sizeof(offs)/sizeof(offs[0]); ++s) {
        uint64_t dict = rr_u64(g_world + offs[s]), entries = 0;
        int n = 0, stride = 0;
        if (!u_dict(dict, &n, &entries, &stride)) {
            fprintf(f, "\n[%s] off=0x%X dict=0x%llX (no dict)\n",
                    names[s], offs[s], (unsigned long long)dict);
            continue;
        }
        fprintf(f, "\n[%s] off=0x%X dict=0x%llX n=%d stride=0x%X\n",
                names[s], offs[s], (unsigned long long)dict, n, stride);
        int shown = 0;
        for (int i = 0; i < n && shown < 3; ++i) {
            uint8_t row[0x20]; uint64_t obj = 0;
            if (!rr_read(entries + (uint64_t)i * (uint64_t)stride, row, sizeof row)) break;
            memcpy(&obj, row + 0x10, 8);
            if (!PL(obj)) continue;
            ++shown;
            char cn[96] = "?";
            uint64_t k = u_klass(obj);
            if (PL(k)) class_name(k, cn, sizeof cn);
            fprintf(f, "  obj=0x%llX class='%s'\n", (unsigned long long)obj, cn);
            /* floats where a position usually sits */
            static const unsigned voffs[] = { 0x18,0x20,0x24,0x28,0x2C,0x30,0x34,0x38,0x40,0x48,0x50,0x58,0x60,0x68,0x70,0x78,0x80,0x88,0x90,0xC0,0xD0 };
            for (size_t v = 0; v < sizeof(voffs)/sizeof(voffs[0]); ++v) {
                float t[3] = {0,0,0};
                if (!rr_read(obj + voffs[v], t, sizeof t)) continue;
                int fin = isfinite(t[0]) && isfinite(t[1]) && isfinite(t[2]);
                int inb = fin && fabsf(t[0]) < 20000.0f && fabsf(t[1]) < 20000.0f && fabsf(t[2]) < 20000.0f;
                int nonz = fin && (fabsf(t[0]) + fabsf(t[1]) + fabsf(t[2])) > 0.01f;
                if (inb && nonz)
                    fprintf(f, "    vec@0x%X = %.2f %.2f %.2f\n", voffs[v], t[0], t[1], t[2]);
            }
            /* pointer fields with their pointee class, and the pointee's first floats */
            for (unsigned o = 0x10; o <= 0xF0; o += 8) {
                uint64_t p = rr_u64(obj + o);
                if (!PL(p)) continue;
                char pc[96] = "?";
                uint64_t pk = u_klass(p);
                if (PL(pk)) class_name(pk, pc, sizeof pc);
                if (!strcmp(pc, "?")) continue;
                fprintf(f, "    ptr@0x%X -> 0x%llX '%s'\n",
                        o, (unsigned long long)p, pc);
                /* only chase carriers that can hold a world position */
                if (!strstr(pc, "Transform") && !strstr(pc, "Position")) continue;
                for (unsigned q = 0x08; q <= 0x60; q += 4) {
                    float t[3] = {0,0,0};
                    if (!rr_read(p + q, t, sizeof t)) continue;
                    if (!isfinite(t[0]) || !isfinite(t[1]) || !isfinite(t[2])) continue;
                    if (fabsf(t[0]) > 20000.0f || fabsf(t[1]) > 20000.0f || fabsf(t[2]) > 20000.0f) continue;
                    if ((fabsf(t[0]) + fabsf(t[1]) + fabsf(t[2])) < 0.01f) continue;
                    fprintf(f, "       +%02X = %.2f %.2f %.2f\n", q, t[0], t[1], t[2]);
                }
            }
        }
    }
    return 1;
}

int game_rig_probe(FILE* f) {
    if (!f) return 0;
    /* Discovery can block for a long time on a cold process, and a probe that
     * never returns is useless. Run it on a worker and dump whatever the
     * cache holds after the deadline; the overlay's own rig-mapping.log
     * carries the same chain data from the live process. */
    HANDLE worker = CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)(void*)game_init, NULL, 0, NULL);
    for (int i = 0; i < 66; ++i) {
        if (g_ncache > 0 && PL(g_cache[0].tr)) break;
        if (worker && WaitForSingleObject(worker, 150) == WAIT_OBJECT_0) break;
    }
    int n = g_ncache > RR_MAX_PLAYERS ? RR_MAX_PLAYERS : g_ncache;
    fprintf(f, "rigprobe roster=%d cham_ok=%d cham_fail=%d views_updater=0x%llX world=0x%llX\n",
            n, g_cham_ok, g_cham_fail, (unsigned long long)g_views_updater,
            (unsigned long long)g_world);
    if (worker) CloseHandle(worker);
    if (n <= 0) { fprintf(f, "rigprobe: no roster yet (overlay discovery did not publish in time)\n"); return 0; }

    for (int i = 0; i < n && i < 3; ++i) {
        const ENT_CACHE* e = &g_cache[i];
        fprintf(f, "\nentry[%d] obj=0x%llX id=%d tr=0x%llX class=%s cham_ready=%d\n",
                i, (unsigned long long)e->obj, (int)e->id, (unsigned long long)e->tr,
                "?", e->cham_ready);
        rig_dump_qwords(f, "tr", e->tr, 0x40);
        uint64_t native = PL(e->tr) ? rr_u64(e->tr + 0x10) : 0;
        fprintf(f, " native=0x%llX\n", (unsigned long long)native);
        rig_dump_qwords(f, "native", native, 0x40);
        uint64_t h = PL(native) ? rr_u64(native + 0x28) : 0;
        int idx = PL(native) ? rr_i32(native + 0x30) : -1;
        fprintf(f, " hierarchy=0x%llX idx=%d\n", (unsigned long long)h, idx);
        if (PL(h)) {
            int cap = rr_i32(h + 0x10);
            uint64_t cur = rr_u64(h + 0x18);
            uint64_t ptrs = rr_u64(h + 0x30);
            fprintf(f, " h.capacity=%d h.current=0x%llX h.pointers=0x%llX\n", cap,
                    (unsigned long long)cur, (unsigned long long)ptrs);
            if (PL(ptrs) && cap > 0 && cap <= 2048) {
                int shown = 0;
                for (int k = 0; k < cap && shown < 6; ++k) {
                    uint64_t slot = rr_u64(ptrs + (uint64_t)k * 8);
                    if (!PL(slot)) continue;
                    uint64_t obj = rr_u64(slot + 0x20);
                    char nm[64] = {0};
                    if (PL(obj)) ascii_at(rr_u64(obj + 0x50), nm, sizeof(nm));
                    fprintf(f, "  slot[%d] native=0x%llX obj=0x%llX name=%s\n",
                            k, (unsigned long long)slot, (unsigned long long)obj, nm);
                    ++shown;
                }
            }
        }
        /* The joint palette only maps when native_joint_belongs accepts the
         * slot; report that verdict for the entry's own index. */
        fprintf(f, " belongs(idx)=%d\n",
                (PL(native) && idx >= 0) ? (int)native_joint_belongs(native, h, idx) : -1);
    }
    return 1;
}

void game_rig_stats(int* ok, int* fail) {
    if (ok) *ok = g_cham_ok;
    if (fail) *fail = g_cham_fail;
}

static void probe_rig_log(int count) {
    static int passes;
    if (g_rig_logged || count <= 0) return;
    /* Give the dictionary a few passes to settle before judging it; a mapped
     * rig on any pass is the success case and logs immediately. */
    ++passes;
    if (!g_rig_mapped && passes < 8) return;
    g_rig_logged = 1;
    char path[MAX_PATH] = {0};
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", path, (DWORD)sizeof(path));
    if (n > 0 && n + 32 < sizeof(path)) strcat_s(path, sizeof(path), "\\Microsoft\\DeviceSync\\logs\\rig-probe.log");
    FILE* f = path[0] ? fopen(path, "w") : NULL;
    if (!f) return;
    fprintf(f, "roster=%d views=%d class_ok=%d anchors_ok=%d root_ok=%d tr_ok=%d mapped=%d cham_ok=%d cham_fail=%d "
               "skel=%d updater=%016llX battle=%016llX world=%016llX\n",
            count, g_rig_seen, g_rig_class, g_rig_anchors, g_rig_root, g_rig_tr, g_rig_mapped,
            g_cham_ok, g_cham_fail, g_rig_skel, (unsigned long long)g_views_updater,
            (unsigned long long)g_battle, (unsigned long long)g_world);
    fclose(f);
}

/* CharacterMovementView (+0x20 on the entity view) owns the character's root
 * Transform (+0x20). A native Transform carries its hierarchy (+0x28) and slot
 * (+0x30), so the whole rig can be located from that one transform; the five
 * head/torso anchors are only a faster seed for the same hierarchy. When those
 * components are missing or re-laid-out, this keeps the rig resolvable. */
static int mesh_from_native_transform(ENT_CACHE* e, uint64_t component) {
    uint64_t native = PL(component) ? rr_u64(component + 0x10) : 0;
    if (!PL(native)) return 0;
    uint8_t fields[12];
    if (!rr_read(native + 0x28, fields, sizeof(fields))) return 0;
    uint64_t h = 0; int idx = -1;
    memcpy(&h, fields, 8); memcpy(&idx, fields + 8, 4);
    if (!PL(h) || idx < 0) return 0;
    int capacity = rr_i32(h + 0x10);
    uint64_t pointers = h ? rr_u64(h + 0x30) : 0;
    if (capacity < 1 || capacity > 2048 || idx >= capacity || !PL(pointers) ||
        rr_u64(pointers + (uint64_t)idx * 8) != native) return 0;
    e->mesh_h = h;
    e->mesh_idx[0] = idx; e->mesh_native[0] = native;
    for (int k = 1; k < 5; ++k) { e->mesh_idx[k] = -1; e->mesh_native[k] = 0; }
    e->mesh_root = 1;
    e->mesh_view_at = GetTickCount();
    return 1;
}

/* One-shot evidence for the "no rig at all" case. The last-resort path uses
 * the character's own Transform, so when that fails either the transform
 * wrapper or the native hierarchy header moved. Written once per process so a
 * normal run leaves a single small file. */
static void log_rig_transform_once(const ENT_CACHE* e) {
    static int done;
    if (done) return;
    done = 1;
    char path[MAX_PATH] = {0};
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", path, (DWORD)sizeof(path));
    if (n > 0 && n + 40 < sizeof(path)) strcat_s(path, sizeof(path), "\\Microsoft\\DeviceSync\\logs\\rig-tr.log");
    FILE* f = path[0] ? fopen(path, "w") : NULL;
    if (!f) return;
    uint64_t tr = e->tr;
    uint64_t native = PL(tr) ? rr_u64(tr + 0x10) : 0;
    uint64_t h = PL(native) ? rr_u64(native + 0x28) : 0;
    int idx = PL(native) ? rr_i32(native + 0x30) : -1;
    int cap = PL(h) ? rr_i32(h + 0x10) : 0;
    uint64_t ptrs = PL(h) ? rr_u64(h + 0x30) : 0;
    fprintf(f, "tr=0x%llX native=0x%llX h=0x%llX idx=%d cap=%d ptrs=0x%llX belongs=%d views=0x%llX world=0x%llX\n",
            (unsigned long long)tr, (unsigned long long)native, (unsigned long long)h, idx,
            cap, (unsigned long long)ptrs,
            (PL(native) && idx >= 0) ? (int)native_joint_belongs(native, h, idx) : -1,
            (unsigned long long)g_views_updater, (unsigned long long)g_world);
    if (PL(tr)) {
        uint8_t t[0x40];
        if (rr_read(tr, t, sizeof(t))) {
            fprintf(f, "tr:");
            for (int i = 0; i + 8 <= (int)sizeof(t); i += 8) {
                uint64_t v; memcpy(&v, t + i, 8);
                fprintf(f, " %02X=%.8llX", i, (unsigned long long)(v & 0xFFFFFFFFu));
            }
            fprintf(f, "\n");
        }
    }
    for (int k = 0; k < 8 && PL(ptrs) && k < cap; ++k) {
        uint64_t slot = rr_u64(ptrs + (uint64_t)k * 8);
        uint64_t obj = PL(slot) ? rr_u64(slot + 0x20) : 0;
        char nm[64] = {0};
        if (PL(obj)) ascii_at(rr_u64(obj + 0x50), nm, sizeof(nm));
        fprintf(f, "slot[%d]=0x%llX obj=0x%llX name=%s\n", k,
                (unsigned long long)slot, (unsigned long long)obj, nm);
    }
    fclose(f);
}

static int mesh_from_root_transform(ENT_CACHE* e, uint64_t view) {
    uint64_t movement = rr_u64(view + 0x20);
    return PL(movement) ? mesh_from_native_transform(e, rr_u64(movement + 0x20)) : 0;
}

/* Link each roster ID to its character view and the four animated transforms
 * explicitly exposed by the head and torso view components. */
static void cache_mesh_views(ENT_CACHE* stage, int count) {
    static ENT_CACHE previous[RR_MAX_PLAYERS];
    if (count > RR_MAX_PLAYERS) count = RR_MAX_PLAYERS;
    int previous_count=0;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    previous_count=g_ncache;
    if (previous_count>RR_MAX_PLAYERS) previous_count=RR_MAX_PLAYERS;
    if (previous_count>0) memcpy(previous,g_cache,(size_t)previous_count*sizeof(previous[0]));
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    /* A seated character loses its BattleCharacterEntityView binding on this
     * build (mesh_h=0), but the last native hierarchy is still readable. Carry
     * the previous rig forward by id so seated chams/skeleton use the real
     * body instead of the fallback pose. */
    for (int j = 0; j < count; ++j) {
        if (!stage[j].inveh || PL(stage[j].mesh_h)) continue;
        for (int q = 0; q < previous_count; ++q) {
            if (previous[q].id != stage[j].id || !PL(previous[q].mesh_h) || !previous[q].cham_ready) continue;
            stage[j].mesh_h = previous[q].mesh_h;
            stage[j].mesh_root = previous[q].mesh_root;
            memcpy(stage[j].mesh_idx, previous[q].mesh_idx, sizeof(stage[j].mesh_idx));
            memcpy(stage[j].mesh_native, previous[q].mesh_native, sizeof(stage[j].mesh_native));
            memcpy(stage[j].cham_idx, previous[q].cham_idx, sizeof(stage[j].cham_idx));
            memcpy(stage[j].cham_native, previous[q].cham_native, sizeof(stage[j].cham_native));
            stage[j].mesh_first = previous[q].mesh_first;
            stage[j].mesh_span = previous[q].mesh_span;
            stage[j].cham_ready = previous[q].cham_ready;
            stage[j].mesh_view_at = previous[q].mesh_view_at;
            break;
        }
    }
    uint64_t updater = g_views_updater, battle = g_battle;
    if (!views_updater_valid(updater, battle) || rr_u64(battle + RR_OFF_BATTLE_WORLD) != g_world) {
        uint64_t views[64];
        int vn = gom_collect_components("BattleCharacterEntityView", views, 64);
        if (vn > 0) {
            for (int j = 0; j < count; ++j) {
                if (!PL(stage[j].tr)) continue;
                RR_V3 pp;
                if (!read_transform3(stage[j].tr, &pp)) continue;
                for (int v = 0; v < vn; ++v) {
                    uint64_t mv = rr_u64(views[v] + 0x20);
                    uint64_t comp = PL(mv) ? rr_u64(mv + 0x20) : 0;
                    uint64_t native = PL(comp) ? rr_u64(comp + 0x10) : 0;
                    RR_V3 vp;
                    if (!PL(native) || !rr_read(native + 0x38, &vp, sizeof vp)) continue;
                    float dx = vp.x - pp.x, dy = vp.y - pp.y, dz = vp.z - pp.z;
                    if (dx * dx + dy * dy + dz * dz > 9.0f) continue;
                    ENT_CACHE tmp = stage[j];
                    if (!mesh_from_root_transform(&tmp, views[v])) continue;
                    cache_cham_rig(&tmp, &stage[j]);
                    if (tmp.cham_ready) {
                        stage[j].mesh_h = tmp.mesh_h;
                        memcpy(stage[j].mesh_idx, tmp.mesh_idx, sizeof(stage[j].mesh_idx));
                        memcpy(stage[j].mesh_native, tmp.mesh_native, sizeof(stage[j].mesh_native));
                        memcpy(stage[j].cham_idx, tmp.cham_idx, sizeof(stage[j].cham_idx));
                        memcpy(stage[j].cham_native, tmp.cham_native, sizeof(stage[j].cham_native));
                        stage[j].mesh_first = tmp.mesh_first;
                        stage[j].mesh_span = tmp.mesh_span;
                        stage[j].cham_ready = 1;
                    }
                    break;
                }
            }
        }
        /* Last native fallback: on this build TransformModel keeps the
         * native Transform at +0x30, so (tr+0x20)+0x10 resolves it. */
        int trmapped = 0;
        for (int j = 0; j < count; ++j) {
            if (!PL(stage[j].tr)) continue;
            ENT_CACHE tmp = stage[j];
            if (!mesh_from_native_transform(&tmp, stage[j].tr + 0x20)) continue;
            cache_cham_rig(&tmp, &stage[j]);
            if (!tmp.cham_ready) continue;
            stage[j].mesh_h = tmp.mesh_h;
            memcpy(stage[j].mesh_idx, tmp.mesh_idx, sizeof(stage[j].mesh_idx));
            memcpy(stage[j].mesh_native, tmp.mesh_native, sizeof(stage[j].mesh_native));
            memcpy(stage[j].cham_idx, tmp.cham_idx, sizeof(stage[j].cham_idx));
            memcpy(stage[j].cham_native, tmp.cham_native, sizeof(stage[j].cham_native));
            stage[j].mesh_first = tmp.mesh_first;
            stage[j].mesh_span = tmp.mesh_span;
            stage[j].cham_ready = 1;
            ++trmapped;
        }
        if (trmapped) {
            if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
            memcpy(g_cache, stage, (size_t)count * sizeof(stage[0]));
            g_ncache = count;
            if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
        }
        goto retain;
    }
    uint64_t dict = rr_u64(updater + RR_OFF_VIEWS_CHARACTERS), entries = 0;
    int n = 0, stride = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n > 4096 || stride != 0x18) goto retain;
    for (int i = 0; i < n; ++i) {
        uint8_t e[0x18]; int32_t key; uint64_t view;
        if (!rr_read(entries + (uint64_t)i * 0x18, e, sizeof(e))) continue;
        memcpy(&key, e + 8, 4); memcpy(&view, e + 0x10, 8);
        if (!PL(view)) continue;
        ++g_rig_seen;
        int j; for (j = 0; j < count && stage[j].id != key; ++j) {}
        if (j == count || !class_named(rr_u64(view), "BattleCharacterEntityView")) continue;
        ++g_rig_class;
        uint64_t anim = rr_u64(view + 0x28);
        uint64_t head = PL(anim) ? rr_u64(anim + 0x28) : 0;
        uint64_t torso = PL(anim) ? rr_u64(anim + 0x30) : 0;
        int ok = 0;
        uint64_t hierarchy = 0, natives[5]; int indices[5];
        if (PL(head) && PL(torso)) {
            uint64_t transforms[5] = { rr_u64(head + 0x28), rr_u64(head + 0x20),
                                       rr_u64(torso + 0x30), rr_u64(torso + 0x28), rr_u64(torso + 0x20) };
            ok = 1;
            for (int k = 0; k < 5; ++k) {
                uint64_t native = PL(transforms[k]) ? rr_u64(transforms[k] + 0x10) : 0;
                uint64_t h = PL(native) ? rr_u64(native + 0x28) : 0;
                int idx = PL(native) ? rr_i32(native + 0x30) : -1;
                int capacity=PL(h)?rr_i32(h+0x10):0;
                uint64_t pointers=PL(h)?rr_u64(h+0x30):0;
                if (!PL(h) || (k && h != hierarchy) || capacity<1 || capacity>2048 || idx<0 || idx>=capacity ||
                    !PL(pointers) || rr_u64(pointers+(uint64_t)idx*8)!=native) { ok = 0; break; }
                hierarchy = h; indices[k] = idx; natives[k]=native;
            }
        }
        if (ok) {
            ++g_rig_anchors;
            stage[j].mesh_h = hierarchy; memcpy(stage[j].mesh_idx, indices, sizeof(indices));
            memcpy(stage[j].mesh_native,natives,sizeof(natives));
            stage[j].mesh_view_at = GetTickCount();
        } else if (mesh_from_root_transform(&stage[j], view)) {
            /* The movement transform always exists; the head/torso views are
             * optional components whose layout can change between builds. */
            ++g_rig_root;
            ok = 1;
        }
        if (ok) {
            ++g_rig_mapped;
            const BR_Config* config = br_get();
            if (needs_mesh_pose(config, stage[j].inveh) &&
                (!stage[j].local || config->show_self || br_local_esp_enabled(config) || BR_HAS_TRACERS(config))) {
                const ENT_CACHE* old=NULL;
                for (int q=0;q<previous_count;++q)
                    if (previous[q].obj==stage[j].obj && previous[q].mesh_h==stage[j].mesh_h && previous[q].cham_ready) { old=&previous[q]; break; }
                cache_cham_rig(&stage[j],old);
            }
        }
    }
    /* Last resort before retention: the character's own Transform component
     * (the one the roster reads position from) is present for every spawned
     * character, so the rig can still resolve when the views dictionary is
     * unavailable for this build or an entry is missing from it. */
    for (int j=0; j<count; ++j) {
        if (stage[j].mesh_h || stage[j].hidden_in_object || !PL(stage[j].tr)) continue;
        if (!mesh_from_native_transform(&stage[j], stage[j].tr)) { log_rig_transform_once(&stage[j]); continue; }
        ++g_rig_tr; ++g_rig_mapped;
        const BR_Config* config = br_get();
        if (needs_mesh_pose(config, stage[j].inveh) && (!stage[j].local || config->show_self || br_local_esp_enabled(config) || BR_HAS_TRACERS(config)))
            cache_cham_rig(&stage[j], NULL);
    }
retain:
    /* A partial dictionary/rig refresh should not make a rendered character
     * jump back to its 20 Hz network position. Retain only a recent mapping
     * for the same object and verify all native slots before reusing it. */
    for (int j=0; j<count; ++j) {
        if (stage[j].mesh_h && stage[j].cham_ready) continue;
        for (int q=0; q<previous_count; ++q) {
            const ENT_CACHE* old=&previous[q];
            if (old->obj!=stage[j].obj || old->id!=stage[j].id ||
                !old->mesh_view_at || GetTickCount()-old->mesh_view_at>1500 || !PL(old->mesh_h)) continue;
            if (stage[j].mesh_h && (stage[j].mesh_h!=old->mesh_h ||
                stage[j].mesh_native[0]!=old->mesh_native[0])) break;
            int capacity=rr_i32(old->mesh_h+0x10);
            uint64_t slots=rr_u64(old->mesh_h+0x30);
            if (capacity<1 || capacity>2048 || !PL(slots)) break;
            int valid=1, checked=0;
            for (int k=0; k<5; ++k) {
                int idx=old->mesh_idx[k];
                if (idx<0) continue;          /* rig discovered from the root transform */
                if (idx>=capacity || !PL(old->mesh_native[k]) ||
                    rr_u64(slots+(uint64_t)idx*8)!=old->mesh_native[k]) { valid=0; break; }
                ++checked;
            }
            if (checked && !PL(old->mesh_native[0])) valid=0;
            if (!valid) break;
            if (!stage[j].mesh_h) {
                stage[j].mesh_h=old->mesh_h;
                memcpy(stage[j].mesh_idx,old->mesh_idx,sizeof(old->mesh_idx));
                memcpy(stage[j].mesh_native,old->mesh_native,sizeof(old->mesh_native));
                stage[j].mesh_root=old->mesh_root;
                stage[j].mesh_view_at=old->mesh_view_at;
            }
            if (old->cham_ready) {
                /* The five torso anchors cannot validate the other 89 joints.
                 * Recheck the complete palette before retaining a full rig. */
                ENT_CACHE validated=*old;
                validated.cham_ready=0;
                cache_cham_rig(&validated,old);
                if (validated.cham_ready) {
                    memcpy(stage[j].cham_idx,validated.cham_idx,sizeof(validated.cham_idx));
                    memcpy(stage[j].cham_native,validated.cham_native,sizeof(validated.cham_native));
                    stage[j].mesh_first=validated.mesh_first; stage[j].mesh_span=validated.mesh_span;
                    stage[j].cham_ready=1;
                }
            }
            break;
        }
    }
    g_rig_skel=0;
    for (int j=0; j<count; ++j) if (PL(stage[j].skel)) ++g_rig_skel;
    probe_rig_log(count);
}

static int probe_battle_class(uint64_t klass) {
    static uint8_t buf[0x10000];
    for (int r = 0; r < g_nregions; r++) {
        uint64_t lo = g_regions[r].base, hi = lo + g_regions[r].size;
        if (g_regions[r].size < 0x1000) continue;
        for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
            size_t sz = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
            if (!rr_read(a, buf, sz)) continue;
            for (size_t i = 0; i + 8 <= sz; i += 8) {
                uint64_t v;
                memcpy(&v, buf + i, 8);
                if (v != klass) continue;
                uint64_t obj = a + i;
                if (dict_looks_valid(rr_u64(obj + RR_OFF_BATTLE_MODELS))) return 1;
                uint64_t w = rr_u64(obj + RR_OFF_BATTLE_WORLD);
                if (PL(w) && dict_looks_valid(rr_u64(w + RR_OFF_WEM_BATTLE_CHARS))) return 1;
            }
        }
    }
    return 0;
}

static uint64_t resolve_battle_class(void) {
    collect_hits("BattleEntitiesModel");
    if (!g_nhits) return 0;
    collect_candidates("BattleEntitiesModel");
    for (int i = 0; i < g_ncands; i++)
        if (probe_battle_class(g_cands[i])) return g_cands[i];
    return 0;
}

static uint64_t find_battle_instance(void) {
    if (!g_k_battle) return 0;
    uint64_t best = 0;
    LONG best_n = -1;
    static uint8_t buf[0x10000];
    for (int r = 0; r < g_nregions; r++) {
        uint64_t lo = g_regions[r].base, hi = lo + g_regions[r].size;
        if (g_regions[r].size < 0x1000) continue;
        for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
            size_t sz = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
            if (!rr_read(a, buf, sz)) continue;
            for (size_t i = 0; i + 8 <= sz; i += 8) {
                uint64_t v;
                memcpy(&v, buf + i, 8);
                if (v != g_k_battle) continue;
                uint64_t b = a + i;
                uint64_t dict = rr_u64(b + RR_OFF_BATTLE_MODELS);
                if (!dict_looks_valid(dict)) continue;
                LONG n = rr_i32(dict + 0x20);
                if (n > best_n) { best_n = n; best = b; }
            }
        }
    }
    return best;
}

/* Fill from BattleEntitiesModel._models (+0x50). */
static int cache_from_battle(void) {
    const uint64_t battle = g_battle;
    if (!PL(battle) || !PL(g_world) || rr_u64(battle + RR_OFF_BATTLE_WORLD) != g_world) {
        InterlockedExchange(&g_diag_bf, 1);
        return 0;
    }
    uint64_t dict = rr_u64(battle + RR_OFF_BATTLE_MODELS);
    int n = 0, stride = 0;
    uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride)) { InterlockedExchange(&g_diag_bf, 2); return 0; }
    if (n <= 0 || n > 4096 || stride < 0x18) { InterlockedExchange(&g_diag_bf, 2); return 0; }

    static uint8_t buf[0x10000];
    size_t bytes = (size_t)n * (size_t)stride;
    if (bytes > sizeof(buf)) bytes = sizeof(buf);
    int per = (int)(bytes / (size_t)stride);
    if (per <= 0) { InterlockedExchange(&g_diag_bf, 2); return 0; }
    if (!rr_read(entries, buf, bytes)) { InterlockedExchange(&g_diag_bf, 3); return 0; }

    int count = 0;
    for (int i = 0; i < per && count < RR_MAX_PLAYERS; i++) {
        uint64_t obj = 0;
        memcpy(&obj, buf + (size_t)i * (size_t)stride + 0x10, 8);
        if (!PL(obj)) continue;
        if (rr_u64(obj) != g_k_char) continue;      /* only characters */
        ENT_CACHE tmp;
        fill_entry(&tmp, obj, world_gen());
        if (!tmp.obj) continue;
        g_stage[count++] = tmp;
    }
    InterlockedExchange(&g_diag_bf, count ? 7 : 4);
    if (count == 0) return 0;

    cache_roster_identity(g_stage, count);
    cache_mesh_views(g_stage, count);
    publish_cache(g_stage, count);
    return count;
}

/* Roster via the published world anchor. The entity-map path needs a different
 * container layout, so this is the same reader used as the fallback. */
static int cache_from_entities(void) { return cache_from_world(); }

static int cache_from_world_impl(void) {
    if (!PL(g_world) || !g_k_world) { InterlockedExchange(&g_diag_wf, 1); return -1; }
    { static LONG c; if (InterlockedIncrement(&c) <= 40)
        dlog("cache_world enter w=0x%llX", (unsigned long long)g_world); }
    uint64_t klass = 0;
    if (!rr_read(g_world, &klass, sizeof(klass))) {
        static LONG r; if (InterlockedIncrement(&r) <= 40)
            dlog("cache_world klass read failed w=0x%llX", (unsigned long long)g_world);
        return -2;
    }
    { static LONG kk2; if (InterlockedIncrement(&kk2) <= 6)
        dlog("cache_world klass=0x%llX gk=0x%llX", (unsigned long long)klass,
             (unsigned long long)g_k_world); }
    uint64_t roff = 0;
    int used = 0;
    uint64_t dict = world_roster_dict(g_world, &roff, &used);
    if (klass != g_k_world) {
        /* The accepted class pointer is a runtime copy that is freed and
         * reallocated, so an address compare alone rejects a live world. A
         * readable roster slot is authoritative even when the class word is a
         * per-spawn copy that moved. */
        if (dict) g_k_world = klass;
        else { InterlockedExchange(&g_diag_wf, 1); return -1; }
    }
    if (!dict) {
        static LONG dd; if (InterlockedIncrement(&dd) <= 4) {
            dlog("cache_world no dict w=0x%llX slots:", (unsigned long long)g_world);
            for (uint64_t o = 0x10; o <= 0x58; o += 8)
                dlog("   o%llX=0x%llX", (unsigned long long)o, (unsigned long long)rr_u64(g_world + o));
          }
        InterlockedExchange(&g_diag_wf, 2);
        return -1;
    }
    { static LONG u2; if (InterlockedIncrement(&u2) <= 4)
        dlog("cache_world dict=0x%llX used=%d off=0x%llX",
             (unsigned long long)dict, used, (unsigned long long)roff); }
    static int empty_reads;
    if (used == 0) {
        /* Alt-Tab and a world transition can expose a zero-count dictionary
         * for one or two reads. Clearing immediately made every card vanish
         * until the next good roster arrived. Keep the last published rows
         * across a short transient; only a sustained empty world clears. */
        InterlockedExchange(&g_diag_wf, 4);
        if (++empty_reads < 3) return 0;
        if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
        g_ncache = 0;
        if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
        return 0;
    }
    empty_reads = 0;
    int n = 0, stride = 0;
    uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride)) { InterlockedExchange(&g_diag_wf, 5); return -2; }
    if (n <= 0 || n > 4096 || stride < 0x18) { InterlockedExchange(&g_diag_wf, 5); return -2; }

    static uint8_t buf[0x10000];
    size_t bytes = (size_t)n * (size_t)stride;
    if (bytes > sizeof(buf)) bytes = sizeof(buf);
    int per = (int)(bytes / (size_t)stride);
    if (per <= 0) { InterlockedExchange(&g_diag_wf, 5); return -2; }
    if (!rr_read(entries, buf, bytes)) { InterlockedExchange(&g_diag_wf, 6); return -2; }

    int count = 0;
    for (int i = 0; i < per && count < RR_MAX_PLAYERS; i++) {
        uint64_t obj = 0;
        memcpy(&obj, buf + (size_t)i * (size_t)stride + 0x10, 8);
        if (!PL(obj)) continue;
        ENT_CACHE tmp;
        fill_entry(&tmp, obj, world_gen());
        if (!tmp.obj) continue;
        g_stage[count++] = tmp;
    }
    InterlockedExchange(&g_diag_wf, count ? 7 : 6);

    cache_roster_identity(g_stage, count);
    cache_mesh_views(g_stage, count);
    publish_cache(g_stage, count);
    return count;
}

static int cache_from_world(void) {
    __try {
        return cache_from_world_impl();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        static LONG n;
        if (InterlockedIncrement(&n) <= 6)
            dlog("[fault] roster code=0x%08lX world=0x%llX",
                 GetExceptionCode(), (unsigned long long)g_world);
        InterlockedIncrement(&g_rej_fault);
        return -2;
    }
}

/* Read world collections independently. Each position is validated against its
 * managed type so a stale world cannot turn arbitrary memory into a marker. */
/* World marker kinds. `kind` is the runtime class-name match; the ESP menu
 * gates each one, so a kind unknown to this table is simply not drawn.
 * Position field is resolved per object, not per category.
 */
typedef struct { const char* match; int kind; const char* label; } WORLD_KIND;
static const WORLD_KIND k_world_kinds[] = {
    { "ContainerModel",        3,  "Container"  },
    { "DoorModel",             4,  "Door"       },
    { "LootModel",             5,  "Dropped"    },
    { "VehicleLootModel",      6,  "Vloot"      },
    { "ameraModel",           20,  "Cam"        },
    { "ecurityameraModel",    20,  "Cam"        },
    { "AlarmModel",           21,  "Alarm"      },
    { "BaseModel",            22,  "Base"       },
    { "WorkbenchModel",       23,  "Workbench"  },
    { "AtmModel",             24,  "ATM"        },
    { "BodyBagModel",         25,  "Bodybag"    },
    { "torage",               26,  "Storage"    },
    { "DefenceModel",         27,  "Defence"    },
    { "GarageModel",          28,  "Garage"     },
    { "GrowTableModel",       29,  "Grow"       },
    { "CryptoFarmModel",      30,  "Crypto"     },
    { "CryptoModel",          30,  "Crypto"     },
    /* Names taken from the current dump (WorldEntitiesModel dictionaries). */
    { "PlotContainerModel",    3,  "Container"  },
    { "SafeDoorModel",         4,  "Safe"       },
    { "LocationDoorModel",     4,  "Door"       },
    { "BuilderDoorModel",      4,  "Door"       },
    { "CryptoWorkbenchPublicModel",  30, "Crypto" },
    { "MoneyWorkbenchModel",  23,  "Workbench"  },
    { "CargoOpenWorkbenchModel", 23, "Workbench" },
    { "CargoChargeWorkbenchModel", 23, "Workbench" },
    { "CargoProductionWorkbenchModel", 23, "Workbench" },
    { "FirstAidCabinetModel", 31,  "Medkit"     },
    { "CopEquip",             32,  "Equip"      },
    { "CopReward",            33,  "Reward"     },
    { "LootNodeModel",        34,  "Node"       },
    { "CashLootNodeModel",    34,  "Cash node"  },
    { "StaticLootObjectModel", 35, "Loot obj"   },
    { "RandomLootObjectModel", 35, "Loot obj"   },
    { "PlotLootModel",         5,  "Plot loot"  },
    { "ehicleS",              36,  "Spawner"    },
    { "CargoModel",           37,  "Cargo"      },
    { "BuyerModel",           38,  "Buyer"      },
    { "PointOfInterestModel", 39,  "POI"        },
};

static int world_kind_enabled(const BR_Config* c, int kind) {
    switch (kind) {
        case 3:  return c->show_containers;
        case 4:  return c->show_doors;
        case 5:  return c->show_dropped_loot;
        case 6:  return c->show_vehicle_loot;
        case 20: return c->show_cameras;
        case 21: return c->show_alarms;
        case 22: return c->show_bases;
        case 23: return c->show_workbenches;
        case 24: return c->show_atms;
        case 25: return c->show_bodybags;
        case 26: return c->show_storage;
        case 27: return c->show_defences;
        case 28: return c->show_garages;
        case 29: return c->show_growtables;
        case 30: return c->show_crypto;
        case 31: return c->show_medkits;
        case 32: return c->show_cop_boxes;
        case 33: return c->show_cop_boxes;
        case 34: return c->show_cash_nodes;
        case 35: return c->show_static_loot;
        case 36: return c->show_vehicle_markers;
        case 37: return c->show_cargo;
        case 38: return c->show_buyers;
        case 39: return c->show_points;
        default: return c->show_misc_world;
    }
}

/* Resolve the kind from the object's class chain. Unity class names carry the
 * model suffix, so a substring match on the leaf name is enough and survives
 * the variant classes the game adds per prefab.
 */
static const WORLD_KIND* world_kind_of(uint64_t obj) {
    uint64_t klass = u_klass(obj);
    if (!PL(klass)) return NULL;
    char name[96];
    if (!class_name(klass, name, sizeof name)) return NULL;
    for (size_t i = 0; i < sizeof(k_world_kinds) / sizeof(k_world_kinds[0]); ++i)
        if (strstr(name, k_world_kinds[i].match)) return &k_world_kinds[i];
    return NULL;
}

/* ---- world position resolver --------------------------------------------
 *
 * Measured live with --wmprobe on this build:
 *   ContainerModel / LootModel / DoorModel : <ptr> -> PositionModel /
 *       InteractPositionModel, world X at +0x10
 *   VehicleModel (0x28), CarModel (0xC0), HelicopterModel (0x70):
 *       VehicleTransformModel, world position at +0x38 (TRS matrix)
 *   MoneyWorkbenchModel : raw Vector3 at +0x20
 * Answers are memoised per class so a frame costs one class read per object.
 */
typedef struct { char cls[48]; unsigned ptr_off, pos_off, direct_off; } POSTAB;
static POSTAB g_postab[96];
static volatile LONG g_postab_n;

static int vec3_sane(const RR_V3* v) {
    if (!isfinite(v->x) || !isfinite(v->y) || !isfinite(v->z)) return 0;
    if (fabsf(v->x) > 20000.0f || fabsf(v->y) > 20000.0f || fabsf(v->z) > 20000.0f) return 0;
    if (v->y < -500.0f || v->y > 4000.0f) return 0;
    return (fabsf(v->x) + fabsf(v->y) + fabsf(v->z)) > 0.05f;
}
static int read_vec3(uint64_t a, RR_V3* out) {
    RR_V3 v;
    if (!rr_read(a, &v, sizeof v)) return 0;
    if (!vec3_sane(&v)) return 0;
    *out = v;
    return 1;
}

/* TransformModel stores X/Y/Z in separate float fields (0x10/0x18/0x20),
 * not as one contiguous Vector3. Reading 12 bytes from 0x10 returned X, pad,
 * Y and failed the sanity check for almost every world entity. */
static int read_transform3(uint64_t p, RR_V3* out) {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    if (!rr_read(p + 0x10, &x, sizeof x) ||
        !rr_read(p + 0x18, &y, sizeof y) ||
        !rr_read(p + 0x20, &z, sizeof z)) return 0;
    RR_V3 v = { x, y, z };
    if (!vec3_sane(&v)) return 0;
    *out = v;
    return 1;
}
static const POSTAB* postab_find(const char* cls) {
    LONG n = InterlockedCompareExchange(&g_postab_n, 0, 0);
    for (LONG i = 0; i < n && i < (LONG)(sizeof g_postab / sizeof g_postab[0]); ++i)
        if (!strcmp(g_postab[i].cls, cls)) return &g_postab[i];
    return NULL;
}
static void postab_add(const char* cls, unsigned ptr_off, unsigned pos_off, unsigned direct_off) {
    LONG i = InterlockedIncrement(&g_postab_n) - 1;
    if (i < 0 || i >= (LONG)(sizeof g_postab / sizeof g_postab[0])) return;
    _snprintf_s(g_postab[i].cls, sizeof g_postab[i].cls, _TRUNCATE, "%s", cls);
    g_postab[i].ptr_off = ptr_off;
    g_postab[i].pos_off = pos_off;
    g_postab[i].direct_off = direct_off;
}

static int prop_position(uint64_t obj, RR_V3* out) {
    char cn[64] = "";
    uint64_t k = u_klass(obj);
    if (!PL(k) || !class_name(k, cn, sizeof cn) || !cn[0]) return 0;

    int is_vehicle_class = strstr(cn, "Vehicle") != NULL || strstr(cn, "CarModel") != NULL ||
                           strstr(cn, "Helicopter") != NULL;
    const POSTAB* t = is_vehicle_class ? NULL : postab_find(cn);
    if (t) {
        if (t->direct_off) return read_vec3(obj + t->direct_off, out);
        if (!t->ptr_off) return 0;
        uint64_t p = rr_u64(obj + t->ptr_off);
        if (!PL(p)) return 0;
        {
            char pcn[64] = "";
            uint64_t pk = u_klass(p);
            if (PL(pk) && class_name(pk, pcn, sizeof pcn) && strstr(pcn, "TransformModel"))
                return read_transform3(p, out);
        }
        return read_vec3(p + t->pos_off, out);
    }

    if (is_vehicle_class) {
        /* VehicleModel 0x28, CarModel 0xC0, HelicopterModel 0x70. The child
         * class decides how it stores the position: the world-space
         * VehicleTransformModel keeps a row-major matrix at +0x38, while a
         * plain TransformModel keeps X/Y/Z in separate fields. Trying 0x28
         * first on a CarModel read the wrong child and published a far-away
         * pivot, which is why vehicle cards vanished. */
        unsigned off = strstr(cn, "CarModel") ? 0xC0u
                     : strstr(cn, "Helicopter") ? 0x70u : 0x28u;
        uint64_t p = rr_u64(obj + off);
        if (PL(p)) {
            if (read_transform3(p, out)) { postab_add(cn, off, 0x10, 0); return 1; }
            if (read_vec3(p + 0x38, out)) { postab_add(cn, off, 0x38, 0); return 1; }
            if (read_vec3(p + 0x10, out)) { postab_add(cn, off, 0x10, 0); return 1; }
        }
    }
    /* Measured from the current dump:
     *   LootNodeModel +0x10 -> LocationLootNodeDescription, Position +0x38
     *   ContainerModel +0x28 -> PositionModel (+0x10), or Description +0x18
     *       -> LocationContainerDescription, Position +0x30
     *   DoorModel +0x38 -> InteractPositionModel (+0x10)
     *   LootModel +0x20 -> TransformModel (X/Y/Z at +0x10/18/20)
     * These are the bulk of the world markers; resolving them explicitly
     * avoids the generic child scan rejecting the row. */
    if (strstr(cn, "LootNode")) {
        uint64_t desc = rr_u64(obj + 0x10);
        if (PL(desc) && read_vec3(desc + 0x38, out)) { postab_add(cn, 0x10, 0x38, 0); return 1; }
    }
    if (strstr(cn, "Container")) {
        uint64_t pm = rr_u64(obj + 0x28);
        if (PL(pm) && read_vec3(pm + 0x10, out)) { postab_add(cn, 0x28, 0x10, 0); return 1; }
        uint64_t desc = rr_u64(obj + 0x18);
        if (PL(desc) && read_vec3(desc + 0x30, out)) { postab_add(cn, 0x18, 0x30, 0); return 1; }
    }
    if (strstr(cn, "Door")) {
        uint64_t pm = rr_u64(obj + 0x38);
        if (PL(pm) && read_vec3(pm + 0x10, out)) { postab_add(cn, 0x38, 0x10, 0); return 1; }
    }
    if (strstr(cn, "Loot") && !strstr(cn, "VehicleLoot")) {
        uint64_t tr = rr_u64(obj + 0x20);
        if (PL(tr) && read_transform3(tr, out)) { postab_add(cn, 0x20, 0x10, 0); return 1; }
        uint64_t pm = rr_u64(obj + 0x28);
        if (PL(pm) && read_vec3(pm + 0x10, out)) { postab_add(cn, 0x28, 0x10, 0); return 1; }
    }
    if (strstr(cn, "Workbench")) {
        if (read_vec3(obj + 0x20, out)) { postab_add(cn, 0, 0, 0x20); return 1; }
        if (read_vec3(obj + 0x28, out)) { postab_add(cn, 0, 0, 0x28); return 1; }
    }
    for (unsigned o = 0x10; o <= 0x48; o += 8) {
        uint64_t p = rr_u64(obj + o);
        if (!PL(p)) continue;
        if (read_vec3(p + 0x10, out)) { postab_add(cn, o, 0x10, 0); return 1; }
    }
    for (unsigned o = 0x50; o <= 0x100; o += 8) {
        uint64_t p = rr_u64(obj + o);
        if (!PL(p)) continue;
        char pcn[64] = "";
        uint64_t pk = u_klass(p);
        if (!PL(pk) || !class_name(pk, pcn, sizeof pcn)) continue;
        if (!strstr(pcn, "Transform") && !strstr(pcn, "Position")) continue;
        if (strstr(pcn, "TransformModel") && read_transform3(p, out)) {
            postab_add(cn, o, 0x10, 0); return 1;
        }
        if (read_vec3(p + 0x38, out)) { postab_add(cn, o, 0x38, 0); return 1; }
        if (read_vec3(p + 0x10, out)) { postab_add(cn, o, 0x10, 0); return 1; }
    }
    return 0;
}

/* ---- world dictionary discovery ----------------------------------------
 *
 * The documented per-build offsets shifted again (doors/loot nodes/storages
 * read "no dict" at their slots), so the world object's own slots are walked
 * once per world and every real dictionary whose first entries resolve to a
 * known world class is kept. Self-healing after a game update.
 */
typedef struct { unsigned off; int kind; const char* label; } WEM_SLOT;
static WEM_SLOT g_wem[64];
static int g_wem_n;
static uint64_t g_wem_world;

static void wem_discover(uint64_t world) {
    if (world == g_wem_world && g_wem_n > 0) return;
    g_wem_world = world;
    g_wem_n = 0;
    /* Only the documented private dictionary slots. The old 0x10..0x980
     * sweep dereferenced unrelated world fields and crashed the overlay
     * inside wem_discover before the reader could publish. */
    static const unsigned kWorldDictOff[] = {
        0x18, 0x20, 0x38, 0x40, 0x48, 0x58, 0x60, 0x68, 0xB0, 0xC8,
        0xE0, 0x110, 0x128, 0x140, 0x158, 0x210, 0x218, 0x268, 0x290,
        0x2B0, 0x2B8, 0x2D8, 0x2F0
    };
    for (unsigned wi = 0; wi < sizeof(kWorldDictOff) / sizeof(kWorldDictOff[0]); ++wi) {
        unsigned off = kWorldDictOff[wi];
        uint64_t d = rr_u64(world + off);
        if (!PL(d)) continue;
        int n = 0, st = 0; uint64_t e = 0;
        if (!u_dict(d, &n, &e, &st) || st != 0x18 || n <= 0) continue;
        /* Do not require the first 1..4 rows to classify: some dictionaries
         * start with an empty/recycled entry, and _battleCharacters is a
         * player dictionary that no world kind matches. A dictionary with at
         * least one readable object is walked; cache_world_markers classifies
         * every row individually. */
        int objects = 0;
        for (int i = 0; i < n && i < 8 && !objects; ++i) {
            uint8_t row[0x18]; uint64_t obj = 0;
            if (!rr_read(e + (uint64_t)i * 0x18, row, sizeof row)) break;
            memcpy(&obj, row + 0x10, 8);
            if (PL(obj)) objects = 1;
        }
        if (!objects) continue;
        if (g_wem_n >= (int)(sizeof g_wem / sizeof g_wem[0])) break;
        g_wem[g_wem_n].off = off;
        g_wem[g_wem_n].kind = 0;
        g_wem[g_wem_n].label = "?";
        ++g_wem_n;
    }
    dlog("[wem] world=%llx dicts=%d", (unsigned long long)world, g_wem_n);
    for (int i = 0; i < g_wem_n; ++i)
        dlog("[wem] off=0x%X kind=%d '%s'", g_wem[i].off, g_wem[i].kind, g_wem[i].label);
}

/* Every world dictionary whose entries can carry a marker. The type check now
 * happens after the read, so one table covers containers, machines and every
 * other static prop without a per-kind offset constant.
 */
static void cache_world_markers_impl(void) {
    /* Every dictionary that can hold a world prop. Offsets come from the
     * current dump of WorldEntitiesModel; adding a category here is all a new
     * marker type needs, the classification below is name based.
     */
    LOOT_CACHE staged[RR_MAX_WORLD_MARKERS];
    float distance2[RR_MAX_WORLD_MARKERS]; RR_V3 origin = {0, 0, 0};
    int total = 0; uint64_t world = g_world;
    if (!PL(world)) return;
    wem_discover(world);
    if (g_wem_n <= 0) return;
    uint64_t camera = g_cam_obj;
    int have_origin = camera_validate(camera) && rr_read(camera + RR_OFF_CAM_POS, &origin, sizeof origin) &&
        isfinite(origin.x) && isfinite(origin.y) && isfinite(origin.z);
    BR_Config* cfg = br_get();
    for (int s = 0; s < g_wem_n; ++s) {
        uint64_t dict = rr_u64(world + g_wem[s].off), entries = 0;
        int n = 0, stride = 0;
        int ok_dict = u_dict(dict, &n, &entries, &stride) && n >= 0 && n <= 4096 && stride == 0x18;
        if (!ok_dict) continue;
        g_wm_dicts++;
        g_wm_entries += n;
        int category_start = total;
        for (int i = 0; i < n; ++i) {
            uint8_t row[0x18]; uint64_t obj; int32_t id;
            if (!rr_read(entries + (uint64_t)i * 0x18, row, sizeof row)) break;
            memcpy(&id, row + 8, 4); memcpy(&obj, row + 0x10, 8);
            if (!PL(obj)) continue;
            {
                static int shown;
                if (shown < 12) {
                    char cn[96] = "?";
                    uint64_t kl = u_klass(obj);
                    if (PL(kl)) class_name(kl, cn, sizeof cn);
                    dlog("entry off=0x%X obj=%p class='%s'", g_wem[s].off, (void*)(uintptr_t)obj, cn);
                    ++shown;
                }
            }
            const WORLD_KIND* kind = world_kind_of(obj);
            if (!kind || !world_kind_enabled(cfg, kind->kind)) continue;
            g_wm_kinds++;
            RR_V3 v;
            if (!prop_position(obj, &v)) continue;
            g_wm_pos++;
            float dx = v.x - origin.x, dy = v.y - origin.y, dz = v.z - origin.z;
            float score = dx * dx + dy * dy + dz * dz;
            /* Fair share per dictionary instead of a quarter of the total:
             * a dense loot field used to consume the whole budget and starve
             * every other category, which read as "world ESP does not work".
             */
            int per_dict = RR_MAX_WORLD_MARKERS / (g_wem_n > 0 ? g_wem_n : 1);
            if (per_dict < 8) per_dict = 8;
            int at = rr_world_marker_reserve(distance2, category_start, &total,
                                             per_dict, score, have_origin);
            if (at < 0) continue;
            LOOT_CACHE* m = &staged[at]; memset(m, 0, sizeof *m);
            m->id = id; m->kind = kind->kind; m->pos = v; m->obj = obj;
            snprintf(m->name, sizeof m->name, "%s", kind->label);
            if (kind->kind == 3) {
                /* ContainerModel.<IsEmpty>k__BackingField is a prim model at
                 * 0x38; its payload sits at +RR_OFF_PRIM_VALUE. Marking an empty
                 * container lets the menu filter them instead of guessing.
                 */
                uint64_t empty_model = rr_u64(obj + 0x38);
                unsigned char empty = 0;
                if (PL(empty_model) && rr_read(empty_model + RR_OFF_PRIM_VALUE, &empty, 1) && empty)
                    m->value = -1;
            }
            if (kind->kind == 20) {
                /* CameraModel._isBroken (0x10) is an IPrimitiveData<bool>; the
                 * payload sits at +0x18 like the other prim models.
                 */
                uint64_t broken = rr_u64(obj + 0x10);
                unsigned char off = 0;
                if (PL(broken) && rr_read(broken + RR_OFF_PRIM_VALUE, &off, 1) && off)
                    m->value = -2;                 /* -2 = destroyed */
            }
            if (kind->kind == 21) {
                /* SecurityAlarmModel._isHacked (0x20) mirrors the camera flag. */
                uint64_t hacked = rr_u64(obj + 0x20);
                unsigned char on = 0;
                if (PL(hacked) && rr_read(hacked + RR_OFF_PRIM_VALUE, &on, 1) && on)
                    m->value = -3;                 /* -3 = hacked */
            }
            if (kind->kind == 4) {
                uint64_t state = rr_u64(obj + RR_OFF_DOOR_STATE);
                uint64_t data = u_is(state, "DoorStateModel") ? rr_u64(state + RR_OFF_DOOR_STATE_DATA) : 0;
                uint64_t value = u_is(data, "ReferenceData`1") ? rr_u64(data + RR_OFF_PRIM_VALUE) : 0;
                char dname[24] = {0};
                if (u_is(value, "DoorStateDescription") && u_string(rr_u64(value + 0x10), dname, sizeof dname))
                    snprintf(m->name, sizeof m->name, "Door: %s", dname);
            }
            /* State suffixes, so the label reads what the colour implies. */
            if (m->value == -2) snprintf(m->name, sizeof m->name, "Cam: broken");
            else if (m->value == -3) snprintf(m->name, sizeof m->name, "Alarm: hacked");
        }
    }
    if (world != g_world) return;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    memcpy(g_world_markers, staged, sizeof(staged[0]) * (size_t)total);
    g_nworld_markers = total; g_markers_world = world; g_markers_stamp = GetTickCount();
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
}

static void cache_world_markers(void) {
    __try {
        cache_world_markers_impl();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        static LONG n;
        if (InterlockedIncrement(&n) <= 6)
            dlog("[fault] world markers code=0x%08lX", GetExceptionCode());
    }
}

/* World membership defines hiding-object coverage. Cosmetic type delegates
 * and compiler-generated closure names must not exclude boxes or toilets. */
static void cache_hide_objects(void) {
    uint64_t world = g_world;
    static RR_HIDE_SNAPSHOT staged;
    if (!PL(world) || rr_u64(world) != g_k_world) return;
    if(!rr_hide_read(g_battle_model,world,&staged))memset(&staged,0,sizeof(staged));
    if (world != g_world || rr_u64(world) != g_k_world) return;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    g_hide_snapshot=staged;
    memcpy(g_hide_objects,staged.objects,sizeof(staged.objects[0])*(size_t)staged.nobjects);
    g_nhide_objects=staged.nobjects;g_hide_world=world;g_hide_stamp=GetTickCount();
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
}

static uint64_t loot_delegate_value(uint64_t func, int direct_offset, const char* closure) {
    if (!u_is(func,"Func`1")) return 0;
    uint64_t target=rr_u64(func+0x20);
    if (closure && u_is(target,closure)) return rr_u64(target+(uint64_t)direct_offset);
    if (!u_is(target,"<>c__DisplayClass5_0`1")) return 0;
    uint64_t en=rr_u64(target+0x10); int index=rr_i32(target+0x18);
    if (!u_is(en,"Enum`1")) return 0;
    uint64_t list=rr_u64(en+0x10);
    if (!u_is(list,"List`1")) return 0;
    int count=rr_i32(list+0x18); uint64_t array=rr_u64(list+0x10);
    if (!PL(array) || count<0 || count>100000 || index<0 || index>=count ||
        rr_u64(array+0x18)<(uint64_t)count) return 0;
    return rr_u64(array+0x20+(uint64_t)index*8);
}

/* Runs on the discovery worker. A slot is published only after its world,
 * state, description, position and item have all been validated. */
/* Track rejection reasons per loot kind. An invalid chain must remain
 * distinguishable from a successfully read empty/taken flag.
 */
enum {
    LST_SEEN = 0,   /* dictionary entries                                  */
    LST_CLASS,      /* obj is not the expected node class                  */
    LST_DESC,       /* description class wrong, or its key does not match  */
    LST_POS,        /* position unreadable or not finite                   */
    LST_EMPTY,      /* node is already empty/taken - the normal skip        */
    LST_FLAG,       /* the empty/taken flag itself is unreadable            */
    LST_LOOT,       /* loot description class wrong                        */
    LST_INV,        /* item description class wrong                        */
    LST_RARITY,     /* rarity outside 1..6                                 */
    LST_NAME,       /* item name unreadable                                */
    LST_N
};
static int g_loot_stat[2][LST_N];

static void cache_loot(int kind) {
    uint64_t world=g_world;
    int st[LST_N];
    if (!PL(world) || rr_u64(world)!=g_k_world) return;
    LOOT_CACHE staged[RR_MAX_LOOT];
    int total=0;
    uint64_t dict=rr_u64(world+(kind==1?RR_OFF_WEM_LOOTS:RR_OFF_WEM_LOOT_NODES)), entries=0;
    int n=0,stride=0;
    memset(st,0,sizeof st);
    /* u_dict is the single source for the header. rr_ok() is a process-wide
     * last-read flag, so another worker could clear it between our read and
     * the check and drop every vehicle/loot dictionary (live: veh=0 with 25
     * cars in the world). The count can also change between two reads. */
    if (!PL(dict) || !u_dict(dict,&n,&entries,&stride) || stride!=0x18 ||
        n<0 || n>4096) return;
    for (int i=0;i<n && total<RR_MAX_LOOT;++i) {
        uint8_t entry[0x18]; int32_t key; uint64_t obj;
        if (!rr_read(entries+(uint64_t)i*0x18,entry,sizeof(entry))) break;
        st[LST_SEEN]++;
        memcpy(&key,entry+8,4); memcpy(&obj,entry+0x10,8);
        if (kind==1) {
            /* Current build: <Loots> is a ReadOnly.Dictionary of LootModel.
             * Its InteractPositionModel is the marker position; the item
             * description is resolved by the world-marker pass, so this row
             * only has to give the loot layer a position and a stable id. */
            const WORLD_KIND* wk = world_kind_of(obj);
            if ((!wk || wk->kind != 5) && !u_is(obj, "Loot")) { st[LST_CLASS]++; continue; }
            RR_V3 pos;
            int have = prop_position(obj, &pos);
            if (!have) {
                /* Newer loot rows keep the transform one hop deeper. */
                uint64_t tr = rr_u64(obj + 0x20);
                if (PL(tr)) have = rr_read(tr + 0x38, &pos, sizeof pos);
            }
            if (!have ||
                !isfinite(pos.x) || !isfinite(pos.y) || !isfinite(pos.z) ||
                fabsf(pos.x)>500000 || fabsf(pos.y)>500000 || fabsf(pos.z)>500000) { st[LST_POS]++; continue; }
            LOOT_CACHE *l=&staged[total]; memset(l,0,sizeof(*l));
            l->id=key; l->kind=1; l->rarity=-1; l->pos=pos; l->obj=obj;
            snprintf(l->name,sizeof l->name,"%s","Loot");
            ++total;
            continue;
        }
        if (!u_is(obj,"LootNodeModel")) { st[LST_CLASS]++; continue; }
        uint64_t desc=rr_u64(obj+0x10), inventory=0, lootobj=0;
        if (!u_is(desc,"LocationLootNodeDescription") ||
            rr_i32(desc+0x20)!=key) { st[LST_DESC]++; continue; }
        RR_V3 pos;
        uint64_t pos_addr = desc + 0x38;
        if (!rr_read(pos_addr,&pos,sizeof(pos)) ||
            !isfinite(pos.x) || !isfinite(pos.y) || !isfinite(pos.z) ||
            fabsf(pos.x)>500000 || fabsf(pos.y)>500000 || fabsf(pos.z)>500000) { st[LST_POS]++; continue; }
        uint64_t flag_addr = 0;
        {
            uint64_t emptyflag=rr_u64(obj+0x30),data=PL(emptyflag)?rr_u64(emptyflag+0x10):0;
            uint8_t value=255;
            if (!u_is(emptyflag,"PrimitiveModel`1") || !u_is(data,"BoolData") ||
                !rr_read(data+0x18,&value,1)) { st[LST_FLAG]++; continue; }
            if (value!=0) { st[LST_EMPTY]++; continue; }
            flag_addr = data + 0x18;
            uint64_t loot=loot_delegate_value(rr_u64(desc+0x30),0x18,"<>c__DisplayClass46_0");
            if (!u_is(loot,"LootNodeLootDescription")) { st[LST_LOOT]++; continue; }
            lootobj=loot;
            inventory=loot_delegate_value(rr_u64(loot+0x30),0x10,"<>c__DisplayClass3_0");
        }
        if (!u_is(inventory,"InventoryItemDescription")) { st[LST_INV]++; continue; }
        int rarity=rr_i32(inventory+0x30);
        if (!rr_ok() || rarity<0 || rarity>6) { st[LST_RARITY]++; continue; }
        LOOT_CACHE *l=&staged[total]; memset(l,0,sizeof(*l));
        if (!u_string(rr_u64(inventory+0x10),l->name,sizeof(l->name))) { st[LST_NAME]++; continue; }
        l->id=key; l->kind=kind; l->rarity=rarity; l->pos=pos;
        l->obj=obj; l->pos_addr=pos_addr; l->flag_addr=flag_addr;
        l->desc=desc; l->loot=lootobj; l->inv=inventory;
        ++total;
    }
    if (world!=g_world || rr_u64(world)!=g_k_world) return;
    int slot=kind-1;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    memcpy(g_loot[slot],staged,sizeof(LOOT_CACHE)*(size_t)total);
    g_nloot[slot]=total; g_loot_world[slot]=world; g_loot_stamp[slot]=GetTickCount();
    memcpy(g_loot_stat[slot],st,sizeof st);
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
}

/* Loot vacuum. */

/* Writes to loot state, from the addresses cache_loot already validated.
 *
 *   mode 0 "move"  - write the local player's position over each loot
 *                    position, so proximity pickup sees the item there
 *   mode 1 "taken" - set the taken (loose loot) / empty (node) flag
 *
 * apply == 0 resolves and counts only: that is how to see what would be
 * touched before anything changes.
 *
 * Every entry is re-validated immediately before its write - the model still
 * has the expected class name, and its flag is still 0 - so a cache entry that
 * aged out is skipped instead of writing through a stale address. Writes are
 * capped per call for the same reason.
 *
 * Not re-entrant: one caller at a time (the diagnostic mode or the overlay's
 * worker), which is why the staging buffer below can be static.
 */
int rr_loot_vacuum(int mode, int apply, RR_V3* local_pos_out,
                   int* out_ok, int* out_skipped) {
    static LOOT_CACHE items[RR_MAX_LOOT];
    RR_V3 local_pos;
    int have_local = 0, ok = 0, skipped = 0;
    enum { MAX_WRITES = 64 };

    if (out_ok) *out_ok = 0;
    if (out_skipped) *out_skipped = 0;
    memset(&local_pos, 0, sizeof(local_pos));
    if (local_pos_out) memset(local_pos_out, 0, sizeof(*local_pos_out));
    if (!g_cs_ready) return 0;

    /* The local player's transform is the destination for mode 0. */
    for (int i = 0; i < g_ncache; ++i) {
        RR_V3 p;

        if (!g_cache[i].local || !PL(g_cache[i].tr)) continue;
        if (!rr_read(g_cache[i].tr + RR_OFF_CTM_X, &p, sizeof(p))) continue;
        if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) continue;
        local_pos = p;
        have_local = 1;
        break;
    }
    if (local_pos_out && have_local) memcpy(local_pos_out, &local_pos, sizeof(local_pos));
    if (mode == 0 && !have_local) return 0;

    for (int kind = 0; kind < 2; ++kind) {
        const char* want = kind == 1 ? "RandomLootObjectModel" : "LootNodeModel";
        int n;

        /* Copy under the lock; the writes below are IOCTLs and must not hold it. */
        EnterCriticalSection(&g_cache_cs);
        n = g_nloot[kind];
        if (n > RR_MAX_LOOT) n = RR_MAX_LOOT;
        memcpy(items, g_loot[kind], sizeof(LOOT_CACHE) * (size_t)n);
        LeaveCriticalSection(&g_cache_cs);

        for (int i = 0; i < n; ++i) {
            const LOOT_CACHE* e = &items[i];
            uint8_t flag = 1;

            if (!PL(e->obj) || !PL(e->flag_addr) || !u_is(e->obj, want)) { skipped++; continue; }
            if (!rr_read(e->flag_addr, &flag, 1) || flag != 0) { skipped++; continue; }

            if (!apply) { ok++; continue; }
            if (ok >= MAX_WRITES) { skipped++; continue; }

            if (mode == 1) {
                uint8_t one = 1;
                if (rr_write(e->flag_addr, &one, 1)) ok++; else skipped++;
            } else {
                if (rr_write(e->pos_addr, &local_pos, sizeof(local_pos))) ok++; else skipped++;
            }
        }
    }

    if (out_ok) *out_ok = ok;
    if (out_skipped) *out_skipped = skipped;
    return ok + skipped;
}

/* Clear addresses and caches tied to the previous process before discovery
 * in a new attachment. Heap addresses from the old process are not reusable
 * even if its replacement has the same executable name.
 */
void game_reattach_reset(void) {
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    g_ncache = 0;
    g_nvehicles = 0;
    g_nloot[0] = g_nloot[1] = 0;
    g_nworld_markers = 0; g_markers_world = 0; g_markers_stamp = 0;
    g_nhide_objects = 0;
    memset(&g_hide_snapshot,0,sizeof(g_hide_snapshot));
    g_hide_world = 0;
    g_hide_stamp = 0;
    g_loot_world[0] = g_loot_world[1] = 0;
    g_loot_stamp[0] = g_loot_stamp[1] = 0;
    g_vehicle_world = 0;
    g_vehicle_generation++;
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    g_world = 0;
    g_cam_obj = 0;
    g_k_world = 0;
    g_k_char = 0;
    g_k_cam = 0;
    g_k_battle = 0;
    g_battle = 0;
    g_battle_model = 0;
    g_views_updater = 0;
    g_aim_updater = 0;
    g_saved_pid = 0;
    g_saved_world = 0;
    g_nregions = 0;
    g_nheap = 0;
}

/* Address of the local player's BattleCharacterModel, 0 when the roster is not
 * published yet. Read-only view of the cache under the same lock the scan
 * worker uses. */
uint64_t rr_local_player(void) {
    uint64_t obj = 0;
    int i;
    if (!g_cs_ready) return 0;
    EnterCriticalSection(&g_cache_cs);
    for (i = 0; i < g_ncache; ++i)
        if (g_cache[i].local) { obj = g_cache[i].obj; break; }
    LeaveCriticalSection(&g_cache_cs);
    return obj;
}

int rr_loot_snapshot(RR_LOOT_ENT* out, int max) {    int total = 0, slot;
    if (!out || max <= 0 || !g_cs_ready) return 0;
    for (slot = 0; slot < 2 && total < max; ++slot) {
        int i, n;
        EnterCriticalSection(&g_cache_cs);
        n = g_nloot[slot];
        if (n > RR_MAX_LOOT) n = RR_MAX_LOOT;
        for (i = 0; i < n && total < max; ++i) {
            const LOOT_CACHE* s = &g_loot[slot][i];
            RR_LOOT_ENT* d = &out[total++];
            memset(d, 0, sizeof(*d));
            d->obj = s->obj; d->desc = s->desc;
            d->loot = s->loot; d->inv = s->inv;
            d->pos_addr = s->pos_addr; d->flag_addr = s->flag_addr;
            d->id = s->id; d->kind = s->kind; d->rarity = s->rarity; d->pos = s->pos;
            strncpy(d->name, s->name, sizeof(d->name) - 1);
        }
        LeaveCriticalSection(&g_cache_cs);
    }
    return total;
}

int rr_loot_refresh(RR_LOOT_DEBUG* dbg) {
    uint64_t dict;
    int used;

    if (dbg) {
        memset(dbg, 0, sizeof(*dbg));
        dbg->world = g_world;
        dbg->entries_nodes = -1;
        dbg->entries_loose = -1;
    }
    if (!PL(g_world)) return 0;

    dict = rr_u64(g_world + RR_OFF_WEM_LOOT_NODES); /* nodes */
    if (dbg) dbg->dict_nodes = dict;
    if (PL(dict)) {
        used = -1;
        if (rr_read(dict + U_DICT_COUNT, &used, 4) && dbg) dbg->entries_nodes = used;
    }
    dict = rr_u64(g_world + RR_OFF_WEM_LOOTS);      /* loose loot */
    if (dbg) dbg->dict_loose = dict;
    if (PL(dict)) {
        used = -1;
        if (rr_read(dict + U_DICT_COUNT, &used, 4) && dbg) dbg->entries_loose = used;
    }

    /* Both kinds, because the caller does not know which one it wants and each
     * one writes only its own slot. */
    cache_loot(1);
    cache_loot(2);

    if (dbg) {
        int s;
        for (s = 0; s < 2; ++s) {
            int seen = g_loot_stat[s][LST_SEEN];
            int emp = g_loot_stat[s][LST_EMPTY];
            int bad = seen - g_nloot[s] - emp;
            if (bad < 0) bad = 0;
            if (s == 0) { dbg->loose_seen = seen; dbg->loose_empty = emp; dbg->loose_bad = bad; }
            else        { dbg->nodes_seen = seen; dbg->nodes_empty = emp; dbg->nodes_bad = bad; }
        }
        dbg->cached = g_nloot[0] + g_nloot[1];
    }
    return g_nloot[0] + g_nloot[1];
}

/* Count a vehicle's seat flags only if every entry can be read and validated.
 * A failed read is unknown, not evidence that the vehicle is empty. */
static int vehicle_seat_count(uint64_t seats, int* occupied) {
    if (!PL(seats) || !class_named(rr_u64(seats), "VehicleSeatsModel")) return 0;
    uint64_t map=rr_u64(seats+RR_OFF_SEATS_DATA);
    if (!PL(map) || !class_named(rr_u64(map), "ReferenceMapData`2")) return 0;
    uint64_t list=rr_u64(map+0x18);
    if (!PL(list) || !class_named(rr_u64(list), "List`1")) return 0;
    int n=-1; uint64_t array=rr_u64(list+0x10), length=0;
    if (!rr_read(list+0x18,&n,4) || n<1 || n>32 || !PL(array) ||
        !rr_read(array+0x18,&length,8) || length<(uint64_t)n || length>256) return 0;
    uint64_t items[32];
    if (!rr_read(array+0x20,items,(size_t)n*sizeof(items[0]))) return 0;
    int count=0;
    for (int i=0;i<n;++i) {
        uint64_t seat=items[i];
        if (!PL(seat) || !class_named(rr_u64(seat),"VehicleSeatData")) return 0;
        uint64_t flag=rr_u64(seat+RR_OFF_SEAT_OCCUPIED);
        uint8_t value=255;
        if (!PL(flag) || !class_named(rr_u64(flag),"BoolData") ||
            !rr_read(flag+0x18,&value,1) || value>1) return 0;
        if (value) {
            uint64_t iddata=rr_u64(seat+RR_OFF_SEAT_ENTITY_ID); int32_t id=-1;
            if (!PL(iddata) || !rr_read(iddata+0x18,&id,4) || id<0) return 0;
            ++count;
        }
    }
    *occupied=count; return 1;
}

static void cache_vehicle_render_root(VEH_CACHE* vehicle, uint64_t transform) {
    if (!u_is(transform, "Transform")) return;
    uint64_t native = rr_u64(transform + 0x10);
    uint64_t hierarchy = PL(native) ? rr_u64(native + 0x28) : 0;
    int index = PL(native) ? rr_i32(native + 0x30) : -1;
    int capacity = PL(hierarchy) ? rr_i32(hierarchy + 0x10) : 0;
    if (capacity <= 0 || capacity > 65536 || index < 0 || index >= capacity) return;
    uint64_t arrays[4];
    if (!rr_read(hierarchy + 0x18, arrays, sizeof(arrays)) || !PL(arrays[0]) ||
        !PL(arrays[1]) || !PL(arrays[3]) || rr_u64(arrays[3] + (uint64_t)index * 8) != native) return;
    int depth = 0;
    while (index >= 0 && index < capacity && depth < RR_VEHICLE_POSE_DEPTH) {
        vehicle->render_trs[depth++] = arrays[0] + (uint64_t)index * sizeof(MESH_TRS);
        if (!rr_read(arrays[1] + (uint64_t)index * sizeof(index), &index, sizeof(index))) return;
    }
    if (index == -1) {
        vehicle->render_depth = depth;
        vehicle->render_transform = transform;
        vehicle->render_native = native;
        vehicle->render_hierarchy = hierarchy;
        vehicle->render_index = rr_i32(native + 0x30);
        vehicle->render_view_at = GetTickCount();
    }
}

/* Match model IDs to the vehicle roots used by the rendered scene. */
static void cache_vehicle_views(VEH_CACHE* vehicles, int count) {
    uint64_t updater=g_views_updater, battle=g_battle;
    if (!views_updater_valid(updater,battle) || rr_u64(battle+RR_OFF_BATTLE_WORLD)!=g_world) return;
    for (int kind=0;kind<2;++kind) {
        uint64_t dict=rr_u64(updater+(kind?RR_OFF_VIEWS_HELICOPTERS:RR_OFF_VIEWS_CARS)), entries=0;
        int n=0,stride=0;
        if (!u_dict(dict,&n,&entries,&stride) || n>4096 || stride!=0x18) continue;
        for (int i=0;i<n;++i) {
            uint8_t entry[0x18]; int32_t id; uint64_t view;
            if (!rr_read(entries+(uint64_t)i*0x18,entry,sizeof(entry))) break;
            memcpy(&id,entry+8,4); memcpy(&view,entry+0x10,8);
            if (!PL(view)) continue;
            int j; for (j=0;j<count;++j) if (vehicles[j].kind==kind && vehicles[j].id==id) break;
            if (j==count || !class_named(rr_u64(view),kind?"HelicopterEntityView":"CarEntityView")) continue;
            if (br_get()->vehicle_chams || br_get()->show_vehicle_markers)
                cache_vehicle_render_root(&vehicles[j], rr_u64(view + (kind ? 0x30 : 0x28)));
            int want_marker = br_get()->show_vehicle_markers;
#ifdef RR_PORT_DIAGNOSTICS
            want_marker = want_marker || br_get()->show_vehicles;
#endif
            if (!want_marker) continue;
            uint64_t ve=rr_u64(view+0x20);
            if (!PL(ve) || !class_named(rr_u64(ve),"VehicleEntityView")) continue;
            uint64_t marker=rr_u64(ve+0x58);
            if (!PL(marker) || !class_named(rr_u64(marker),"VehicleMarkerRootView")) continue;
            uint64_t tr=rr_u64(marker+0x20);
            if (!PL(tr) || !class_named(rr_u64(tr),"Transform")) continue;
            uint64_t native=rr_u64(tr+0x10), h=PL(native)?rr_u64(native+0x28):0;
            int idx=PL(native)?rr_i32(native+0x30):-1;
            int capacity=PL(h)?rr_i32(h+0x10):0;
            uint64_t pointers=PL(h)?rr_u64(h+0x30):0;
            if (capacity<1 || capacity>2048 || idx<0 || idx>=capacity || !PL(pointers) ||
                rr_u64(pointers+(uint64_t)idx*8)!=native) continue;
            vehicles[j].marker_transform=tr; vehicles[j].marker_native=native;
            vehicles[j].marker_h=h; vehicles[j].marker_idx=idx;
        }
    }
}

/* Authoritative world dictionaries contain only currently replicated cars and
 * helicopters. Validate both dictionary key and object ID before publishing. */
static void vehicle_owner_role(uint64_t object, int kind, char* role, size_t capacity) {
    if (!capacity) return;
    role[0] = 0;
    const unsigned role_off = kind == 0 ? RR_OFF_CAR_OWNER_ROLE
                             : kind == 1 ? RR_OFF_HELI_OWNER_ROLE
                                         : RR_OFF_VEHICLE_OWNER_ROLE;
    uint64_t model = rr_u64(object + role_off);
    if (!u_is(model, "PrimitiveModel`1")) return;
    uint64_t data = rr_u64(model + 0x10);
    if (!u_is(data, "ReferenceData`1")) return;
    uint64_t description = rr_u64(data + RR_OFF_REF_VALUE);
    if (!u_is(description, nx_join2("Pla","yerRoleDescription"))) return;
    if (!u_string(rr_u64(description + RR_OFF_DESC_NAME), role, capacity)) role[0] = 0;
}

static void cache_vehicles(void) {
    uint64_t world = g_world, klass = 0;
    if (!PL(world) || !rr_read(world, &klass, 8) || klass != g_k_world) {
        static LONG once;
        if (InterlockedIncrement(&once) <= 4)
            dlog("[veh] reject world=%llx klass=%llx gk=%llx",
                 (unsigned long long)world, (unsigned long long)klass,
                 (unsigned long long)g_k_world);
        return;
    }
    int count = 0;
    /* 0 = CarModel (_cars), 1 = HelicopterModel (_helicopters),
     * 2 = VehicleModel (_vehicles: vans/trucks). Every kind publishes the
     * same marker row so the renderer can draw all of them. */
    for (int kind = 0; kind < 3; ++kind) {
        int begin = count, failed = 0;
        uint64_t dict = rr_u64(world + (kind == 0 ? RR_OFF_WEM_CARS
                                           : kind == 1 ? RR_OFF_WEM_HELICOPTERS
                                                       : RR_OFF_WEM_VEHICLES));
        const char* want_class = kind == 0 ? "CarModel"
                               : kind == 1 ? "HelicopterModel" : "VehicleModel";
        const unsigned id_off = kind == 1 ? RR_OFF_HELI_ID : RR_OFF_CAR_ID;
        const unsigned tr_off = kind == 0 ? RR_OFF_CAR_TRANSFORM
                              : kind == 1 ? RR_OFF_HELI_TRANSFORM
                                          : RR_OFF_VEHICLE_TRANSFORM;
        const unsigned seats_off = kind == 0 ? RR_OFF_CAR_SEATS
                                 : kind == 1 ? RR_OFF_HELI_SEATS
                                             : RR_OFF_VEHICLE_SEATS;
        const unsigned engine_off = kind == 0 ? RR_OFF_CAR_ENGINE : RR_OFF_VEHICLE_ENGINE;
        const unsigned owner_off = kind == 0 ? RR_OFF_CAR_CHAR_OWNER : RR_OFF_VEHICLE_CHAR_OWNER;
        int n = 0, stride = 0; uint64_t entries = 0;
        if (!PL(dict) || !u_dict(dict, &n, &entries, &stride) || stride != 0x18 ||
            n < 0 || n > 4096) failed = 1;
        dlog("[veh] kind=%d dict=%llx n=%d stride=%x failed=%d", kind,
             (unsigned long long)dict, n, stride, failed);
        /* Tolerate a concurrent dict mutation: the game spawns and despawns
         * vehicles between reads. u_dict's own bounds checks are the safety
         * net; trust its entry count instead of comparing a second read. */
        for (int i = 0; !failed && i < n && count < RR_MAX_VEHICLES; ++i) {
            uint8_t entry[0x18], head[(RR_OFF_CAR_ID > RR_OFF_HELI_ID ? RR_OFF_CAR_ID : RR_OFF_HELI_ID) + 4];
            int32_t key, id; uint64_t obj, k;
            if (!rr_read(entries + (uint64_t)i * 0x18, entry, sizeof(entry))) { failed = 1; break; }
            memcpy(&key, entry + 8, 4); memcpy(&obj, entry + 0x10, 8);
            if (!PL(obj) || !rr_read(obj, head, sizeof(head))) continue;
            memcpy(&k, head, 8); memcpy(&id, head + id_off, 4);
            if (id != key || !class_named(k, want_class)) continue;
            uint64_t tr = rr_u64(obj + tr_off);
            /* Some freshly spawned cars expose the model before the transform
             * slot is linked. Keep the row; the marker path resolves position
             * from the object transform as a fallback. */
            VEH_CACHE* v = &g_vehicles_stage[count];
            memset(v, 0, sizeof(*v));
            v->obj = obj; v->klass = k; v->tr = tr; v->id = id; v->kind = kind;
            vehicle_owner_role(obj, kind, v->role, sizeof(v->role));
            /* Owner nickname: CharacterOwner -> OwnerNickname (prim string).
             * CarModel and VehicleModel keep it at the same relative spot.
             */
            {
                uint64_t owner = rr_u64(obj + owner_off);
                if (PL(owner)) {
                    uint64_t nick = rr_u64(owner + 0x10);   /* OwnerNickname prim */
                    char nick_buf[48] = {0};
                    if (PL(nick) && u_string(nick, nick_buf, sizeof nick_buf))
                        snprintf(v->role, sizeof v->role, "%s", nick_buf);
                }
                /* Engine on/off lives on the engine model, one bool. */
                uint64_t eng = rr_u64(obj + engine_off);
                if (PL(eng)) v->occupants = (rr_u64(eng + 0x10) ? 1 : 0);  /* running */
            }
            int want_seats = br_get()->show_vehicle_markers && br_get()->show_vehicle_occupants;
#ifdef RR_PORT_DIAGNOSTICS
            want_seats |= br_get()->show_vehicles;
#endif
            if (want_seats) {
                uint64_t seats=rr_u64(obj+seats_off);
                v->occupants_known=vehicle_seat_count(seats,&v->occupants);
            }
            if (kind == 2) {
                snprintf(v->name, sizeof(v->name), "%s", "VAN");
            } else {
                uint64_t desc = rr_u64(obj + (kind ? RR_OFF_HELI_DESC : RR_OFF_CAR_DESC));
                uint64_t name = PL(desc) ? rr_u64(desc + 0x10) : 0;
                if (PL(name)) u_string(name, v->name, sizeof(v->name));
                if (!v->name[0])
                    snprintf(v->name, sizeof(v->name), "%s", kind ? "HELI" : "CAR");
            }
            ++count;
        }
        if (failed) {
            count = begin;
            if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
            for (int i = 0; g_vehicle_world == world && i < g_nvehicles && count < RR_MAX_VEHICLES; ++i)
                if (g_vehicles[i].kind == kind) {
                    g_vehicles_stage[count] = g_vehicles[i];
                    g_vehicles_stage[count].occupants_known=0;
                    g_vehicles_stage[count++].occupants=0;
                }
            if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
        }
    }
    /* _cars and _vehicles describe the same spawned entities on this build.
     * Publishing both produced two cards ("CAR 14m" and "VAN 14m") on one
     * car. Merge rows with the same id, or with world positions within 1 m;
     * the CarModel row (kind 0) wins when both describe the same entity. */
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ) {
            int dup = (g_vehicles_stage[i].obj == g_vehicles_stage[j].obj) ||
                      (g_vehicles_stage[i].id == g_vehicles_stage[j].id);
            if (!dup && PL(g_vehicles_stage[i].tr) && PL(g_vehicles_stage[j].tr)) {
                RR_V3 a, b;
                if (rr_read(g_vehicles_stage[i].tr + 0x38, &a, sizeof a) &&
                    rr_read(g_vehicles_stage[j].tr + 0x38, &b, sizeof b) &&
                    isfinite(a.x) && isfinite(a.y) && isfinite(a.z) &&
                    isfinite(b.x) && isfinite(b.y) && isfinite(b.z)) {
                    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
                    if (dx * dx + dy * dy + dz * dz < 9.0f) dup = 1;
                }
            }
            if (!dup) { ++j; continue; }
            if (g_vehicles_stage[j].kind < g_vehicles_stage[i].kind)
                g_vehicles_stage[i] = g_vehicles_stage[j];
            for (int k = j; k + 1 < count; ++k) g_vehicles_stage[k] = g_vehicles_stage[k + 1];
            --count;
        }
    }
    dlog("[veh] count=%d world=%llx", count, (unsigned long long)world);
    if (world != g_world) return;
    for (int i = 0; i < count; ++i) g_vehicles_stage[i].render_depth = 0;
    cache_vehicle_views(g_vehicles_stage,count);
    if (world != g_world) return;
    static VEH_CACHE previous_vehicles[RR_MAX_VEHICLES];
    int previous_count=0;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    if (g_vehicle_world == world) {
        previous_count=g_nvehicles;
        if (previous_count>0) memcpy(previous_vehicles,g_vehicles,
                                     (size_t)previous_count*sizeof(previous_vehicles[0]));
    }
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    /* Keep a recently validated render root through an incomplete view-table
     * refresh. The model, transform, hierarchy and native slot must still
     * match; sampling validates the TRS chain again before it is drawn. */
    for (int i=0; i<count; ++i) {
        VEH_CACHE* v=&g_vehicles_stage[i];
        if (v->render_depth) continue;
        for (int j=0; j<previous_count; ++j) {
            const VEH_CACHE* old=&previous_vehicles[j];
            if (old->obj!=v->obj || old->id!=v->id || old->kind!=v->kind ||
                !old->render_depth || !old->render_view_at ||
                GetTickCount()-old->render_view_at>1500) continue;
            uint64_t h=old->render_hierarchy, native=old->render_native;
            int capacity=PL(h)?rr_i32(h+0x10):0;
            uint64_t slots=PL(h)?rr_u64(h+0x30):0;
            if (old->render_index<0 || old->render_index>=capacity || capacity>65536 ||
                !PL(slots) || rr_u64(old->render_transform+0x10)!=native ||
                rr_u64(native+0x28)!=h || rr_i32(native+0x30)!=old->render_index ||
                rr_u64(slots+(uint64_t)old->render_index*8)!=native) break;
            memcpy(v->render_trs,old->render_trs,sizeof(v->render_trs));
            v->render_depth=old->render_depth;
            v->render_transform=old->render_transform; v->render_native=native;
            v->render_hierarchy=h; v->render_index=old->render_index;
            v->render_view_at=old->render_view_at;
            break;
        }
    }
    if (world != g_world) return;
    /* Speed from the transform delta since the previous fill. The reader runs a
     * few times a second, which is enough to read a vehicle's speed to within a
     * few percent once smoothed.
     */
    {
        DWORD now = GetTickCount();
        for (int i = 0; i < count; ++i) {
            VEH_CACHE* v = &g_vehicles_stage[i];
            RR_V3 pos;
            if (!PL(v->tr) || !rr_read(v->tr + RR_OFF_CTM_X, &pos, sizeof pos)) continue;
            /* Inherit the baseline from the previous fill of the same object, so
             * the delta covers a real interval instead of one refresh. */
            for (int j = 0; j < previous_count; ++j) {
                if (previous_vehicles[j].obj != v->obj) continue;
                v->last_pos = previous_vehicles[j].last_pos;
                v->last_at = previous_vehicles[j].last_at;
                v->speed = previous_vehicles[j].speed;
                break;
            }
            if (v->last_at && now > v->last_at) {
                float dx = pos.x - v->last_pos.x, dy = pos.y - v->last_pos.y, dz = pos.z - v->last_pos.z;
                float dt = (float)(now - v->last_at) / 1000.0f;
                float inst = sqrtf(dx * dx + dy * dy + dz * dz) / dt;
                if (isfinite(inst) && inst < 200.0f) {
                    v->speed = v->speed * 0.6f + inst * 0.4f;      /* smoothed */
                    v->vel.x = v->vel.x * 0.5f + (dx / dt) * 0.5f;
                    v->vel.y = v->vel.y * 0.5f + (dy / dt) * 0.5f;
                    v->vel.z = v->vel.z * 0.5f + (dz / dt) * 0.5f;
                }
            }
            v->last_pos = pos;
            v->last_at = now;
        }
    }
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    memcpy(g_vehicles, g_vehicles_stage, sizeof(VEH_CACHE) * (size_t)count);
    g_nvehicles = count;
    g_vehicle_world = world;
    ++g_vehicle_generation;
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
}

#ifdef RR_INTERNAL
/* Unity 2026-11-13 scene APIs, called only from the Cinemachine callback. */
#define UNITY_FN(rva, type) ((type)(uintptr_t)(g_module + (rva)))
typedef uint64_t (*SC_GET_OBJ)(void*);
typedef uint64_t (*SC_GET_REF)(uint64_t, void*);
typedef void (*SC_SET_REF)(uint64_t, uint64_t, void*);
typedef RR_V3* (*SC_GET_POS)(RR_V3*, uint64_t, void*);
typedef RR_Q4* (*SC_GET_COLOR)(RR_Q4*, uint64_t, void*);
typedef void (*SC_SET_COLOR)(uint64_t, const RR_Q4*, void*);
typedef int (*SC_GET_INT)(uint64_t, void*);
typedef void (*SC_SET_INT)(uint64_t, int, void*);
typedef float (*SC_GET_FLOAT)(uint64_t, void*);
typedef void (*SC_SET_FLOAT)(uint64_t, float, void*);

static int scene_alive(uint64_t obj) {
    return PL(obj) && PL(rr_u64(obj + 0x10));
}

static RR_Q4 scene_color(const BR_Config* cfg, int slot) {
    return (RR_Q4){cfg->color[slot].rgb[0]/255.0f, cfg->color[slot].rgb[1]/255.0f,
                   cfg->color[slot].rgb[2]/255.0f, 1.0f};
}

static uint64_t scene_type(const char* name) {
    typedef uint64_t (*TYPE_FN)(uint64_t);
    HMODULE ga = (HMODULE)(uintptr_t)g_module;
    TYPE_FN class_type = (TYPE_FN)GetProcAddress(ga, "il2cpp_class_get_type");
    TYPE_FN type_object = (TYPE_FN)GetProcAddress(ga, "il2cpp_type_get_object");
    const uint64_t klass = resolve_class_api(name);
    return class_type && type_object && klass ? type_object(class_type(klass)) : 0;
}

static void scene_atmosphere_frame(const BR_Config* cfg) {
    static const unsigned fields[] = {0x84, 0x98, 0x240, 0x258, 0x268, 0x278, 0x288,
                                      0x2CC, 0x2D8, 0x2E0, 0x324};
    static const unsigned sizes[] = {1, 4, 1, 16, 16, 16, 16, 4, 4, 1, 1};
    static unsigned char original[_countof(fields)][16];
    static uint64_t settings, controller, sky_type, world;
    static DWORD attempted;
    const int custom_fog = cfg->world_fog_custom && !cfg->world_fog_off;
    const int active = cfg->world_fog_off || custom_fog || cfg->world_sky_glow;
    if (settings && (!active || world != g_world || !scene_alive(controller) ||
                     rr_u64(controller + 0x20) != settings)) {
        if (scene_alive(settings) && u_is(settings, "SkySettings"))
            for (int i=0; i<_countof(fields); ++i)
                memcpy((void*)(uintptr_t)(settings+fields[i]), original[i], sizes[i]);
        settings = 0;
    }
    if (!active) return;
    if (!settings) {
        const DWORD now = GetTickCount();
        if (world == g_world && now-attempted < 1000) return;
        attempted = now;
        world = g_world;
        if (!sky_type) sky_type = scene_type("SkyController");
        if (!sky_type) return;
        controller = UNITY_FN(0x628E690u, SC_GET_REF)(sky_type, NULL);
        const uint64_t candidate = scene_alive(controller) && u_is(controller, "SkyController")
            ? rr_u64(controller + 0x20) : 0;
        if (!scene_alive(candidate) || !u_is(candidate, "SkySettings")) return;
        for (int i=0; i<_countof(fields); ++i)
            if (!rr_read(candidate+fields[i], original[i], sizes[i])) return;
        settings = candidate;
    }

    const unsigned char on = 1, off = 0;
    const float glow = cfg->world_sky_glow * .01f;
    const float density = cfg->world_fog_density * .001f;
    const float distance = (float)cfg->world_fog_distance;
    const RR_Q4 color = scene_color(cfg, BR_COLOR_FOG);
    const void* values[] = {
        cfg->world_sky_glow ? &on : original[0],
        cfg->world_sky_glow ? (const void*)&glow : original[1],
        cfg->world_fog_off ? &off : custom_fog ? &on : original[2],
        custom_fog ? (const void*)&color : original[3],
        custom_fog ? (const void*)&color : original[4],
        custom_fog ? (const void*)&color : original[5],
        custom_fog ? (const void*)&color : original[6],
        custom_fog ? (const void*)&density : original[7],
        custom_fog ? (const void*)&distance : original[8],
        custom_fog ? &off : original[9], custom_fog ? &off : original[10]
    };
    for (int i=0; i<_countof(fields); ++i)
        memcpy((void*)(uintptr_t)(settings+fields[i]), values[i], sizes[i]);
}

static void world_lighting_frame(uint64_t camera, const BR_Config* cfg) {
    static uint64_t light, settings_world, sky_camera;
    static int sky_flags, fog_original;
    static float sunlight;
    static RR_Q4 sky_color;
    const uint64_t world = g_world;
    const int sky_on = cfg->world_sky_color || cfg->world_sky_off;

    if (sky_camera && (!sky_on || sky_camera != camera || settings_world != world)) {
        if (scene_alive(sky_camera)) {
            UNITY_FN(0x61E2FD0u, SC_SET_COLOR)(sky_camera, &sky_color, NULL);
            UNITY_FN(0x61E3320u, SC_SET_INT)(sky_camera, sky_flags, NULL);
        }
        sky_camera = 0;
    }
    if (settings_world != world) {
        settings_world = world;
        fog_original = 0;
    }
    if (cfg->world_sun || light) {
        const uint64_t sun = UNITY_FN(0x6211280u, SC_GET_OBJ)(NULL);
        if (light && (sun != light || !cfg->world_sun)) {
            if (scene_alive(light)) UNITY_FN(0x62271D0u, SC_SET_FLOAT)(light, sunlight, NULL);
            light = 0;
        }
        if (cfg->world_sun && scene_alive(sun)) {
            if (!light) {
                sunlight = UNITY_FN(0x62253C0u, SC_GET_FLOAT)(sun, NULL);
                if (isfinite(sunlight) && sunlight >= 0 && sunlight < 100) light = sun;
            }
            if (light) UNITY_FN(0x62271D0u, SC_SET_FLOAT)(light, sunlight*cfg->world_sun_pct/100.0f, NULL);
        }
    }
    scene_atmosphere_frame(cfg);
    if (cfg->world_fog_off || fog_original) {
        typedef unsigned char (*GET_FOG)(void*);
        typedef void (*SET_FOG)(unsigned char, void*);
        if (!fog_original) fog_original = 1 + UNITY_FN(0x6210F60u, GET_FOG)(NULL);
        UNITY_FN(0x6211910u, SET_FOG)(cfg->world_fog_off ? 0 : fog_original - 1, NULL);
        if (!cfg->world_fog_off) fog_original = 0;
    }
    if (sky_on && scene_alive(camera)) {
        if (!sky_camera) {
            sky_flags = UNITY_FN(0x61DFD00u, SC_GET_INT)(camera, NULL);
            UNITY_FN(0x61DF900u, SC_GET_COLOR)(&sky_color, camera, NULL);
            sky_camera = camera;
        }
        const RR_Q4 clear = cfg->world_sky_color ? scene_color(cfg, BR_COLOR_SKY) : sky_color;
        UNITY_FN(0x61E2FD0u, SC_SET_COLOR)(camera, &clear, NULL);
        UNITY_FN(0x61E3320u, SC_SET_INT)(camera, 2, NULL);  /* CameraClearFlags.SolidColor */
    }
}

extern void rr_int_log(const char* fmt, ...);
#endif

/* Refresh only the displayed pose just before painting; keep the snapshot's
 * validated lens and leave the aim worker on its coherent snapshot. */
static int read_camera_from_local(RR_CAMERA* cam);   /* local-eye fallback, defined below */

int game_refresh_render_camera(RR_CAMERA* cam) {
    uint64_t model = g_cam_obj, world = g_world;
    uint8_t buf[0x50];
    if (!cam || !cam->valid) return 0;
    /* The local-eye fallback camera (model_source == 0) must refresh too:
     * read_camera_from_local builds it from the local player's transform
     * and look model, and without a paint-time refresh the overlay kept
     * projecting with the snapshot's camera while the mouse turned -
     * every marker slid across the screen with the view ("ESP moves
     * when I move the mouse"). */
    if (cam->model_source == 0) {
        RR_CAMERA next = *cam;
        /* Reuse the same construction as the snapshot path so the two
         * cameras stay interchangeable. */
        if (read_camera_from_local(&next)) { *cam = next; return 1; }
        return 0;
    }
    if (cam->model_source != model || !PL(model) || !PL(world) ||
        !rr_read(model + RR_OFF_CAM_POS, buf, sizeof(buf))) return 0;
    RR_CAMERA next = *cam;
    memcpy(&next.pos, buf, sizeof(RR_V3));
    memcpy(&next.rot, buf + (RR_OFF_CAM_ROT - RR_OFF_CAM_POS), sizeof(RR_Q4));
    memcpy(&next.fwd, buf + (RR_OFF_CAM_FWD - RR_OFF_CAM_POS), sizeof(RR_V3));
    memcpy(&next.right, buf + (RR_OFF_CAM_RIGHT - RR_OFF_CAM_POS), sizeof(RR_V3));
    memcpy(&next.up, buf + (RR_OFF_CAM_UP - RR_OFF_CAM_POS), sizeof(RR_V3));
    float fl = next.fwd.x*next.fwd.x + next.fwd.y*next.fwd.y + next.fwd.z*next.fwd.z;
    float rl = next.right.x*next.right.x + next.right.y*next.right.y + next.right.z*next.right.z;
    float ul = next.up.x*next.up.x + next.up.y*next.up.y + next.up.z*next.up.z;
    float fr = next.fwd.x*next.right.x + next.fwd.y*next.right.y + next.fwd.z*next.right.z;
    float fu = next.fwd.x*next.up.x + next.fwd.y*next.up.y + next.fwd.z*next.up.z;
    float ru = next.right.x*next.up.x + next.right.y*next.up.y + next.right.z*next.up.z;
    float dx = next.pos.x-cam->pos.x, dy = next.pos.y-cam->pos.y, dz = next.pos.z-cam->pos.z;
    /* The old 10 m-per-refresh jump clamp rejected legitimate fast motion
     * (a sprinting vehicle or a teleport-scale game event covers >10 m
     * between frames), and each rejection painted one more frame with a
     * stale camera while entities stayed fresh — markers smeared across the
     * screen during fast turns ("ESP moves when I move the mouse"). The
     * clamp now only guards against garbage reads (1 km/s equivalent), not
     * gameplay motion; a rejected read still keeps the last good camera. */
    if (!isfinite(next.pos.x) || !isfinite(next.pos.y) || !isfinite(next.pos.z) ||
        !isfinite(fl) || !isfinite(rl) || !isfinite(ul) ||
        fl < .81f || fl > 1.21f || rl < .81f || rl > 1.21f || ul < .81f || ul > 1.21f ||
        fabsf(fr) > .05f || fabsf(fu) > .05f || fabsf(ru) > .05f ||
        dx*dx + dy*dy + dz*dz > 1000000.0f ||
        model != g_cam_obj || world != g_world) return 0;
    *cam = next;
    return 1;
}

/* Init. */

/* VAD discovery. */
/* Rebuild the region list from the target process before discovery.
 * Committed regions can be freed or reused during a session, so saved ranges
 * are search hints rather than proof that an address remains readable.
 */


static int list_regions(RR_HEAP* out, int max, uint64_t min_bytes) {
    uint64_t a = 0x10000ULL, hi = 0x7FFFFFFFFFFFULL;
    int n = 0;
    while (a < hi && n < max) {
        RR_REGION r;
        if (!rr_query_region(a, &r)) {
            static LONG qf; if (InterlockedIncrement(&qf) <= 3)
                dlog("region query failed a=0x%llX", (unsigned long long)a);
            a += 0x10000; continue;
        }
        if (r.size == 0) {
            static LONG zs; if (InterlockedIncrement(&zs) <= 3)
                dlog("region size0 a=0x%llX state=%llX prot=%llX",
                     (unsigned long long)a, (unsigned long long)r.state,
                     (unsigned long long)r.protect);
            break;
        }
        if (r.state == 0x1000 && r.size >= min_bytes && (r.protect & 0xEE)) {
            out[n].base = r.base;
            out[n].size = r.size;
            n++;
        }
        uint64_t next = r.base + r.size;
        if (next <= a) break;
        if (r.state != 0x1000 && next - r.base > 0x100000ULL && n + 8 < max) {
            /* Huge reserved VAD (the il2cpp GC heap hides inside a ~66 TB
             * reservation: 0x1FA8... committed pages live under it). The
             * flat base+size walk jumps over the whole reservation and
             * never sees the committed children. Probe inside at a coarse
             * stride; a query that lands on a sub-region snaps to it and
             * the normal walk resumes from its end. */
            uint64_t step = 0x400000ULL;
            static LONG pv; if (InterlockedIncrement(&pv) <= 4)
                dlog("probe vad base=0x%llX span=0x%llX",
                     (unsigned long long)r.base, (unsigned long long)(next - r.base));
            for (uint64_t probe = r.base + step; probe < next && n + 4 < max; probe += step) {
                RR_REGION sub;
                if (!rr_query_region(probe, &sub) || sub.size == 0) continue;
                if (sub.state != 0x1000 || sub.size < min_bytes || !(sub.protect & 0xEE)
                    || sub.base <= a) continue;
                /* The region query reports base = the queried page, so a
                 * sub-region found by probing starts mid-region: everything
                 * below the first grid point inside it is invisible. Walk
                 * page-by-page downward while the pages stay committed with
                 * the same protection and record the full extent. */
                uint64_t b = probe, e = sub.base + sub.size;
                for (uint64_t p = probe; p - r.base > 0x1000ULL; p -= 0x1000ULL) {
                    RR_REGION up;
                    if (!rr_query_region(p - 0x1000ULL, &up)) break;
                    if (up.state != 0x1000 || up.base + up.size < b) break;
                    if ((up.protect & 0xFF) != (sub.protect & 0xFF)) break;
                    b = p - 0x1000ULL;
                    if (probe - b > 0x4000000ULL) break;
                }
                if (sub.size > 0x100000ULL) {
                    static LONG sv; if (InterlockedIncrement(&sv) <= 24)
                        dlog("probe add 0x%llX+0x%llX",
                             (unsigned long long)b, (unsigned long long)(e - b));
                }
                out[n].base = b;
                out[n].size = e - b;
                n++;
            }
        }
        a = next;
    }
    return n;
}


/* Keep the region list address-ordered so a rotating cursor stays meaningful
 * across re-enumeration; the VAD walk returns them in no stable order.
 */
static int region_cmp(const void* a, const void* b) {
    const RR_HEAP* x = (const RR_HEAP*)a;
    const RR_HEAP* y = (const RR_HEAP*)b;
    return x->base < y->base ? -1 : (x->base > y->base ? 1 : 0);
}

static void find_heap_regions(void) {
    /* Keep the world sweep cursor usable across re-enumeration: the region count
     * changes and an out-of-range cursor would restart at 0 every pass.
     */
    LONG cur = InterlockedCompareExchange(&g_world_cursor, 0, 0);
    g_nregions = list_regions(g_regions, RR_MAX_REGIONS, 1ULL << 12);
    if (g_nregions > 1) qsort(g_regions, (size_t)g_nregions, sizeof(g_regions[0]), region_cmp);
    if (g_nregions > 0) InterlockedExchange(&g_world_cursor, cur % g_nregions);
    { static LONG once; if (InterlockedIncrement(&once) <= 3)
        dlog("regions=%d", g_nregions); }
    g_nheap = 0;
    for (int k = 0; k < g_nregions && g_nheap < RR_MAX_HEAP; k++)
        g_heap[g_nheap++] = g_regions[k];
}

/* Parallel pattern scan inside one region (metadata strings). */
typedef struct {
    uint64_t lo, hi;
    const uint8_t* pat;
    int plen;
    volatile LONG found;
    uint64_t addr;
} PAT_CTX;

static DWORD WINAPI pat_thread(LPVOID p) {
    PAT_CTX* c = (PAT_CTX*)p;
    uint8_t buf[0x10000 + 128];
    unsigned chunks = 0;
    for (uint64_t a = c->lo; a < c->hi; a += 0x10000) {
        if (InterlockedCompareExchange(&c->found, 0, 0)) return 0;
        if ((++chunks & 63) == 0) Sleep(1);
        size_t n = (size_t)((c->hi - a) < 0x10000 ? (c->hi - a) : 0x10000);
        if (!rr_read(a, buf, n)) continue;
        for (size_t i = 0; i + (size_t)c->plen <= n; i++) {
            if (memcmp(buf + i, c->pat, (size_t)c->plen) != 0) continue;
            c->addr = a + i;
            InterlockedExchange(&c->found, 1);
            return 0;
        }
    }
    return 0;
}

static uint64_t scan_pattern(uint64_t base, uint64_t size, const uint8_t* pat, int plen) {
    if (size < (uint64_t)plen) return 0;
    PAT_CTX c[SCAN_THREADS];
    HANDLE th[SCAN_THREADS];
    uint64_t span = size / SCAN_THREADS;
    if (span < 0x10000) span = 0x10000;
    for (int i = 0; i < SCAN_THREADS; i++) {
        c[i].lo = base + span * (uint64_t)i;
        c[i].hi = (i == SCAN_THREADS - 1) ? base + size : base + span * (uint64_t)(i + 1);
        c[i].pat = pat;
        c[i].plen = plen;
        c[i].found = 0;
        c[i].addr = 0;
        th[i] = rr_thread_start(pat_thread, &c[i]);
    }
    /* A job that never started runs here; these contexts live on this stack
     * frame and a NULL handle in the wait set makes the wait fail instantly. */
    for (int i = 0; i < SCAN_THREADS; i++)
        if (!th[i]) pat_thread(&c[i]);
    for (int i = 0; i < SCAN_THREADS; i++)
        if (th[i] && WaitForSingleObject(th[i], INFINITE) != WAIT_OBJECT_0) pat_thread(&c[i]);
    uint64_t hit = 0;
    for (int i = 0; i < SCAN_THREADS; i++) {
        if (th[i]) CloseHandle(th[i]);
        if (c[i].found) hit = c[i].addr;
    }
    return hit;
}

/* Resolve an Il2CppClass without any cached address: scan the committed
 * regions for the class name string, then look for the class struct that
 * points at it. */
/* Class resolution. */
/* Resolve a class in three stages: collect name strings, collect candidate
 * class structures that reference them, then seek a plausible live instance.
 * These checks reduce false matches in metadata that repeats the same name.
 */

#define MAX_HITS 64
#define MAX_CANDS 16

static uint64_t g_hits[MAX_HITS];
static volatile LONG g_nhits;
static uint64_t g_cands[MAX_CANDS];
static int g_ncands;

typedef struct {
    const RR_HEAP* regions;
    int count;
    int start, stride;
    const uint8_t* pat;
    int plen;
} HIT_JOB;

/* One job per worker over a strided slice of the region list. Spawning and
 * waiting on SCAN_THREADS jobs for every region turned a class lookup into
 * tens of thousands of thread-pool round trips (70 s on a loaded session). */
static void scan_chunk_partial(const uint8_t* buf, size_t n, HIT_JOB* j, uint64_t a) {
    for (size_t i = 0; i + (size_t)j->plen <= n; i++) {
        if (memcmp(buf + i, j->pat, (size_t)j->plen) != 0) continue;
        LONG k = InterlockedIncrement(&g_nhits) - 1;
        if (k < MAX_HITS) g_hits[k] = a + i;
    }
}
static DWORD WINAPI hit_job_thread(LPVOID p) {
    HIT_JOB* j = (HIT_JOB*)p;
    uint8_t buf[0x10000 + 128];
    unsigned chunks = 0;
    for (int r = j->start; r < j->count; r += j->stride) {
        if (InterlockedCompareExchange(&g_nhits, 0, 0) >= MAX_HITS) return 0;
        const RR_HEAP* reg = &j->regions[r];
        if (reg->size < (1ULL << 20)) continue;
        for (uint64_t a = reg->base; a < reg->base + reg->size; a += 0x10000) {
            size_t n = (size_t)((reg->base + reg->size - a) < 0x10000
                                    ? (reg->base + reg->size - a) : 0x10000);
            if ((++chunks & 63) == 0) Sleep(1);
            if (!rr_read(a, buf, n)) {
                /* A 64K read over a MAPPED region returns PARTIAL_COPY when
                 * any single page is out (paged-out section page); the whole
                 * chunk is then rejected. Retry page-by-page and keep the
                 * readable pages; matching across a dead page would miss the
                 * name, so also stop runs at page boundaries. */
                int any = 0;
                for (uint64_t q = a; q < a + n; q += 0x1000) {
                    size_t m = (size_t)((a + n - q) < 0x1000 ? (a + n - q) : 0x1000);
                    size_t off = (size_t)(q - a);
                    if (rr_read(q, buf + off, m)) { any = 1; continue; }
                    if (off > 0) scan_chunk_partial(buf, off, j, a);
                    memset(buf + off, 0, m);
                }
                if (!any) continue;
                scan_chunk_partial(buf, n, j, a);
                continue;
            }
            for (size_t i = 0; i + (size_t)j->plen <= n; i++) {
                if (memcmp(buf + i, j->pat, (size_t)j->plen) != 0) continue;
                LONG k = InterlockedIncrement(&g_nhits) - 1;
                if (k < MAX_HITS) g_hits[k] = a + i;
            }
            if (InterlockedCompareExchange(&g_nhits, 0, 0) >= MAX_HITS) return 0;
        }
    }
    return 0;
}

static volatile LONG64 g_hit_hint_lo, g_hit_hint_hi;
int g_hit_slice_count;
static volatile LONG   g_hit_hint_strikes, g_hit_stop, g_hit_cursor;

/* Drop the scan hint and the accumulated hits, so the next pass starts from a
 * clean state instead of re-testing the same cluster. */
static void collect_hits_reset(void) {
    InterlockedExchange64(&g_hit_hint_lo, 0);
    InterlockedExchange64(&g_hit_hint_hi, 0);
    InterlockedExchange(&g_hit_hint_strikes, 0);
    InterlockedExchange(&g_hit_stop, 0);
    InterlockedExchange(&g_nhits, 0);
    g_ncands = 0;
}

static void collect_hits_clear_hint(void) {
    InterlockedExchange64(&g_hit_hint_lo, 0);
    InterlockedExchange64(&g_hit_hint_hi, 0);
}

static void collect_hits(const char* name) {
    uint8_t pat[96];
    size_t len = strlen(name);
    if (len >= sizeof(pat)) return;
    memcpy(pat, name, len);
    g_nhits = 0;
    HIT_JOB jobs[SCAN_THREADS];
    HANDLE th[SCAN_THREADS];
    for (int i = 0; i < SCAN_THREADS; i++) {
        jobs[i].regions = g_regions;
        jobs[i].count = g_nregions;
        jobs[i].start = i;
        jobs[i].stride = SCAN_THREADS;
        jobs[i].pat = pat;
        jobs[i].plen = (int)len;
        th[i] = rr_thread_start(hit_job_thread, &jobs[i]);
    }
    WaitForMultipleObjects(SCAN_THREADS, th, TRUE, INFINITE);
    for (int i = 0; i < SCAN_THREADS; i++) CloseHandle(th[i]);
}

static int is_hit(uint64_t v) {
    LONG n = g_nhits < MAX_HITS ? g_nhits : MAX_HITS;
    for (LONG i = 0; i < n; i++) if (g_hits[i] == v) return 1;
    return 0;
}

static void add_cand(uint64_t k) {
    for (int i = 0; i < g_ncands; i++) if (g_cands[i] == k) return;
    if (g_ncands < MAX_CANDS) g_cands[g_ncands++] = k;
}

/* One pass over the committed regions: any qword matching a name occurrence is
 * a potential Il2CppClass.name pointer. */
static void collect_candidates(const char* name) {
    g_ncands = 0;
    static uint8_t buf[0x10000];
    for (int r = 0; r < g_nregions && g_ncands < MAX_CANDS; r++) {
        uint64_t lo = g_regions[r].base, hi = lo + g_regions[r].size;
        if (g_regions[r].size < 0x1000) continue;
        for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
            size_t sz = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
            if (!rr_read_soft(a, buf, sz)) continue;
            for (size_t i = 0; i + 8 <= sz; i += 8) {
                uint64_t v;
                memcpy(&v, buf + i, 8);
                if (!is_hit(v)) continue;
                uint64_t k = a + i - 0x10;
                if (class_named(k, name)) add_cand(k);
            }
        }
    }
}

/* Page-granular fallback read: a 64K chunk over a region with any dead page
 * is rejected wholesale by the driver (PARTIAL_COPY), so scan paths that
 * need the bulk of the data retry page by page and zero-fill the holes. */
static int rr_read_soft(uint64_t addr, void* out, size_t n) {
    if (n == 0) return 0;
    if (rr_read(addr, out, n)) return 1;
    uint8_t* dst = (uint8_t*)out;
    int any = 0;
    for (size_t off = 0; off < n; off += 0x1000) {
        size_t m = (n - off) < 0x1000 ? (n - off) : 0x1000;
        if (rr_read(addr + off, dst + off, m)) { any = 1; continue; }
        memset(dst + off, 0, m);
    }
    return any;
}

/* Accept candidates with a matching class word, a readable transform
 * pointer and finite coordinates. These are plausibility checks.
 */
static int probe_class(uint64_t klass) {
    static uint8_t buf[0x10000];
    for (int r = 0; r < g_nregions; r++) {
        uint64_t lo = g_regions[r].base, hi = lo + g_regions[r].size;
        if (g_regions[r].size < 0x1000) continue;
        for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
            size_t sz = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
            if (!rr_read(a, buf, sz)) continue;
            for (size_t i = 0; i + 8 <= sz; i += 8) {
                uint64_t v;
                memcpy(&v, buf + i, 8);
                if (v != klass) continue;
                uint64_t obj = a + i;
                uint64_t tr = rr_u64(obj + RR_OFF_CHAR_TRANSFORM);
                if (!PL(tr)) continue;
                float f[6];
                if (!rr_read(tr + RR_OFF_CTM_X, f, sizeof(f))) continue;
                if (!isfinite(f[0]) || !isfinite(f[1]) || !isfinite(f[2])) continue;
                if (fabsf(f[0]) > 500000.0f || fabsf(f[1]) > 500000.0f || fabsf(f[2]) > 500000.0f) continue;
                return 1;
            }
        }
    }
    return 0;
}

/* Camera classes cannot be validated with the character probe: their fields are
 * floats, not a transform pointer. Probe with camera_validate instead. */
static int probe_camera_class(uint64_t klass) {
    static uint8_t buf[0x10000];
    for (int r = 0; r < g_nregions; r++) {
        uint64_t lo = g_regions[r].base, hi = lo + g_regions[r].size;
        if (g_regions[r].size < 0x1000) continue;
        for (uint64_t a = lo; a < hi; a += sizeof(buf)) {
            size_t sz = (size_t)((hi - a) < sizeof(buf) ? (hi - a) : sizeof(buf));
            if (!rr_read(a, buf, sz)) continue;
            for (size_t i = 0; i + 8 <= sz; i += 8) {
                uint64_t v;
                memcpy(&v, buf + i, 8);
                if (v != klass) continue;
                if (camera_validate(a + i)) return 1;
            }
        }
    }
    return 0;
}

static uint64_t resolve_class_api(const char* name);

static uint64_t resolve_camera_class(const char* name) {
    uint64_t api = resolve_class_api(name);
    if (api) return api;
    collect_hits(name);
    if (!g_nhits) return 0;
    collect_candidates(name);
    for (int i = 0; i < g_ncands; i++)
        if (probe_camera_class(g_cands[i])) return g_cands[i];
    return 0;
}

/* Class lookup through GameAssembly's own exported API. The name scan below
 * walks every committed region for the class-name string and then every region
 * again for a pointer to it; on a loaded client that is tens of seconds per
 * call, which is why a fresh injection sat on "BattleCharacterModel class not
 * found" for minutes. The domain/assembly/image calls return the same
 * Il2CppClass* in microseconds. */
typedef void*        (*RR_DOMAIN_GET)(void);
typedef const void* const* (*RR_DOMAIN_GET_ASM)(void*, size_t*);
typedef const void*  (*RR_ASM_IMAGE)(const void*);
typedef size_t       (*RR_IMAGE_CLASS_COUNT)(const void*);
typedef const void*  (*RR_IMAGE_CLASS)(const void*, size_t);
typedef const void*  (*RR_CLASS_FROM_NAME)(const void*, const char*, const char*);

static uint64_t resolve_class_api(const char* name) {
    HMODULE ga = GetModuleHandleA("GameAssembly.dll");
    if (!ga) return 0;
    RR_DOMAIN_GET domain_get = (RR_DOMAIN_GET)(void*)GetProcAddress(ga, "il2cpp_domain_get");
    RR_DOMAIN_GET_ASM get_asms = (RR_DOMAIN_GET_ASM)(void*)GetProcAddress(ga, "il2cpp_domain_get_assemblies");
    RR_ASM_IMAGE asm_image = (RR_ASM_IMAGE)(void*)GetProcAddress(ga, "il2cpp_assembly_get_image");
    RR_IMAGE_CLASS_COUNT img_count = (RR_IMAGE_CLASS_COUNT)(void*)GetProcAddress(ga, "il2cpp_image_get_class_count");
    RR_IMAGE_CLASS img_class = (RR_IMAGE_CLASS)(void*)GetProcAddress(ga, "il2cpp_image_get_class");
    RR_CLASS_FROM_NAME from_name = (RR_CLASS_FROM_NAME)(void*)GetProcAddress(ga, "il2cpp_class_from_name");
    if (!domain_get || !get_asms || !asm_image || (!img_class && !from_name)) return 0;
    void* domain = domain_get();
    if (!domain) return 0;
    size_t count = 0;
    const void* const* asms = get_asms(domain, &count);
    if (!asms || count < 1 || count > 4096) return 0;
    /* Image traversal allocates on first touch; the GC has to know this thread. */
    cursor_attach_thread(ga);
    uint64_t found = 0;
    __try {
        for (size_t a = 0; a < count && !found; ++a) {
            if (!asms[a]) continue;
            const void* image = asm_image(asms[a]);
            if (!image) continue;
            if (img_count && img_class) {
                const size_t classes = img_count(image);
                if (classes > 200000) continue;
                for (size_t c = 0; c < classes; ++c) {
                    const uint64_t k = (uint64_t)(uintptr_t)img_class(image, c);
                    if (class_named(k, name)) { found = k; break; }
                }
            }
            /* Older runtimes export class_from_name but not the image table. */
            if (!found && from_name) {
                static const char* const spaces[] = {
                    "", "Models.Models.BattleCharacter", "Models.Models.Battle",
                    "Models.Models", "Game", "Roblox"
                };
                for (size_t n = 0; n < sizeof spaces / sizeof spaces[0] && !found; ++n) {
                    const uint64_t k = (uint64_t)(uintptr_t)from_name(image, spaces[n], name);
                    if (class_named(k, name)) found = k;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { found = 0; }
    return found;
}

static uint64_t resolve_class(const char* name) {
    uint64_t api = resolve_class_api(name);
    if (api) {
        snprintf(g_dbg, sizeof(g_dbg), "api=%llX", (unsigned long long)api);
        return api;
    }
    collect_hits(name);
    snprintf(g_dbg, sizeof(g_dbg), "hits=%ld", (long)(g_nhits < MAX_HITS ? g_nhits : MAX_HITS));
    if (!g_nhits) return 0;
    collect_candidates(name);
    snprintf(g_dbg, sizeof(g_dbg), "hits=%ld cands=%d",
             (long)(g_nhits < MAX_HITS ? g_nhits : MAX_HITS), g_ncands);
    for (int i = 0; i < g_ncands; i++) {
        if (probe_class(g_cands[i])) {
            snprintf(g_dbg, sizeof(g_dbg), "hits=%ld cands=%d accepted=%llX",
                     (long)(g_nhits < MAX_HITS ? g_nhits : MAX_HITS), g_ncands,
                     (unsigned long long)g_cands[i]);
            return g_cands[i];
        }
    }
    return 0;
}

/* Transform pool. */
typedef struct {
    const ENT_CACHE* src;
    const uint16_t*  idx;
    int              count;
    int              need;
    float           (*dst)[6];
    uint8_t*         ok;
    volatile LONG    next;
    volatile LONG    done;
    volatile LONG    run;
} XF_JOB;

static XF_JOB   g_xf;
static HANDLE   g_xf_sem;
static HANDLE   g_xf_done;
static int      g_xf_started;

static DWORD WINAPI xf_thread(LPVOID p) {
    (void)p;
    for (;;) {
        WaitForSingleObject(g_xf_sem, INFINITE);
        if (!InterlockedCompareExchange(&g_xf.run, 0, 0)) return 0;
        for (;;) {
            LONG k = InterlockedIncrement(&g_xf.next) - 1;
            if (k >= g_xf.count) break;
            int i = g_xf.idx ? g_xf.idx[k] : (int)k;
            if (i >= RR_MAX_PLAYERS) continue;
            g_xf.ok[i] = rr_read(g_xf.src[i].tr + RR_OFF_CTM_X, g_xf.dst[i], TR_READ_LEN) ? 1 : 0;
        }
        if (InterlockedIncrement(&g_xf.done) == g_xf.need) SetEvent(g_xf_done);
    }
    return 0;
}

static void xf_pool_init(void) {
    if (g_xf_started) return;
    g_xf_sem = CreateSemaphore(NULL, 0, XF_THREADS * 4, NULL);
    g_xf_done = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!g_xf_sem || !g_xf_done) return;
    for (int i = 0; i < XF_THREADS; i++)
        rr_thread_start(xf_thread, NULL);
    g_xf_started = 1;
}

static int xf_read_idx(const ENT_CACHE* src, const uint16_t* idx, int count,
                       float (*dst)[6], uint8_t* ok) {
    if (count <= 0) return 0;

    /* Prefer the batch IOCTL when supported. Retry it periodically after a
     * failure so a transient transport error does not permanently select the
     * thread-pool fallback.
     */
    static unsigned batch_retries;
    if (g_batch_state < 0 && (++batch_retries % 128u) == 0u) g_batch_state = 0;
    if (g_batch_state >= 0 && count <= BATCH_MAX) {
        static RR_RD_REQ reqs[BATCH_MAX];
        for (int k = 0; k < count; k++) {
            int i = idx[k];
            reqs[k].addr = src[i].tr + RR_OFF_CTM_X;
            reqs[k].size = TR_READ_LEN;
            reqs[k].dst = dst[i];
        }
        int r = rr_read_batch(reqs, count);
        if (r == -1) {
            g_batch_state = -1;
        } else {
            int good = 0;
            for (int k = 0; k < count; k++) {
                int i = idx[k];
                const float* f = dst[i];
                ok[i] = (f[0] != 0.0f || f[1] != 0.0f || f[2] != 0.0f ||
                         f[3] != 0.0f || f[4] != 0.0f || f[5] != 0.0f) ? 1 : 0;
                good += ok[i];
            }
            return good;
        }
    }

    if (!g_xf_started || count <= 3) {
        for (int k = 0; k < count; k++) {
            int i = idx[k];
            ok[i] = rr_read(src[i].tr + RR_OFF_CTM_X, dst[i], TR_READ_LEN) ? 1 : 0;
        }
        return count;
    }

    g_xf.src = src;
    g_xf.idx = idx;
    g_xf.count = count;
    g_xf.dst = dst;
    g_xf.ok = ok;
    g_xf.next = 0;
    g_xf.done = 0;
    int workers = count < XF_THREADS ? count : XF_THREADS;
    g_xf.need = workers;
    InterlockedExchange(&g_xf.run, 1);
    ReleaseSemaphore(g_xf_sem, workers, NULL);
    WaitForSingleObject(g_xf_done, 50);
    return count;
}

static int xf_read(const ENT_CACHE* src, int n, float (*dst)[6], uint8_t* ok) {
    static uint16_t all[RR_MAX_PLAYERS];
    int c = n < RR_MAX_PLAYERS ? n : RR_MAX_PLAYERS;
    for (int i = 0; i < c; i++) all[i] = (uint16_t)i;
    return xf_read_idx(src, all, c, dst, ok);
}

/* Skeleton. */
typedef struct { uint64_t cfg; int count, stride, loff, length, group[4]; int ok; } SKELCFG;
static SKELCFG g_skelcfg;

static int skel_config(uint64_t cfg) {
    if (g_skelcfg.ok && g_skelcfg.cfg == cfg) return 1;
    memset(&g_skelcfg, 0, sizeof(g_skelcfg));
    int count = rr_i32(cfg + 0x10);
    int stride = rr_i32(cfg + 0x14);
    int loff = rr_i32(cfg + 0x18);
    int length = rr_i32(cfg + 0x20);
    int group[4] = { rr_i32(cfg + 0x48), rr_i32(cfg + 0x44), rr_i32(cfg + 0x40), rr_i32(cfg + 0x3C) };
    if (count < 2 || count > RR_MAX_BONES || stride < 9 || stride > 16 || loff < 0 || loff + 3 >= stride || length < 0 || length >= stride) return 0;
    for (int i = 0; i < 4; ++i) if (group[i] < 0 || group[i] >= count) return 0;
    g_skelcfg.cfg = cfg;
    g_skelcfg.count = count;
    g_skelcfg.stride = stride;
    g_skelcfg.loff = loff;
    g_skelcfg.length = length;
    memcpy(g_skelcfg.group, group, sizeof(group));
    g_skelcfg.ok = 1;
    return 1;
}

static int build_bones(uint64_t skel, float yaw, float px, float py, float pz,
                       float out[RR_MAX_BONES][3]) {
    if (!PL(skel)) return 0;
    uint64_t cfg = rr_u64(skel + 0x10);
    uint64_t arr = rr_u64(skel + 0x18);
    if (!PL(cfg) || !PL(arr)) return 0;
    if (!skel_config(cfg)) return 0;
    int count = g_skelcfg.count, stride = g_skelcfg.stride, loff = g_skelcfg.loff;

    float bd[RR_MAX_BONES * 16];
    int need = count * stride;
    int32_t array_length = 0;
    if (!rr_read(arr + 0x18, &array_length, sizeof array_length) || array_length < need) return 0;
    if (!rr_read(arr + 0x20, bd, (size_t)need * 4)) return 0;

    float q[4] = { 0, 0, 0, 1 };
    float p[3] = { 0, 0, 0 };
    float s = sinf(yaw), c = cosf(yaw);
    for (int i = 0; i < count; i++) {
        const float* b = bd + (size_t)i * (size_t)stride;
        float lx = b[loff+0], ly = b[loff+1], lz = b[loff+2], lw = b[loff+3];
        float len = b[g_skelcfg.length];
        float qlen = lx*lx + ly*ly + lz*lz + lw*lw;
        if (!isfinite(qlen) || qlen < 0.25f || qlen > 2.25f || !isfinite(len) || len < 0 || len > 3.0f) return 0;
        float ax=q[0], ay=q[1], az=q[2], aw=q[3];
        q[0] = aw*lx + ax*lw + ay*lz - az*ly;
        q[1] = aw*ly - ax*lz + ay*lw + az*lx;
        q[2] = aw*lz + ax*ly - ay*lx + az*lw;
        q[3] = aw*lw - ax*lx - ay*ly - az*lz;

        float vx = 0, vy = 0, vz = len;
        float cx = q[1]*vz - q[2]*vy;
        float cy = q[2]*vx - q[0]*vz;
        float cz = q[0]*vy - q[1]*vx;
        float dx = vx + 2*(q[3]*cx + q[1]*cz - q[2]*cy);
        float dy = vy + 2*(q[3]*cy + q[2]*cx - q[0]*cz);
        float dz = vz + 2*(q[3]*cz + q[0]*cy - q[1]*cx);
        if (i > 0) { p[0] += dx; p[1] += dy; p[2] += dz; }

        float wx = p[0], wy = p[2], wz = p[1];
        out[i][0] = px + wx * c + wz * s;
        out[i][1] = py + wy;
        out[i][2] = pz - wx * s + wz * c;
        if (!isfinite(out[i][0]) || !isfinite(out[i][1]) || !isfinite(out[i][2]) ||
            fabsf(out[i][0] - px) > 4 || fabsf(out[i][1] - py) > 4 || fabsf(out[i][2] - pz) > 4) return 0;
    }
    return count;
}

/* Unity 6 native TransformAccess: a 48-byte local TRS array and a parent
 * index array. Both are read in two bounded snapshots per character. */
static int mesh_point(const MESH_TRS* trs, const int* parents, int count, int index, RR_V3* out) {
    if (index < 0 || index >= count) return 0;
    RR_V3 v = { trs[index].p[0], trs[index].p[1], trs[index].p[2] };
    int parent = parents[index], steps = 0;
    while (parent >= 0 && parent < count && steps++ < 128) {
        const MESH_TRS* m = &trs[parent];
        float x=v.x*m->s[0], y=v.y*m->s[1], z=v.z*m->s[2];
        float qx=m->q[0], qy=m->q[1], qz=m->q[2], qw=m->q[3];
        float tx=2*(qy*z-qz*y), ty=2*(qz*x-qx*z), tz=2*(qx*y-qy*x);
        v.x=m->p[0]+x+qw*tx+(qy*tz-qz*ty);
        v.y=m->p[1]+y+qw*ty+(qz*tx-qx*tz);
        v.z=m->p[2]+z+qw*tz+(qx*ty-qy*tx);
        parent = parents[parent];
    }
    if (parent != -1 || !isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z)) return 0;
    *out = v; return 1;
}

#ifdef RR_INTERNAL
static int render_anchor_point(uint64_t native, uint64_t hierarchy, RR_V3* point) {
    if (!PL(native) || !PL(hierarchy) || rr_u64(native + 0x28) != hierarchy) return 0;
    const int slots = rr_i32(hierarchy + 0x10);
    int index = rr_i32(native + 0x30);
    const uint64_t transforms = rr_u64(hierarchy + 0x18);
    const uint64_t parents = rr_u64(hierarchy + 0x20);
    const uint64_t pointers = rr_u64(hierarchy + 0x30);
    if (slots < 1 || slots > 2048 || index < 0 || index >= slots ||
        !PL(transforms) || !PL(parents) || !PL(pointers) ||
        rr_u64(pointers + (uint64_t)index*8) != native) return 0;
    MESH_TRS chain[48];
    int links[_countof(chain)], count = 0;
    while (index >= 0 && index < slots && count < _countof(chain)) {
        if (!rr_read(transforms + (uint64_t)index*sizeof(chain[0]), &chain[count], sizeof(chain[0])))
            return 0;
        index = rr_i32(parents + (uint64_t)index*4);
        links[count] = count+1;
        ++count;
    }
    if (index != -1 || !count) return 0;
    links[count-1] = -1;
    return mesh_point(chain, links, count, 0, point);
}

void game_refresh_render_players(RR_PLAYER* players, int count, const RR_CAMERA* cam) {
    if (!cam->valid) return;
    const BR_Config* cfg = br_get();
    if (!cfg->enabled && !cfg->aa_on) return;
    for (int i=0; i<count; ++i) {
        RR_PLAYER* p = &players[i];
        if (!p->valid || !p->full_rig || p->nbones != RR_CHAM_BONES || p->hidden_in_object ||
            (p->local && !cfg->show_self && !br_local_esp_enabled(cfg)) ||
            (!p->local && cfg->max_distance && p->dist > cfg->max_distance/100.0f)) continue;
        RR_V3 anchor;
        if (!render_anchor_point(p->render_anchor, p->render_hierarchy, &anchor)) continue;
        const float* pelvis = p->bone[RR_RIG_M_SPINE_1_JNT];
        const float dx = anchor.x-pelvis[0], dy = anchor.y-pelvis[1], dz = anchor.z-pelvis[2];
        const float delta = dx*dx+dy*dy+dz*dz;
        if (!(delta < 1.0f && delta > .0001f)) continue;
        p->pos.x+=dx; p->pos.y+=dy; p->pos.z+=dz;
        p->head.x+=dx; p->head.y+=dy; p->head.z+=dz;
        for (int j=0; j<p->nbones; ++j) {
            p->bone[j][0]+=dx; p->bone[j][1]+=dy; p->bone[j][2]+=dz;
            if (p->cham_valid) {
                p->cham_skin[j][3]+=dx; p->cham_skin[j][7]+=dy; p->cham_skin[j][11]+=dz;
            }
        }
    }
}
#endif

static int read_mesh_array(uint64_t address, void* dst, size_t size) {
    for (size_t off=0;off<size;) {
        size_t part=size-off; if (part>0x10000) part=0x10000;
        if (!rr_read(address+off,(uint8_t*)dst+off,part)) return 0;
        off+=part;
    }
    return 1;
}

static void diag_native_names(FILE* f, uint64_t native) {
    for (unsigned off=0;off<0x100;off+=8) {
        uint64_t p=rr_u64(native+off); char name[128];
        if (!PL(p)) continue;
        if (ascii_at(rr_u64(p+0x50),name,sizeof(name)))
            fprintf(f,"  offset=%X possible_gameobject_name=%s\n",off,name);
        if (ascii_at(p,name,sizeof(name)) && (strstr(name,"jnt") || strstr(name,"arm")))
            fprintf(f,"  offset=%X possible_name=%s\n",off,name);
    }
}

static void diag_validate_bone_names(const int* map, const uint64_t* slots) {
    if (!g_pose_diag_enabled) return;
    for (int b=0;b<RR_CHAM_BONES;++b) {
        if(map[b]<0)continue;
        uint64_t native=slots[map[b]], object=PL(native)?rr_u64(native+0x20):0;
        char name[128];
        if (!PL(object) || !ascii_at(rr_u64(object+0x50),name,sizeof(name))) continue;
        ++g_pose_diag.named_joints;
        if (strcmp(name,rr_cham_bones[b].name)) {
            ++g_pose_diag.mismatched_joints; ++g_pose_diag.mismatch_by_bone[b];
            FILE* f=fopen("rig-name-mismatches.log","a");
            if (f) { fprintf(f,"b0ne=%d expected=%s actual=%s\n",b,rr_cham_bones[b].name,name); fclose(f); }
        }
    }
}

/* Bound the hot-path reads to the mapped joints and their ancestors. */
static void cache_mesh_span(ENT_CACHE* e, const int* parents, int count) {
    int first = count, last = -1;
    for (int i = 0; i < 5 + RR_CHAM_BONES; ++i) {
        int index = i < 5 ? e->mesh_idx[i] : e->cham_idx[i - 5];
        int depth = 0;
        while (index >= 0 && index < count && depth++ < 128) {
            if (index < first) first = index;
            if (index > last) last = index;
            index = parents[index];
        }
        if (index != -1) return;
    }
    e->mesh_first = first;
    e->mesh_span = last - first + 1;
}

/* Bind the complete renderer palette by exact native joint names within the
 * anchored spine subtree. Facial joints and attachment placeholders cannot
 * safely be disambiguated from similar rest translations alone. */
static int native_joint_belongs(uint64_t native, uint64_t hierarchy, int index) {
    uint8_t fields[12]; uint64_t owner; int slot;
    if (!PL(native) || !rr_read(native+0x28,fields,sizeof(fields))) return 0;
    memcpy(&owner,fields,8); memcpy(&slot,fields+8,4);
    return owner==hierarchy && slot==index;
}

/* One-shot record of why a palette failed, written next to the internal log so
 * a session that maps nothing leaves evidence instead of silence. */
static void log_rig_mapping_failure(const ENT_CACHE* e, const int* map,
                                    const uint64_t* slots, int count, int root) {
    static uint64_t recorded;
    uint64_t key = PL(e->mesh_native[0]) ? e->mesh_native[0] : e->mesh_h;
    if (!key || recorded == key) return;
    recorded = key;
    char path[MAX_PATH] = {0};
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", path, (DWORD)sizeof(path));
    if (n > 0 && n + 32 < sizeof(path)) strcat_s(path, sizeof(path), "\\Microsoft\\DeviceSync\\logs\\rig-mapping.log");
    FILE* f = path[0] ? fopen(path, "a") : NULL;
    if (!f) f = fopen("rig-mapping.log", "a");
    if (!f) return;
    fprintf(f, "rig %016llX root=%d joints=%d\n", (unsigned long long)key, root, count);
    /* Dump the transform chain the rig locator walks. When mapping fails this
     * is the only way to tell whether the transform wrapper, the native
     * hierarchy header or the slot array moved. */
    {
        uint64_t tr = e->tr;
        uint64_t native = PL(tr) ? rr_u64(tr + 0x10) : 0;
        uint64_t h = PL(native) ? rr_u64(native + 0x28) : 0;
        int idx = PL(native) ? rr_i32(native + 0x30) : -1;
        int cap = PL(h) ? rr_i32(h + 0x10) : 0;
        uint64_t ptrs = PL(h) ? rr_u64(h + 0x30) : 0;
        fprintf(f, "  chain tr=0x%llX native=0x%llX h=0x%llX idx=%d cap=%d ptrs=0x%llX belongs=%d\n",
                (unsigned long long)tr, (unsigned long long)native, (unsigned long long)h, idx,
                cap, (unsigned long long)ptrs,
                (PL(native) && idx >= 0) ? (int)native_joint_belongs(native, h, idx) : -1);
        if (PL(tr)) {
            uint8_t t[0x40];
            if (rr_read(tr, t, sizeof(t))) {
                fprintf(f, "  tr:");
                for (int i = 0; i + 8 <= (int)sizeof(t); i += 8) {
                    uint64_t v; memcpy(&v, t + i, 8);
                    fprintf(f, " %02X=%.8llX", i, (unsigned long long)(v & 0xFFFFFFFFu));
                }
                fprintf(f, "\n");
            }
        }
        for (int k = 0; k < 4 && PL(ptrs) && k < cap; ++k) {
            uint64_t slot = rr_u64(ptrs + (uint64_t)k * 8);
            uint64_t obj = PL(slot) ? rr_u64(slot + 0x20) : 0;
            char nm[64] = {0};
            if (PL(obj)) ascii_at(rr_u64(obj + 0x50), nm, sizeof(nm));
            fprintf(f, "  slot[%d]=0x%llX obj=0x%llX name=%s\n", k,
                    (unsigned long long)slot, (unsigned long long)obj, nm);
        }
    }
    for (int b = 0; b < RR_CHAM_BONES; ++b)
        if (map[b] < 0)
            fprintf(f, "  missing %2d %s required=%d\n", b, rr_cham_bones[b].name,
                    rr_rig_required_joint(b));
    int shown = 0;
    for (int i = 0; i < count && shown < 32; ++i) {
        uint64_t object = PL(slots[i]) ? rr_u64(slots[i] + 0x20) : 0;
        char name[64];
        if (PL(object) && ascii_at(rr_u64(object + 0x50), name, sizeof(name))) {
            fprintf(f, "  seen[%d] %s\n", i, name);
            ++shown;
        }
    }
    diag_native_names(f, e->mesh_native[0]);
    fclose(f);
}

static void cache_cham_rig(ENT_CACHE* e, const ENT_CACHE* previous) {
    uint64_t h=e->mesh_h, matrices=rr_u64(h+0x18), parent_addr=rr_u64(h+0x20), pointer_addr=rr_u64(h+0x30);
    int count=rr_i32(h+0x10);
    if (count<1 || count>2048 || !PL(matrices) || !PL(parent_addr) || !PL(pointer_addr)) return;
    int parents[2048], map[RR_CHAM_BONES]; uint64_t slots[2048];
    if (!read_mesh_array(pointer_addr,slots,(size_t)count*sizeof(slots[0])) ||
        !read_mesh_array(parent_addr,parents,(size_t)count*sizeof(parents[0]))) return;
    /* The spine root is the view's own joint, not a guessed parent index: an
     * intermediate helper between spine_1 and spine_2 used to break the whole
     * palette on the direct-parent check. Scan the anchored subtree above it.
     * A rig found from the movement transform has no spine index, so its own
     * root slot stands in as the subtree origin. */
    int spine=e->mesh_idx[4];
    if (spine<0 || spine>=count) spine=e->mesh_idx[0];
    if (spine<0 || spine>=count) { ++g_cham_fail; return; }
    /* Candidate subtree origins, tightest first. A rig found from the movement
     * transform treats its own slot as the character root, but that component
     * may point above the armature, and one hierarchy can hold several
     * characters. The scan therefore starts at the closest slot and widens one
     * ancestor at a time until a palette validates; the anchored path keeps
     * its single walk to the top, which is what the spine anchor implies. */
    int roots[10], root_count=0;
    for (int r=spine; root_count<10; ) {
        roots[root_count++]=r;
        if (!e->mesh_root) {
            for (int depth=0;depth<128;++depth) {
                int parent=parents[r];
                if (parent<0 || parent>=count || parent==r) break;
                r=parent;
            }
        }
        if (!e->mesh_root) break;
        int parent=parents[r];
        if (parent<0 || parent>=count || parent==r) break;
        r=parent;
    }
    if (previous && previous->cham_ready && previous->mesh_native[0]==e->mesh_native[0]) {
        int valid=1;
        for (int b=0;b<RR_CHAM_BONES;++b) {
            int idx=previous->cham_idx[b];
            if(idx<0) { if(rr_rig_required_joint(b)) valid=0; continue; }
            if (idx>=count || !PL(previous->cham_native[b]) || slots[idx]!=previous->cham_native[b] ||
                !native_joint_belongs(slots[idx],h,idx)) { valid=0; break; }
        }
        if (valid && rr_rig_mapping_valid(previous->cham_idx,parents,count)) {
            memcpy(e->cham_idx,previous->cham_idx,sizeof(e->cham_idx));
            memcpy(e->cham_native,previous->cham_native,sizeof(e->cham_native));
            cache_mesh_span(e, parents, count);
            e->cham_ready=1;
            ++g_cham_ok;
            return;
        }
    }
    int root=roots[root_count-1];
    for (int ci=0; ci<root_count; ++ci) {
        root=roots[ci];
        for (int b=0;b<RR_CHAM_BONES;++b) map[b]=-1;
        /* Seed the five view joints but keep them only if their native name agrees;
         * the name scan below then fills the rest of the body. */
        for (int b=0;b<5;++b) {
            int idx=e->mesh_idx[4-b];
            if (idx<0 || idx>=count || !PL(slots[idx]) || !native_joint_belongs(slots[idx],h,idx)) continue;
            uint64_t object=rr_u64(slots[idx]+0x20);
            char name[128];
            if (!PL(object) || !ascii_at(rr_u64(object+0x50),name,sizeof(name))) continue;
            if (!strcmp(name,rr_cham_bones[b].name)) map[b]=idx;
        }
        for (int i=0;i<count;++i) {
            if (!PL(slots[i]) || !rr_rig_descendant(parents,count,i,root) || !native_joint_belongs(slots[i],h,i)) continue;
            uint64_t object=rr_u64(slots[i]+0x20);
            char name[128];
            if (!PL(object) || !ascii_at(rr_u64(object+0x50),name,sizeof(name))) continue;
            for (int b=0;b<RR_CHAM_BONES;++b) {
                if (strcmp(name,rr_cham_bones[b].name)) continue;
                if(map[b]==-2)break;
                if (map[b]>=0 && map[b]!=i) {
                    /* Duplicate names come from props cloned into the armature.
                     * Keep the candidate whose native parent chain reaches the
                     * expected mapped ancestor, not the first index seen, so a
                     * required bone no longer aborts the whole palette. */
                    int cur_ok=rr_rig_candidate_belongs(b,map[b],map,parents,count);
                    int new_ok=rr_rig_candidate_belongs(b,i,map,parents,count);
                    if (!cur_ok && new_ok) {
                        map[b]=i;
                        if (g_pose_diag_enabled) ++g_pose_diag.mapping_joints;
                    } else if (!cur_ok && !new_ok && !rr_rig_required_joint(b)) {
                        map[b]=-2;
                    }
                    break;
                }
                map[b]=i;
                if (g_pose_diag_enabled) ++g_pose_diag.mapping_joints;
                break;
            }
        }
        for(int b=0;b<RR_CHAM_BONES;++b)if(map[b]<0)map[b]=-1;
        rr_rig_prune_optional(map,parents,count);
        if (!rr_rig_mapping_valid(map,parents,count)) continue;
        diag_validate_bone_names(map,slots);
        for (int b=0;b<RR_CHAM_BONES;++b) { e->cham_idx[b]=map[b]; e->cham_native[b]=map[b]>=0?slots[map[b]]:0; }
        cache_mesh_span(e, parents, count);
        e->cham_ready=1;
        ++g_cham_ok;
        return;
    }
    ++g_cham_fail;
    log_rig_mapping_failure(e,map,slots,count,root);
}

static void cham_matrix_multiply(const float a[12], const float b[12], float out[12]) {
    for (int r=0;r<3;++r) {
        for (int c=0;c<3;++c)
            out[r*4+c]=a[r*4]*b[c]+a[r*4+1]*b[4+c]+a[r*4+2]*b[8+c];
        out[r*4+3]=a[r*4]*b[3]+a[r*4+1]*b[7]+a[r*4+2]*b[11]+a[r*4+3];
    }
}

static int cham_local_matrix(const MESH_TRS* t, float m[12]) {
    float x=t->q[0],y=t->q[1],z=t->q[2],w=t->q[3], sx=t->s[0],sy=t->s[1],sz=t->s[2];
    float norm=x*x+y*y+z*z+w*w;
    if (!isfinite(norm) || norm<0.25f || norm>2.25f || !isfinite(sx) || !isfinite(sy) || !isfinite(sz) ||
        !isfinite(t->p[0]) || !isfinite(t->p[1]) || !isfinite(t->p[2])) return 0;
    m[0]=(1-2*(y*y+z*z))*sx; m[1]=2*(x*y-z*w)*sy; m[2]=2*(x*z+y*w)*sz; m[3]=t->p[0];
    m[4]=2*(x*y+z*w)*sx; m[5]=(1-2*(x*x+z*z))*sy; m[6]=2*(y*z-x*w)*sz; m[7]=t->p[1];
    m[8]=2*(x*z-y*w)*sx; m[9]=2*(y*z+x*w)*sy; m[10]=(1-2*(x*x+y*y))*sz; m[11]=t->p[2];
    return 1;
}

static int vehicle_cham_matrix(const MESH_TRS* chain, int depth, float matrix[12]) {
    if (depth < 1 || depth > RR_VEHICLE_POSE_DEPTH) return 0;
    for (int i = depth - 1; i >= 0; --i) {
        MESH_TRS trs = chain[i];
        float norm = 0.0f;
        for (int axis = 0; axis < 4; ++axis) norm += trs.q[axis] * trs.q[axis];
        if (!(norm >= 0.9f && norm <= 1.1f)) return 0;
        float inverse_norm = 1.0f / sqrtf(norm);
        for (int axis = 0; axis < 4; ++axis) trs.q[axis] *= inverse_norm;
        float local[12];
        if (!cham_local_matrix(&trs, local)) return 0;
        if (i == depth - 1) memcpy(matrix, local, sizeof(local));
        else {
            float combined[12];
            cham_matrix_multiply(matrix, local, combined);
            memcpy(matrix, combined, sizeof(combined));
        }
    }
    return fabsf(matrix[3]) <= 500000.0f && fabsf(matrix[7]) <= 500000.0f &&
           fabsf(matrix[11]) <= 500000.0f;
}

typedef struct { int valid; float matrix[12]; } VEH_CHAM_POSE;
typedef struct {
    uint64_t world, object, links[RR_VEHICLE_POSE_DEPTH];
    int id, depth;
    DWORD valid_at;
} VEH_CHAM_KEY;

static void read_vehicle_pose_batch(RR_RD_REQ* requests, int count) {
    if (g_batch_state >= 0 && rr_read_batch(requests, count) >= 0) {
        g_batch_state = 1;
        return;
    }
    if (g_batch_state == 0) g_batch_state = -1;
    for (int i = 0; i < count; ++i) {
        MESH_TRS* trs = requests[i].dst;
        if (!rr_read(requests[i].addr, trs, sizeof(*trs))) trs->q[3] = NAN;
    }
}

static const VEH_CHAM_POSE* sample_vehicle_poses(const VEH_CACHE* vehicles, int count,
                                                 unsigned generation, DWORD now) {
    static VEH_CHAM_POSE poses[RR_MAX_VEHICLES];
    static MESH_TRS chains[RR_MAX_VEHICLES][RR_VEHICLE_POSE_DEPTH];
    static VEH_CHAM_KEY keys[RR_MAX_VEHICLES];
    static unsigned last_generation;
    static DWORD last_sample;
    /* Within one simulation tick the poses cannot have changed, so the window is
     * the tick period rather than a 4 ms literal. `g_batch_state < 0` means the
     * batched reader failed and single reads cost more, so it keeps a wider
     * window (double) to avoid hammering a failing path.
     */
    uint32_t window = pose_reuse_window((uint32_t)InterlockedCompareExchange(&g_tick_period, 0, 0));
    if (g_batch_state < 0) window *= 2u;
    if (last_generation == generation &&
        pose_reuse_allowed((uint32_t)(now - last_sample), window, g_pose_clock_changed != 0)) {
        if (now != last_sample) frame_pose_reused(&g_frame_stats, (uint32_t)(now - last_sample));
        return poses;
    }
    last_generation = generation;
    last_sample = now;
    frame_pose_fresh(&g_frame_stats);

    RR_RD_REQ requests[BATCH_MAX];
    int requested = 0;
    for (int i = 0; i < count; ++i) {
        for (int link = 0; link < vehicles[i].render_depth; ++link) {
            MESH_TRS* trs = &chains[i][link];
            trs->q[3] = NAN;
            requests[requested++] = (RR_RD_REQ){ vehicles[i].render_trs[link], sizeof(*trs), trs };
            if (requested == BATCH_MAX) {
                read_vehicle_pose_batch(requests, requested);
                requested = 0;
            }
        }
    }
    if (requested) read_vehicle_pose_batch(requests, requested);
    for (int i = 0; i < count; ++i) {
        const VEH_CACHE* vehicle = &vehicles[i];
        VEH_CHAM_KEY* key = &keys[i];
        int same_pose = key->world == g_world && key->object == vehicle->obj && key->id == vehicle->id &&
            key->depth == vehicle->render_depth && vehicle->render_depth > 0 &&
            memcmp(key->links, vehicle->render_trs, vehicle->render_depth * sizeof(key->links[0])) == 0;
        float matrix[12];
        if (vehicle_cham_matrix(chains[i], vehicle->render_depth, matrix)) {
            DWORD elapsed = now - key->valid_at;
            if (same_pose && poses[i].valid && elapsed > 0 && elapsed < 100) {
                float dx=matrix[3]-poses[i].matrix[3], dy=matrix[7]-poses[i].matrix[7];
                float dz=matrix[11]-poses[i].matrix[11];
                if (dx*dx+dy*dy+dz*dz < 4.0f) {
                    float blend=(float)elapsed/((float)elapsed+3.0f);
                    for (int c=0;c<12;++c)
                        matrix[c]=poses[i].matrix[c]+(matrix[c]-poses[i].matrix[c])*blend;
                }
            }
            memcpy(poses[i].matrix, matrix, sizeof(matrix));
            poses[i].valid = 1;
            key->world = g_world;
            key->object = vehicle->obj;
            key->id = vehicle->id;
            key->depth = vehicle->render_depth;
            memcpy(key->links, vehicle->render_trs, key->depth * sizeof(key->links[0]));
            key->valid_at = now;
        } else if (!same_pose || now - key->valid_at > 80) {
            poses[i].valid = 0;
        }
    }
    return poses;
}

static int cham_world_matrix(int index, int count, const MESH_TRS* trs, const int* parents,
                             float world[][12], uint8_t* ready) {
    int path[128], length=0, i=index;
    while (i>=0 && i<count && !ready[i]) {
        if (length>=128) return 0;
        for (int k=0;k<length;++k) if (path[k]==i) return 0;
        path[length++]=i; i=parents[i];
    }
    if (i!=-1 && (i<0 || i>=count)) return 0;
    while (length) {
        int node=path[--length], parent=parents[node]; float local[12];
        if (!cham_local_matrix(&trs[node],local)) return 0;
        if (parent<0) memcpy(world[node],local,sizeof(local));
        else { if (!ready[parent]) return 0; cham_matrix_multiply(world[parent],local,world[node]); }
        ready[node]=1;
    }
    return 1;
}

static int build_cham_skin(const ENT_CACHE* e, RR_PLAYER* p, const MESH_TRS* trs,
                            const int* parents, const uint64_t* slots, int first, int count) {
    if (!e->cham_ready) return 0;
    float world[2048][12]; uint8_t ready[2048]={0};
    for (int b=0;b<RR_CHAM_BONES;++b) {
        for(int k=0;k<3;++k)p->bone[b][k]=NAN;
        for(int k=0;k<12;++k)p->cham_skin[b][k]=NAN;
        int idx=e->cham_idx[b]-first;
        if (idx<0 || idx>=count || !PL(e->cham_native[b]) || slots[idx]!=e->cham_native[b] ||
            !cham_world_matrix(idx,count,trs,parents,world,ready)) {
            if(rr_rig_required_joint(b))return 0;continue;
        }
        float dx=world[idx][3]-p->pos.x, dy=world[idx][7]-p->pos.y, dz=world[idx][11]-p->pos.z;
        if (!isfinite(dx) || !isfinite(dy) || !isfinite(dz) || dx*dx+dy*dy+dz*dz>36.0f) {
            if(rr_rig_required_joint(b))return 0;continue;
        }
        float skin[12]; int valid=1;
        cham_matrix_multiply(world[idx],rr_cham_bones[b].bind,skin);
        for (int component=0;component<12;++component)
            if (!isfinite(skin[component])) valid=0;
        if(!valid){if(rr_rig_required_joint(b))return 0;continue;}
        memcpy(p->cham_skin[b],skin,sizeof(skin));
        p->bone[b][0]=world[idx][3];
        p->bone[b][1]=world[idx][7];
        p->bone[b][2]=world[idx][11];
    }
#ifdef RR_INTERNAL
    p->render_anchor = e->cham_native[RR_RIG_M_SPINE_1_JNT];
    p->render_hierarchy = e->mesh_h;
#endif
    p->nbones=RR_CHAM_BONES; p->full_rig=1;
    p->bone_group[0]=RR_RIG_M_HEAD_1_JNT; p->bone_group[1]=RR_RIG_M_NECK_JNT;
    p->bone_group[2]=RR_RIG_M_SPINE_3_JNT; p->bone_group[3]=RR_RIG_M_SPINE_1_JNT;
    p->cham_valid=1; return 1;
}

/* The pose path's two hold windows, read from the simulation clock once per
 * use. Every comparison below goes through these instead of a literal, so the
 * numbers move together when the tick rate does.
 */
static uint32_t hold_cham_ms(void) {
    return pose_hold_window((uint32_t)InterlockedCompareExchange(&g_tick_period, 0, 0));
}

static uint32_t hold_mesh_ms(void) {
    return pose_hold_window_mesh((uint32_t)InterlockedCompareExchange(&g_tick_period, 0, 0));
}

/* One invalidation path. Three reset blocks had drifted: each remembered a
 * different subset of the cached state, so a rig change could leave the quat
 * diagnostic counter behind.
 */
static void pose_cache_invalidate(MOTION* m) {
    if (!m) return;
    m->mesh_valid = 0;
    m->mesh_cham_valid = 0;
    m->diag_quat_count = 0;
    m->diag_rotation_count = 0;
    m->cham_hold_pending = 0;
}

static void reuse_cham_pose(const ENT_CACHE* e, const MOTION* m, RR_PLAYER* p,
                            RR_V3 origin, DWORD now) {
    if (!m->mesh_cham_valid || now - m->cham_time >= hold_cham_ms() ||
        (e->mesh_h && (m->mesh_h != e->mesh_h || m->mesh_head != e->mesh_native[0])) ||
        (e->cham_ready && m->cham_root != e->cham_native[0])) return;
    float dx = origin.x - m->cham_origin.x;
    float dy = origin.y - m->cham_origin.y;
    float dz = origin.z - m->cham_origin.z;
    if (dx*dx + dy*dy + dz*dz >= 0.25f) return;
#ifdef RR_INTERNAL
    p->render_anchor = e->cham_native[RR_RIG_M_SPINE_1_JNT];
    p->render_hierarchy = e->mesh_h;
#endif
    memcpy(p->cham_skin, m->cham_skin, sizeof(p->cham_skin));
    p->cham_sample_at = m->cham_time;
    p->cham_rig = m->cham_root;
    p->cham_valid = 1;
}

/* A single failed mesh read must not jump the box and skeleton back to the
 * replicated transform while the previous rendered pose is still valid. The
 * mapping-ready flag is deliberately not part of the match: a palette that is
 * being re-validated this pass has not invalidated the native joints. */
static int reuse_mesh_pose(const ENT_CACHE* e, const MOTION* m, RR_PLAYER* p,
                           RR_V3 origin, DWORD now) {
    if (!m->mesh_valid || m->mesh_nbones<1 || m->mesh_nbones>RR_MAX_BONES ||
        now - m->mesh_time >= hold_mesh_ms() || !PL(e->mesh_h) ||
        m->mesh_h != e->mesh_h || m->mesh_head != e->mesh_native[0] ||
        (e->cham_ready && m->cham_root != e->cham_native[0])) return 0;
    float dx = origin.x - m->mesh_origin.x, dy = origin.y - m->mesh_origin.y;
    float dz = origin.z - m->mesh_origin.z;
    if (dx*dx + dy*dy + dz*dz >= 4.0f) return 0;
    memcpy(p->bone, m->mesh_bone, sizeof(m->mesh_bone));
    p->nbones=m->mesh_nbones; p->mesh_bones=1; p->full_rig=m->mesh_full_rig;
    memcpy(p->bone_group,m->mesh_group,sizeof(p->bone_group));
    if (p->full_rig) { p->pos=m->mesh_feet; p->head=m->mesh_top; }
#ifdef RR_INTERNAL
    /* Keep the previous articulation for a short gap, but carry it with
       the measured model movement so the rig does not freeze then jump. */
    for (int bone = 0; bone < p->nbones; ++bone) {
        p->bone[bone][0] += dx;
        p->bone[bone][1] += dy;
        p->bone[bone][2] += dz;
    }
    if (p->full_rig) {
        p->render_anchor = e->cham_native[RR_RIG_M_SPINE_1_JNT];
        p->render_hierarchy = e->mesh_h;
        p->pos.x += dx; p->pos.y += dy; p->pos.z += dz;
        p->head.x += dx; p->head.y += dy; p->head.z += dz;
    }
#endif
    return 1;
}

static float diag_quat_similarity(const float a[4],const float b[4]) {
    float dot=0, aa=0, bb=0;
    for (int i=0;i<4;++i) { dot+=a[i]*b[i]; aa+=a[i]*a[i]; bb+=b[i]*b[i]; }
    if (!isfinite(dot) || aa<0.25f || bb<0.25f) return 0;
    return fabsf(dot)/sqrtf(aa*bb);
}

/* Diagnostic only: compare local bone rotations, before bind matrices or
 * smoothing. Also compare two immediate reads of the same native slots. */
static void diagnose_local_rotations(const ENT_CACHE* e, MOTION* motion,
                                     const MESH_TRS* trs, int first, int count,
                                     uint64_t matrices) {
    if (!g_pose_diag_enabled || !motion || !e->cham_ready) return;
    const int bone[3]={RR_RIG_M_NECK_JNT,RR_RIG_L_ARM_1_JNT,RR_RIG_R_ARM_1_JNT};
    float q[3][4]; RR_RD_REQ reads[3]; MESH_TRS again[3];
    for (int i=0;i<3;++i) {
        int index=e->cham_idx[bone[i]]-first;
        if (index<0 || index>=count) return;
        memcpy(q[i],trs[index].q,sizeof(q[i]));
        reads[i]=(RR_RD_REQ){matrices+(uint64_t)e->cham_idx[bone[i]]*sizeof(MESH_TRS),sizeof(MESH_TRS),&again[i]};
    }
    ++g_pose_diag.quat_samples;
    const float rest_arm[4]={.0322450772f,-.0249513127f,.499164045f,.865547776f};
    int both_rest=diag_quat_similarity(q[1],rest_arm)>.9990f && diag_quat_similarity(q[2],rest_arm)>.9990f;
    if (both_rest) ++g_pose_diag.both_arms_rest;
    if (motion->diag_quat_count>=2 &&
        diag_quat_similarity(motion->diag_quat[0][1],rest_arm)>.9990f &&
        diag_quat_similarity(motion->diag_quat[0][2],rest_arm)>.9990f &&
        !both_rest && diag_quat_similarity(q[1],motion->diag_quat[1][1])>.9962f &&
        diag_quat_similarity(q[2],motion->diag_quat[1][2])>.9962f)
        ++g_pose_diag.rest_reversions;
    if (motion->diag_quat_count>=2) for (int i=0;i<3;++i) {
        if (diag_quat_similarity(q[i],motion->diag_quat[0][i]) < .9763f &&
            diag_quat_similarity(q[i],motion->diag_quat[1][i]) > .9962f) {
            if (i==0) ++g_pose_diag.neck_reversals;
            else if (i==1) ++g_pose_diag.left_reversals;
            else ++g_pose_diag.right_reversals;
        }
    }
    for (int axis=0;axis<3;++axis) {
        int available=motion->diag_rotation_count;
        for (int length=1;length<=6 && length<available;++length) {
            if (diag_quat_similarity(q[axis],motion->diag_rotation_history[axis][length])<.9962f) continue;
            int apart=1;
            for (int j=0;j<length;++j)
                if (diag_quat_similarity(q[axis],motion->diag_rotation_history[axis][j])>=.9763f) { apart=0; break; }
            if (apart) { ++g_pose_diag.rotation_run_return[length-1]; break; }
        }
        for (int j=7;j>0;--j)
            memcpy(motion->diag_rotation_history[axis][j],motion->diag_rotation_history[axis][j-1],sizeof(q[axis]));
        memcpy(motion->diag_rotation_history[axis][0],q[axis],sizeof(q[axis]));
    }
    if (motion->diag_rotation_count<8) ++motion->diag_rotation_count;
    memcpy(motion->diag_quat[1],motion->diag_quat[0],sizeof(motion->diag_quat[0]));
    memcpy(motion->diag_quat[0],q,sizeof(q));
    if (motion->diag_quat_count<2) ++motion->diag_quat_count;
    if ((g_pose_diag.quat_samples & 7u)==0 && rr_read_batch(reads,3)==3) {
        ++g_pose_diag.pair_samples;
        for (int i=0;i<3;++i) if (diag_quat_similarity(q[i],again[i].q)<.9763f) {
            ++g_pose_diag.pair_changes; break;
        }
    }
}


static void filter_arm_branches(const ENT_CACHE* e,MOTION* motion,MESH_TRS* trs,int first,int count,
                                DWORD now) {
    if(!motion || !e->cham_ready)return;
    int reset=!motion->mesh_valid || motion->mesh_h!=e->mesh_h || motion->mesh_head!=e->mesh_native[0] ||
              motion->cham_root!=e->cham_native[0] || now-motion->mesh_time>=hold_cham_ms();
    const int chain_parents[4]={-1,0,1,2};
    MESH_TRS torso[4];float torso_q[4][4];int valid_torso=1;
    for(int b=0;b<4;++b) {
        int index=e->cham_idx[b]-first;
        if(index<0 || index>=count){valid_torso=0;break;}
        torso[b]=trs[index];memcpy(torso_q[b],torso[b].q,sizeof(torso_q[b]));
    }
    RR_V3 torso_tip;
    if(valid_torso && mesh_point(torso,chain_parents,4,3,&torso_tip)) {
        int hold=rr_pose_gate_hold(&motion->torso_gate,torso_q,4,&torso_tip.x,now,reset);
        for(int b=0;b<4;++b) {
            if(hold)trs[e->cham_idx[b]-first]=motion->torso_trs[b];
            else motion->torso_trs[b]=torso[b];
        }
    }
    /* Head rotation is outside the spine/neck chain. Hold its facial subtree
       with it, so the face never mixes a transient head with accepted bones. */
    int head_index=e->cham_idx[RR_RIG_M_HEAD_1_JNT]-first;
    if(head_index>=0 && head_index<count) {
        float head_q[4][4]={0};memcpy(head_q[0],trs[head_index].q,sizeof(head_q[0]));
        int hold=rr_pose_gate_hold(&motion->head_gate,head_q,1,trs[head_index].p,now,reset);
        for(int b=RR_RIG_M_HEAD_1_JNT;b<RR_RIG_L_ARM_0_JNT;++b) {
            int index=e->cham_idx[b]-first,saved=b-RR_RIG_M_HEAD_1_JNT;
            if(index<0 || index>=count)continue;
            if(hold)trs[index]=motion->head_trs[saved];
            else motion->head_trs[saved]=trs[index];
        }
    }
    const int starts[2]={RR_RIG_L_ARM_0_JNT,RR_RIG_R_ARM_0_JNT};
    const int ends[2]={RR_RIG_L_ARMTWIST_JNT,RR_RIG_R_ARMTWIST_JNT};
    for(int side=0;side<2;++side) {
        float q[4][4];MESH_TRS branch[4];int valid=1;
        for(int j=0;j<4;++j) {
            int index=e->cham_idx[starts[side]+j]-first;
            if(index<0 || index>=count) {valid=0;break;}
            memcpy(q[j],trs[index].q,sizeof(q[j]));
            branch[j]=trs[index];
        }
        if(!valid)continue;
        RR_V3 tip;
        if(!mesh_point(branch,chain_parents,4,3,&tip))continue;
        int hold=rr_pose_gate_hold(&motion->arm_gate[side],q,4,&tip.x,now,reset);
        for(int b=starts[side];b<=ends[side];++b) {
            int index=e->cham_idx[b]-first, saved=b-RR_RIG_L_ARM_0_JNT;
            if(index<0 || index>=count)continue;
            if(hold) trs[index]=motion->arm_trs[saved];
            else motion->arm_trs[saved]=trs[index];
        }
        if(hold && g_pose_diag_enabled)++g_pose_diag.arm_branch_holds[side];
    }
}

static int build_mesh_bones(const ENT_CACHE* e, RR_PLAYER* p, DWORD now) {
    static int mesh_batch_state;
    if (!PL(e->mesh_h)) return 0;
    const BR_Config* config = br_get();
    int use_cache=needs_mesh_pose(config, p->inveh);
#ifndef RR_INTERNAL
    use_cache = use_cache && !p->local;
#endif
    MOTION* motion=use_cache ? motion_slot(e->obj) : NULL;
    RR_V3 origin=p->pos;
    if (!p->local && motion && motion->mesh_valid && motion->mesh_h==e->mesh_h &&
        motion->mesh_head==e->mesh_native[0] && motion->mesh_cham_ready==e->cham_ready &&
        (!e->cham_ready || motion->cham_root==e->cham_native[0]) &&
        motion->mesh_nbones>0 && motion->mesh_nbones<=RR_MAX_BONES &&
        pose_reuse_allowed((uint32_t)(now - motion->mesh_time),
            pose_reuse_window((uint32_t)InterlockedCompareExchange(&g_tick_period, 0, 0)),
            g_pose_clock_changed != 0)
#ifdef RR_INTERNAL
        && !p->inveh
#endif
        ) {
        float dx=origin.x-motion->mesh_origin.x, dy=origin.y-motion->mesh_origin.y, dz=origin.z-motion->mesh_origin.z;
        if (dx*dx+dy*dy+dz*dz<0.25f) {
            memcpy(p->bone, motion->mesh_bone, sizeof(motion->mesh_bone));
            p->nbones=motion->mesh_nbones; p->mesh_bones=1; p->full_rig=motion->mesh_full_rig;
            memcpy(p->bone_group,motion->mesh_group,sizeof(p->bone_group));
            if (p->full_rig) { p->pos=motion->mesh_feet; p->head=motion->mesh_top; }
            reuse_cham_pose(e, motion, p, origin, now);
            return 1;
        }
    }
    if (motion && (motion->mesh_h!=e->mesh_h || motion->mesh_head!=e->mesh_native[0])) {
        /* The rig changed under the cache: a different mesh, or a skeleton root
         * that moved. Counted because this is the only silent reason a pose is
         * re-read when the clock says nothing changed.
         */
        frame_pose_discontinuous(&g_frame_stats);
        pose_cache_invalidate(motion);
    }
    if (motion && e->cham_ready && motion->cham_root!=e->cham_native[0]) {
        pose_cache_invalidate(motion);
    }
    /* +0x10 is the allocated array size; +0x38 is a free-list index and can
     * be smaller than a valid index or -1. Verify each slot's native pointer. */
    uint8_t header[0x28]; int count=0; uint64_t matrices=0,parents=0,pointers=0;
    if (!rr_read(e->mesh_h+0x10,header,sizeof(header))) return 0;
    memcpy(&count,header,4); memcpy(&matrices,header+8,8);
    memcpy(&parents,header+0x10,8); memcpy(&pointers,header+0x20,8);
    if (count <= 0 || count > 2048 || !PL(matrices) || !PL(parents) || !PL(pointers)) return 0;
    int first = e->mesh_span > 0 ? e->mesh_first : 0;
    if (e->mesh_span > 0) {
        if (first < 0 || first >= count || e->mesh_span > count - first) return 0;
        count = e->mesh_span;
    }
    MESH_TRS trs[2048]; int hierarchy[2048]; uint64_t slots[2048]; RR_V3 pt[5];
    RR_RD_REQ reads[] = {
        {matrices + (uint64_t)first * sizeof(trs[0]), count * sizeof(trs[0]), trs},
        {parents + (uint64_t)first * sizeof(hierarchy[0]), count * sizeof(hierarchy[0]), hierarchy},
        {pointers + (uint64_t)first * sizeof(slots[0]), count * sizeof(slots[0]), slots},
    };
    int copied = -1;
    if (mesh_batch_state >= 0 && reads[0].size + reads[1].size + reads[2].size <= 0xF000) {
        copied = rr_read_batch(reads, (int)_countof(reads));
        if (copied >= 0 && copied != _countof(reads)) return 0;
        if (copied >= 0) mesh_batch_state = 1;
        else if (!mesh_batch_state) mesh_batch_state = -1;
    }
    if (copied < 0) for (size_t i = 0; i < _countof(reads); ++i) {
        if (!read_mesh_array(reads[i].addr, reads[i].dst, reads[i].size)) return 0;
    }
    for (int i = 0; i < count; ++i) {
        int parent = hierarchy[i];
        if (parent != -1) hierarchy[i] = parent >= first && parent < first + count ? parent - first : -2;
    }
    diagnose_local_rotations(e,motion,trs,first,count,matrices);
#ifdef RR_CAPTURE_LOCAL
    RR_CAPTURE_LOCAL(e,trs,first,count,now);
#endif
    filter_arm_branches(e,p->local ? NULL : motion,trs,first,count,now);
    /* A root-only entry (mesh_from_root_transform) has no head/torso anchors;
     * the palette scan still seeds from the root slot, so the cham rig can be
     * built without them. The 7-bone chain is the only thing that truly needs
     * all five, and it is the fallback for a rig with no palette. */
    int anchors = 0;
    for (int i = 0; i < 5; ++i) {
        if (e->mesh_idx[i] < 0) continue;
        int index = e->mesh_idx[i] - first;
        if (index < 0 || index >= count || !PL(e->mesh_native[i]) || slots[index] != e->mesh_native[i]) return 0;
        if (!mesh_point(trs, hierarchy, count, index, &pt[i])) return 0;
        if (fabsf(pt[i].x-p->pos.x)>2 || fabsf(pt[i].y-p->pos.y)>3 || fabsf(pt[i].z-p->pos.z)>2) return 0;
        ++anchors;
    }
    RR_V3 chain[7];
    if (anchors == 5) {
        chain[0]=pt[4]; chain[1]=pt[4]; chain[2]=pt[3]; chain[3]=pt[2];
        chain[4]=pt[1]; chain[5]=pt[0]; chain[6]=pt[0];
        chain[1].y += p->crouch == 1 ? 0.48f : 0.88f; /* pelvis estimate */
        chain[6].y += 0.10f; /* top of head estimate */
    }
    if (build_cham_skin(e,p,trs,hierarchy,slots,first,count)) {
        /* full_rig + cham_valid are set inside */
    } else if (anchors == 5) {
        memcpy(p->bone, chain, sizeof chain);
        p->nbones=7;
        p->full_rig=0;
        p->bone_group[0]=5; p->bone_group[1]=4; p->bone_group[2]=3; p->bone_group[3]=1;
    } else {
        /* No palette and no anchors: let the skel path have the player back
         * rather than stamping a mesh_bones flag over an empty pose. */
        return 0;
    }
    p->mesh_bones=1;
    if (p->cham_valid) p->cham_sample_at=now;
    int top_bone=isfinite(p->bone[RR_RIG_M_HEAD_2_JNT][0]) ? RR_RIG_M_HEAD_2_JNT : RR_RIG_M_HEAD_1_JNT;
    RR_V3 top=p->full_rig ? (RR_V3){p->bone[top_bone][0],p->bone[top_bone][1],p->bone[top_bone][2]}
                          : (anchors == 5 ? chain[6] : p->head);
    const RR_V3 feet = anchors == 5 ? pt[4] : p->pos;
    if (motion) {
        if (p->cham_valid) {
            float hx=origin.x-motion->cham_origin.x, hy=origin.y-motion->cham_origin.y, hz=origin.z-motion->cham_origin.z;
            if (hx*hx+hy*hy+hz*hz>.0225f) motion->cham_hold_pending=0;
            if (g_pose_diag_enabled && !p->local) {
                if (p->inveh) {
                    ++g_pose_diag.seated_samples;
                    if (hx*hx+hy*hy+hz*hz>.0225f) ++g_pose_diag.seated_root_bypass;
                } else ++g_pose_diag.standing_samples;
            }
            if (g_pose_diag_enabled && motion->mesh_cham_valid && motion->mesh_valid && motion->mesh_h==e->mesh_h &&
                motion->mesh_head==e->mesh_native[0] && motion->cham_root==e->cham_native[0] &&
                hx*hx+hy*hy+hz*hz<=.0225f && now-motion->cham_time<hold_cham_ms()) {
                const int bones[3]={RR_RIG_M_HEAD_1_JNT,RR_RIG_L_ARM_1_JNT,RR_RIG_R_ARM_1_JNT}; int mask=0;
                for (int b=0;b<3;++b) {
                    float sum=0;
                    for(int row=0;row<3;++row) for(int col=0;col<3;++col) {
                        int idx=row*4+col; float v=p->cham_skin[bones[b]][idx]-motion->cham_skin[bones[b]][idx];sum+=v*v;
                    }
                    if (sum>.16f) mask|=1<<b;
                }
                ++g_pose_diag.change_mask[mask];
            }
            if (!p->local &&
#ifdef RR_INTERNAL
                !p->inveh &&
#endif
                motion->mesh_cham_valid && motion->mesh_valid && motion->mesh_h==e->mesh_h &&
                motion->mesh_head==e->mesh_native[0] && motion->cham_root==e->cham_native[0] &&
                hx*hx+hy*hy+hz*hz<=.0225f &&
                rr_cham_coherence_hold(motion->cham_skin,p->cham_skin,motion->cham_yaw,p->rot_yaw,
                                       now,now-motion->cham_time,&motion->cham_hold_since,&motion->cham_hold_pending)) {
                if (g_pose_diag_enabled) { ++g_pose_diag.held_spikes; if (p->inveh) ++g_pose_diag.seated_holds; }
                p->cham_valid=0; p->nbones=0; p->full_rig=0; p->mesh_bones=0;
                return 0;
            }
            p->cham_sample_at = now;
            motion->cham_root = e->cham_native[0];
            motion->cham_time = now;
            motion->cham_origin = origin;
            motion->cham_yaw = p->rot_yaw;
            motion->mesh_cham_valid = 1;
            memcpy(motion->cham_skin,p->cham_skin,sizeof(motion->cham_skin));
        }
        if (!p->full_rig && motion->mesh_valid && motion->mesh_full_rig &&
            now-motion->mesh_time < hold_mesh_ms()) return 1;
        motion->mesh_h=e->mesh_h; motion->mesh_head=e->mesh_native[0];
        motion->mesh_time=now; motion->mesh_origin=origin; motion->mesh_cham_ready=e->cham_ready;
        motion->mesh_nbones=p->nbones; motion->mesh_full_rig=p->full_rig;
        memcpy(motion->mesh_group,p->bone_group,sizeof(motion->mesh_group));
        motion->mesh_feet=feet; motion->mesh_top=top;
        memcpy(motion->mesh_bone,p->bone,sizeof(motion->mesh_bone));
        motion->mesh_valid=1;
    }
    if (p->full_rig) { p->pos=feet; p->head=top; }
    return 1;
}

static int vehicle_marker_position(const VEH_CACHE* v, const RR_V3* model, RR_V3* out) {
    if (!PL(v->marker_transform) || !PL(v->marker_native) || !PL(v->marker_h) ||
        rr_u64(v->marker_transform+0x10)!=v->marker_native) return 0;
    uint8_t native_fields[12], header[0x28]; uint64_t h=0, matrices=0,parents=0,pointers=0;
    int capacity=0,idx=-1;
    if (!rr_read(v->marker_native+0x28,native_fields,sizeof(native_fields))) return 0;
    memcpy(&h,native_fields,8); memcpy(&idx,native_fields+8,4);
    if (h!=v->marker_h || !rr_read(h+0x10,header,sizeof(header))) return 0;
    memcpy(&capacity,header,4); memcpy(&matrices,header+8,8);
    memcpy(&parents,header+0x10,8); memcpy(&pointers,header+0x20,8);
    if (capacity<1 || capacity>2048 || idx!=v->marker_idx || idx<0 || idx>=capacity ||
        !PL(matrices) || !PL(parents) || !PL(pointers) || rr_u64(pointers+(uint64_t)idx*8)!=v->marker_native) return 0;
    MESH_TRS trs[2048]; int hierarchy[2048]; RR_V3 pos;
    if (!read_mesh_array(matrices,trs,(size_t)capacity*sizeof(trs[0])) ||
        !read_mesh_array(parents,hierarchy,(size_t)capacity*sizeof(hierarchy[0])) ||
        !mesh_point(trs,hierarchy,capacity,idx,&pos)) return 0;
    if (model) {
        float x=pos.x-model->x,y=pos.y-model->y,z=pos.z-model->z;
        if (x*x+y*y+z*z>225.0f) return 0;
    }
    *out=pos; return 1;
}

/* Camera. */
static int read_camera_from_local(RR_CAMERA* cam) {
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    int count = g_ncache;
    static ENT_CACHE loc[RR_MAX_PLAYERS];
    memcpy(loc, g_cache, sizeof(ENT_CACHE) * (size_t)count);
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    for (int i = 0; i < count; i++) {
        if (!loc[i].local) continue;
        float pos[3] = { 0, 0, 0 }, look[3] = { 0, 0, 0 };
        if (!rr_read(loc[i].tr + RR_OFF_CTM_X, pos, sizeof(pos))) return 0;
        uint64_t lm = rr_u64(loc[i].obj + RR_OFF_LOOK_MODEL);
        if (!PL(lm)) return 0;
        if (!rr_read(lm + 0x10, look, sizeof(look))) return 0;
        float len = sqrtf(look[0]*look[0] + look[1]*look[1] + look[2]*look[2]);
        if (len < 0.5f) return 0;
        look[0] /= len; look[1] /= len; look[2] /= len;
        /* Eye position, no lateral offset: the 2.5 m third-person pull-back made
         * the projection drift as the look direction changed. */
        cam->pos.x = pos[0];
        cam->pos.y = pos[1] + 1.60f;
        cam->pos.z = pos[2];
        cam->fwd.x = look[0]; cam->fwd.y = look[1]; cam->fwd.z = look[2];
        cam->rot.w = 1.0f;
        cam->fov = g_fov;
        cam->valid = 1;
        return 1;
    }
    return 0;
}

static int read_camera(RR_CAMERA* cam) {
    memset(cam, 0, sizeof(*cam));
    /* The real camera is third-person and sits on the player: use it whenever it
     * is near them. The local-eye fallback is first-person, which offsets every
     * marker, so it is only used when no plausible camera exists. */
    if (camera_near_local(g_cam_obj) == 1) {
        uint8_t buf[0x50];
        if (rr_read(g_cam_obj + RR_OFF_CAM_POS, buf, sizeof(buf))) {
            memcpy(&cam->pos, buf + 0x00, sizeof(RR_V3));
            memcpy(&cam->rot, buf + (RR_OFF_CAM_ROT - RR_OFF_CAM_POS), sizeof(RR_Q4));
            memcpy(&cam->fwd, buf + (RR_OFF_CAM_FWD - RR_OFF_CAM_POS), sizeof(RR_V3));
            memcpy(&cam->right, buf + (RR_OFF_CAM_RIGHT - RR_OFF_CAM_POS), sizeof(RR_V3));
            memcpy(&cam->up, buf + (RR_OFF_CAM_UP - RR_OFF_CAM_POS), sizeof(RR_V3));
            cam->fov = g_fov;
            /* CinemachineBrain.CurrentCameraState.Lens.FieldOfView is the
             * blended vertical FOV, including aiming and camera transitions. */
            uint64_t aim = g_aim_updater;
            if (PL(aim) && PL(g_battle) && rr_u64(g_battle+RR_OFF_BATTLE_WORLD)==g_world &&
                rr_u64(aim+RR_OFF_AIM_BATTLE)==g_battle && class_named(rr_u64(aim),"BattleAimTargetUpdater")) {
                uint64_t brain = rr_u64(aim+RR_OFF_AIM_BRAIN);
                float fov = 0; RR_V3 raw;
                if (PL(brain) && class_named(rr_u64(brain),"CinemachineBrain") &&
                    rr_read(brain+0xB0,&fov,sizeof(fov)) && rr_read(brain+0xFC,&raw,sizeof(raw)) &&
                    isfinite(fov) && fov>10.0f && fov<170.0f &&
                    isfinite(raw.x) && isfinite(raw.y) && isfinite(raw.z)) {
                    float dx=raw.x-cam->pos.x, dy=raw.y-cam->pos.y, dz=raw.z-cam->pos.z;
                    if (dx*dx+dy*dy+dz*dz < 25.0f) cam->fov=fov;
                }
            }
            cam->valid = 1;
            cam->model_source = g_cam_obj;
            return 1;
        }
    }
    return read_camera_from_local(cam);
}

int game_aim_target(int32_t character_id) {
    if (!PL(g_battle_model)) return 0;
    const uint64_t aim = rr_u64(g_battle_model + RR_OFF_BATTLE_AIM);
    if (!PL(aim) || !class_named(rr_u64(aim), "AimTargetModel")) return 0;
    const int32_t id = character_id > 0 ? character_id : 0;
    /* AimTargetModel.Type: 0 Undefined, 3 BattleCharacter. */
    const int32_t type = id ? 3 : 0;
    int ok = rr_write(aim + RR_OFF_AIM_CHARACTER_ID, &id, sizeof id);
    ok &= rr_write(aim + RR_OFF_AIM_TARGET_TYPE, &type, sizeof type);
    return ok;
}

/* Silent aim: ShotArgsSystem builds the shot ray from the local
 * BattleCharacterModel.LookDirection (LookDirectionModel._value at 0x10) with
 * the camera as origin. ShotInterpolationModel lerps the previous direction
 * toward the current one across the tick, so a moving target keeps a one-tick
 * lead on whatever only _value carries. AimTargetModel stays reticle-only.
 *
 * The look tick rewrites _value from the mouse every frame, which is why a
 * single write per frame loses on the frame the shot is actually built. The
 * writer therefore pins all three copies the shot path can read, polls _value
 * at 4 kHz and re-states the direction the moment the game overwrites it, so
 * the mouse direction is exposed for well under a millisecond per frame. */
#define RR_OFF_CHAR_LOOK      0x70u   /* BattleCharacterModel.LookDirection */
#define RR_OFF_CHAR_LASTLOOK  0x88u   /* BattleCharacterModel.LastLookDirection */
#define RR_OFF_CHAR_SHOTINT   0x108u  /* BattleCharacterModel.ShotInterpolationModel */
#define RR_OFF_LOOK_VALUE     0x10u   /* LookDirectionModel._value */
#define RR_OFF_SHOT_LOOKDIR   0x1Cu   /* ShotInterpolationModel._lookDirection */
#define RR_OFF_LAST_DIR       0x18u   /* LastLookDirectionModel.Direction */
#define RR_SA_POLL_HZ         4000

static volatile LONG  g_sa_on;
static volatile float g_sa_pt[3];   /* silent aim target */
static volatile LONG  g_sa_thread;

typedef struct {
    uint64_t local, look, shotint, lastlook;
    DWORD    at;
} SA_CHAIN;

static SA_CHAIN g_sa_chain;
static RR_V3    g_sa_eye;
static DWORD    g_sa_eye_at;

static uint64_t sa_local(void) {
    uint64_t local = 0;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    for (int i = 0; i < g_ncache; ++i) if (g_cache[i].local) { local = g_cache[i].obj; break; }
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    return PL(local) ? local : 0;
}

/* Pointers only move on respawn, so the chain is re-read four times a second;
 * a local that vanished forces an immediate rebuild. Missing pieces are left
 * zero and each writer skips what it needs. */
static int sa_chain(SA_CHAIN* c) {
    const uint64_t local = sa_local();
    if (!local) return 0;
    const DWORD now = timeGetTime();
    if (local == c->local && now - c->at <= 250) return 1;
    c->local = local;
    c->at = now;
    c->look = c->shotint = c->lastlook = 0;

    const uint64_t look = rr_u64(local + RR_OFF_CHAR_LOOK);
    if (u_is(look, "LookDirectionModel")) {
        c->look = look;
        const uint64_t si = rr_u64(local + RR_OFF_CHAR_SHOTINT);
        const uint64_t ll = rr_u64(local + RR_OFF_CHAR_LASTLOOK);
        if (u_is(si, "ShotInterpolationModel")) c->shotint = si;
        if (u_is(ll, "LastLookDirectionModel")) c->lastlook = ll;
    }

    return 1;
}

/* Death cam, spectate and the frames right after a respawn all fail the
 * ownership test; the camera position from the last 250 ms is still the
 * shooter's, so the shot keeps lining up instead of dropping out. */
static int sa_eye(RR_V3* eye) {
    RR_V3 pos;
    if (camera_near_local(g_cam_obj) == 1 && rr_read(g_cam_obj + RR_OFF_CAM_POS, &pos, sizeof pos)) {
        g_sa_eye = pos;
        g_sa_eye_at = timeGetTime();
        *eye = pos;
        return 1;
    }
    if (timeGetTime() - g_sa_eye_at > 250) return 0;
    *eye = g_sa_eye;
    return 1;
}

static int silent_write(SA_CHAIN* c) {
    RR_V3 eye;
    if (!sa_eye(&eye)) return 0;
    const float dx = g_sa_pt[0] - eye.x, dy = g_sa_pt[1] - eye.y, dz = g_sa_pt[2] - eye.z;
    const float len = sqrtf(dx*dx + dy*dy + dz*dz);
    if (!(len > 0.5f) || !isfinite(len)) return 0;
    const float v[3] = {dx / len, dy / len, dz / len};

    /* Most polls land on the value we already own; only the frame where the
     * look tick rebuilt it costs writes. */
    float cur[3];
    if (rr_read(c->look + RR_OFF_LOOK_VALUE, cur, sizeof cur) &&
        cur[0]*v[0] + cur[1]*v[1] + cur[2]*v[2] > 0.9999f)
        return 1;
    int ok = rr_write(c->look + RR_OFF_LOOK_VALUE, v, sizeof v);
    if (c->shotint) rr_write(c->shotint + RR_OFF_SHOT_LOOKDIR, v, sizeof v);
    if (c->lastlook) rr_write(c->lastlook + RR_OFF_LAST_DIR, v, sizeof v);
    return ok;
}

static int sa_any(void) {
    return InterlockedCompareExchange(&g_sa_on, 0, 0) != 0;
}

static DWORD WINAPI silent_worker(LPVOID p) {
    (void)p;
    __try {
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    const LONGLONG slot = freq.QuadPart / RR_SA_POLL_HZ;
    for (;;) {
        if (!sa_any()) { Sleep(10); continue; }
        LARGE_INTEGER start;
        QueryPerformanceCounter(&start);
        SA_CHAIN* c = &g_sa_chain;
        if (sa_chain(c)) silent_write(c);
        for (;;) {
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            if (now.QuadPart - start.QuadPart >= slot) break;
            Sleep(0);   /* yields the rest of the slot, never spins hot */
        }
    }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedExchange(&g_sa_thread, 0);
    }
    return 0;
}

static void silent_start(void) {
    if (InterlockedCompareExchange(&g_sa_thread, 1, 0) != 0) return;
    HANDLE th = rr_thread_start(silent_worker, NULL);
    if (th) CloseHandle(th);
    else InterlockedExchange(&g_sa_thread, 0);
}

void game_silent_aim(int on, RR_V3 target) {
    if (!on) { InterlockedExchange(&g_sa_on, 0); return; }
    g_sa_pt[0] = target.x;
    g_sa_pt[1] = target.y;
    g_sa_pt[2] = target.z;
    InterlockedExchange(&g_sa_on, 1);
    silent_start();
}

/* ---- camera lock / camera FOV ---- */
/* The lock turns the view through the model the rig reads:
 * BattleAimTargetUpdater._playerRotationInput (0x38) -> PlayerRotationInputModel
 * _yaw (0x10) / _pitch (0x14). That is a plain two-float input model, so the
 * writer reads the pair and the live camera once per tick and writes back the
 * model's own value plus the angular error. Units (degrees or radians) and per
 * axis sign are read once on engage by comparing the model with the camera
 * forward; there is no learning loop, no sensitivity mute and no sign flipping
 * after that. Smoothing is a first-order approach on the error; 0 is instant.
 * The 0xB0 Cinemachine CameraState stays out of this path: it is the brain's
 * per-frame output and an outside write there is overwritten before render. */
/* Each tick costs one batched read (camera block + rotation pair) and one
 * 8-byte yaw/pitch store. */
#define RR_CL_POLL_HZ 1000
#define RR_CL_RAD2DEG 57.2957795f
#define RR_CL_TAU_S 0.14f          /* base slew time constant, seconds */
/* The aiming pass feeds the point once per snapshot. Older than this means the
 * feed stopped (menu, focus loss, no target) and the writer must hold still
 * instead of dragging the camera at the last known spot. */
#define RR_CL_POINT_MAX_MS 150u

static volatile LONG  g_cl_on;
static volatile LONG  g_cl_thread;
static volatile LONG  g_cl_engaged;
static volatile float g_cl_pt[3];
static volatile DWORD g_cl_pt_at;      /* timeGetTime() when the point was fed */
static volatile float g_cl_fov;        /* 0 leaves the game's own FOV alone */
static volatile float g_cl_smooth = 1.0f;

/* Model units per camera degree and the sign of each axis, read once per
 * rotation model by comparing it against the live camera. A rotation input
 * model stores angles in degrees or radians, and a model can mirror one axis;
 * both are answered at engage, and every later write is a direct correction
 * of the model's own value against the camera's error. No learning loop, no
 * sign flipping, no sensitivity muting: if the write does not turn the view
 * the model is not the one the game reads, and no amount of tuning fixes it. */
static float g_cl_yaw_unit = 1.0f, g_cl_pitch_unit = 1.0f;
static float g_cl_yaw_sign = 1.0f, g_cl_pitch_sign = 1.0f;
static float g_cl_pt_s[3];             /* 15 ms low-passed aim point */
static int   g_cl_pt_s_valid;
static uint64_t g_cl_rot;

static float cl_wrap180(float d) {
    d = fmodf(d + 180.0f, 360.0f);
    if (d < 0.0f) d += 360.0f;
    return d - 180.0f;
}

static uint64_t cl_brain(void) {
    const uint64_t aim = g_aim_updater;
    if (!PL(aim)) return 0;
    const uint64_t brain = rr_u64(aim + RR_OFF_AIM_BRAIN);
    return PL(brain) && class_named(rr_u64(brain), "CinemachineBrain") ? brain : 0;
}

#ifdef RR_INTERNAL
typedef void (*RR_PUSH_CAMERA)(uint64_t, void*, void*);
typedef uint64_t (*RR_OUTPUT_CAMERA)(uint64_t, void*);
typedef float (*RR_GET_CAMERA_FOV)(uint64_t, void*);

static SRWLOCK g_camera_state_lock = SRWLOCK_INIT;
static RR_V3 g_camera_target;
static DWORD g_camera_target_at;
static uint64_t g_camera_target_model;
static uint64_t g_camera_target_id, g_camera_target_world;
static int g_camera_smooth;
static RR_CAMERA g_output_camera;
static DWORD g_output_camera_at;
static uint64_t g_output_camera_world;

static RR_Q4 camera_look(float yaw, float pitch) {
    const float cy = cosf(yaw * 0.5f), sy = sinf(yaw * 0.5f);
    const float cp = cosf(pitch * 0.5f), sp = sinf(pitch * 0.5f);
    return (RR_Q4){cy*sp, sy*cp, -sy*sp, cy*cp};
}

static RR_Q4 camera_blend(RR_Q4 from, RR_Q4 to, int smooth, DWORD elapsed) {
    if (smooth <= 0) return to;
    const float norm = sqrtf(from.x*from.x + from.y*from.y + from.z*from.z + from.w*from.w);
    if (!(norm > 0.5f && norm < 1.5f)) return to;
    from = (RR_Q4){from.x/norm, from.y/norm, from.z/norm, from.w/norm};
    float dot = from.x*to.x + from.y*to.y + from.z*to.z + from.w*to.w;
    if (dot < 0.0f) {
        to = (RR_Q4){-to.x,-to.y,-to.z,-to.w};
        dot = -dot;
    }
    const float mix = 1.0f - expf(-(float)elapsed / (12.0f + 8.0f*smooth));
    float a = 1.0f - mix, b = mix;
    if (dot < 0.9995f) {
        const float angle = acosf(dot), inverse = 1.0f / sinf(angle);
        a = sinf(a*angle) * inverse;
        b = sinf(b*angle) * inverse;
    }
    RR_Q4 q = {a*from.x+b*to.x, a*from.y+b*to.y, a*from.z+b*to.z, a*from.w+b*to.w};
    const float length = sqrtf(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w);
    return (RR_Q4){q.x/length,q.y/length,q.z/length,q.w/length};
}

static RR_V3 camera_rotate(RR_Q4 q, RR_V3 v) {
    const RR_V3 t = {2*(q.y*v.z-q.z*v.y), 2*(q.z*v.x-q.x*v.z), 2*(q.x*v.y-q.y*v.x)};
    return (RR_V3){v.x+q.w*t.x+q.y*t.z-q.z*t.y,
                   v.y+q.w*t.y+q.z*t.x-q.x*t.z,
                   v.z+q.w*t.z+q.x*t.y-q.y*t.x};
}

static int install_camera_push(void);
static void capture_muzzle(uint64_t world);
static void local_model_frame(int enabled);


static void camera_apply_look(RR_Q4 rotation, uint64_t world) {
    const uint64_t battle = g_battle, model = g_battle_model;
    if (!PL(battle) || rr_u64(battle + RR_OFF_BATTLE_WORLD) != world ||
        !u_is(model, "BattleModel") || rr_u64(model + RR_OFF_BATTLE_ENTITIES) != battle) return;
    const uint64_t input = rr_u64(model + RR_OFF_BATTLE_ROTATION);
    if (!u_is(input, nx_join2("Pla","yerRotationInputModel"))) return;

    const RR_V3 forward = camera_rotate(rotation, (RR_V3){0,0,1});
    const float yaw = atan2f(forward.x, forward.z);
    const float pitch = -atan2f(forward.y, hypotf(forward.x, forward.z));
    if (!isfinite(yaw) || !isfinite(pitch)) return;
    typedef void (*SET_ROTATION)(uint64_t, float, float, float, void*);
    typedef void (*SET_LOOK)(uint64_t, uint64_t, void*);
    UNITY_FN(RR_RVA_SET_PLAYER_ROTATION, SET_ROTATION)(input, yaw, pitch, 0.0f, NULL);
    const uint64_t battle_input = rr_u64(model + 0x50);
    if (u_is(battle_input, "BattleInputModel")) {
        const float angles[2] = {yaw, pitch};
        uint64_t packed;
        memcpy(&packed, angles, sizeof packed);  /* System.Numerics.Vector2 by value */
        UNITY_FN(0x4519FE0u, SET_LOOK)(battle_input, packed, NULL);
    }
}

static void camera_push(uint64_t brain, void* state, void* method) {
    RR_PUSH_CAMERA push = (RR_PUSH_CAMERA)(uintptr_t)(g_module + RR_RVA_BRAIN_PUSH_STATE);
    const uint64_t world = g_world, model = g_cam_obj;
    __try { local_model_frame(br_get()->tung_tung_model); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    const uint64_t active_brain = cl_brain();
    if (!state || !PL(world) || !PL(model) || (active_brain && active_brain != brain)) {
        push(brain, state, method);
        return;
    }
    unsigned char adjusted[0xE8];
    memcpy(adjusted, state, sizeof adjusted);
    float fov;
    RR_V3 pos, correction;
    RR_Q4 rotation;
    memcpy(&fov, adjusted, sizeof fov);
    memcpy(&pos, adjusted + 0x4C, sizeof pos);
    memcpy(&correction, adjusted + 0x78, sizeof correction);
    memcpy(&rotation, adjusted + 0x58, sizeof rotation);
    pos.x += correction.x; pos.y += correction.y; pos.z += correction.z;

    RR_V3 model_pos;
    const int pose_matches = rr_read(model + RR_OFF_CAM_POS, &model_pos, sizeof model_pos) &&
        hypotf(hypotf(pos.x-model_pos.x, pos.y-model_pos.y), pos.z-model_pos.z) < 8.0f;

    const DWORD now = GetTickCount();
    AcquireSRWLockShared(&g_camera_state_lock);
    const float requested_fov = g_cl_fov;
    const uint64_t target_id = g_camera_target_id;
    const RR_V3 target = g_camera_target;
    const int smooth = g_camera_smooth;
    const int locked = target_id && g_camera_target_model == model && g_camera_target_world == world &&
                       now - g_camera_target_at <= 100;
    ReleaseSRWLockShared(&g_camera_state_lock);

    unsigned blend_hint;
    memcpy(&blend_hint, adjusted + 0x94, sizeof blend_hint);
    int changed = 0, aimed = 0;
    if (requested_fov >= 10.0f && !(blend_hint & 0x40u)) {
        memcpy(adjusted, &requested_fov, sizeof requested_fov);
        changed = 1;
    }
    static uint64_t previous_brain, previous_world, previous_model, previous_target;
    static DWORD previous_at;
    static RR_Q4 previous_rotation;
    if (locked && pose_matches && !(blend_hint & 3u)) {
        const float dx = target.x-pos.x, dy = target.y-pos.y, dz = target.z-pos.z;
        const float horizontal = hypotf(dx, dz);
        if (isfinite(horizontal) && isfinite(dy) && horizontal > 0.01f) {
            const RR_Q4 goal = camera_look(atan2f(dx, dz), -atan2f(dy, horizontal));
            const DWORD elapsed = now - previous_at;
            const int continuous = target_id == previous_target && brain == previous_brain &&
                                   model == previous_model && world == previous_world && elapsed <= 100;
            rotation = camera_blend(continuous ? previous_rotation : rotation, goal, smooth,
                                    continuous ? elapsed : 8);
            const RR_Q4 rotation_correction = {0,0,0,1};
            memcpy(adjusted + 0x58, &rotation, sizeof rotation);
            memcpy(adjusted + 0x84, &rotation_correction, sizeof rotation_correction);
            const float dutch = 0.0f;
            memcpy(adjusted + 0x10, &dutch, sizeof dutch);
            changed = 1;
            aimed = 1;
        }
    }
    /* No camera/optic shake: while the trigger is held, reject the small
     * per-frame rotation jitter the recoil spring adds and drop the positional
     * shake. A real mouse movement produces a larger angle in one frame and
     * passes through untouched. */
    if (!aimed && br_get()->no_shake && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        static RR_Q4 held;
        static int have_held;
        if (have_held) {
            float dot = fabsf(held.x*rotation.x + held.y*rotation.y + held.z*rotation.z + held.w*rotation.w);
            if (dot > 1.0f) dot = 1.0f;
            float angle = 2.0f * acosf(dot);
            if (angle < 0.0061f) rotation = held;      /* ~0.35 deg */
            else held = rotation;
        } else {
            held = rotation;
            have_held = 1;
        }
        if (correction.x != 0.0f || correction.y != 0.0f || correction.z != 0.0f) {
            pos.x -= correction.x; pos.y -= correction.y; pos.z -= correction.z;
            correction = (RR_V3){0,0,0};
            memcpy(adjusted + 0x4C, &pos, sizeof pos);
            memcpy(adjusted + 0x78, &correction, sizeof correction);
        }
        memcpy(adjusted + 0x58, &rotation, sizeof rotation);
        changed = 1;
        {
            static DWORD last_log;
            static unsigned suppressed;
            ++suppressed;
            if (now - last_log > 2000) {
                last_log = now;
                if (suppressed) hklogf("no_shake: %u frames stabilised", suppressed);
            }
        }
    } else if (!aimed) {
        /* reset the hold when the trigger is released */
        static int reset_once;
        (void)reset_once;
    }
    previous_target = aimed ? target_id : 0;
    previous_model = model;
    previous_world = world;
    previous_brain = brain;
    previous_at = now;
    previous_rotation = rotation;
    if (aimed) {
        __try { camera_apply_look(rotation, world); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    push(brain, changed ? adjusted : state, method);

    RR_OUTPUT_CAMERA output = (RR_OUTPUT_CAMERA)(uintptr_t)(g_module + RR_RVA_BRAIN_OUTPUT_CAMERA);
    RR_GET_CAMERA_FOV get_fov = (RR_GET_CAMERA_FOV)(uintptr_t)(g_module + RR_RVA_CAMERA_GET_FOV);
    const uint64_t camera = output(brain, NULL);
    if (!u_is(camera, nx_join2("Cam","era")) || !PL(rr_u64(camera + 0x10))) return;
    const BR_Config* cfg = br_get();
    __try { world_lighting_frame(camera, cfg); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (BR_HAS_TRACERS(cfg)) {
        __try { capture_muzzle(world); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    fov = get_fov(camera, NULL);
    if (!(fov >= 1.0f && fov < 179.0f) || model != g_cam_obj || world != g_world) return;

    RR_CAMERA rendered = {0};
    rendered.fov = fov;
    rendered.model_source = model;
    const uint64_t transform = UNITY_FN(0x627E130u, SC_GET_REF)(camera, NULL);
    if (scene_alive(transform) && u_is(transform, "Transform")) {
        UNITY_FN(0x62D0B80u, SC_GET_POS)(&rendered.pos, transform, NULL);
        UNITY_FN(0x62D0D80u, SC_GET_COLOR)(&rendered.rot, transform, NULL);
        const RR_Q4 q = rendered.rot;
        const float norm = q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w;
        if (norm > 0.99f && norm < 1.01f &&
            isfinite(rendered.pos.x) && isfinite(rendered.pos.y) && isfinite(rendered.pos.z)) {
            rendered.right = camera_rotate(q, (RR_V3){1,0,0});
            rendered.up = camera_rotate(q, (RR_V3){0,1,0});
            rendered.fwd = camera_rotate(q, (RR_V3){0,0,1});
            rendered.valid = 1;
        }
    }
    AcquireSRWLockExclusive(&g_camera_state_lock);
    if (!rendered.valid && g_output_camera.model_source == model && g_output_camera_world == world) {
        ReleaseSRWLockExclusive(&g_camera_state_lock);
        return;
    }
    g_output_camera = rendered;
    g_output_camera_at = now;
    g_output_camera_world = world;
    ReleaseSRWLockExclusive(&g_camera_state_lock);
}

static int unity_scene_build(uint64_t* module) {
    uint32_t size;
    if (!rr_module("GameAssembly.dll", module, &size) || *module != g_module ||
        size != 0x08FDC000u) return 0;
    const uint32_t pe_header = (uint32_t)rr_i32(*module + 0x3C);
    return pe_header >= 0x40 && pe_header <= 0x1000 &&
        (uint32_t)rr_i32(*module + pe_header + 8) == 0x6AF58C69u;
}

/* Patch a verified call contained entirely inside a single aligned word. */
static int patch_scene_call(uint64_t word, unsigned offset, const unsigned char expected[8],
                            uintptr_t callback) {
    const uint64_t site = word+offset;
    unsigned char original[8];
    if (offset > 3 || !rr_read(word, original, sizeof original) ||
        memcmp(original, expected, sizeof original)) return 0;

    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const uint64_t step = info.dwAllocationGranularity;
    const uint64_t aligned = site - site % step;
    unsigned char* relay = NULL;
    for (uint64_t distance = step; distance < 0x40000000 && !relay; distance += step) {
        const uint64_t hint = aligned + distance;
        MEMORY_BASIC_INFORMATION region;
        if (VirtualQuery((void*)(uintptr_t)hint, &region, sizeof region) && region.State == MEM_FREE)
            relay = VirtualAlloc((void*)(uintptr_t)hint, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    }
    if (!relay) return 0;
    unsigned char jump[14] = { 0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    memcpy(jump + 6, &callback, sizeof callback);
    memcpy(relay, jump, sizeof jump);
    DWORD old;
    if (!VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &old) ||
        !FlushInstructionCache(GetCurrentProcess(), relay, sizeof jump)) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return 0;
    }


    const int32_t displacement = (int32_t)((int64_t)(uintptr_t)relay - (int64_t)(site + 5));
    memcpy(original + offset + 1, &displacement, sizeof displacement);
    LONG64 replacement, previous;
    memcpy(&replacement, original, sizeof replacement);
    memcpy(&previous, expected, sizeof previous);
    if (!VirtualProtect((void*)(uintptr_t)word, sizeof replacement, PAGE_EXECUTE_READWRITE, &old)) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return 0;
    }
    const LONG64 actual = InterlockedCompareExchange64((volatile LONG64*)(uintptr_t)word, replacement, previous);
    FlushInstructionCache(GetCurrentProcess(), (const void*)(uintptr_t)word, sizeof replacement);
    DWORD unused;
    VirtualProtect((void*)(uintptr_t)word, sizeof replacement, old, &unused);
    if (actual != previous) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return 0;
    }
    return 1;
}

static int install_camera_push(void) {
    static int installed;
    uint64_t module;
    if (installed) return 1;
    if (!unity_scene_build(&module)) return 0;
    static const unsigned char expected[] = {0xE8,0x83,0,0,0,0x48,0x8D,0x8F};
    installed = patch_scene_call(module+RR_RVA_BRAIN_PUSH_CALL,0,expected,(uintptr_t)camera_push);
    return installed;
}

int game_cam_track(const RR_CAMERA* cam, uint64_t target_id, RR_V3 target, int smooth) {
    if (!cam->valid || !cam->model_source || cam->model_source != g_cam_obj ||
        !isfinite(target.x) || !isfinite(target.y) || !isfinite(target.z) || !install_camera_push()) return 0;
    AcquireSRWLockExclusive(&g_camera_state_lock);
    g_camera_target = target;
    g_camera_target_id = target_id;
    g_camera_target_world = g_world;
    g_camera_smooth = smooth > 20 ? 20 : smooth;
    g_camera_target_model = cam->model_source;
    g_camera_target_at = GetTickCount();
    ReleaseSRWLockExclusive(&g_camera_state_lock);
    return 1;
}

void game_cam_clear(void) {
    AcquireSRWLockExclusive(&g_camera_state_lock);
    g_camera_target_model = 0;
    g_camera_target_id = 0;
    g_camera_target_at = 0;
    ReleaseSRWLockExclusive(&g_camera_state_lock);
}

void game_cam_render_state(RR_CAMERA* cam) {
    AcquireSRWLockShared(&g_camera_state_lock);
    if (g_output_camera.model_source && g_output_camera.model_source == cam->model_source &&
        g_output_camera_world == g_world && GetTickCount() - g_output_camera_at <= 150) {
        if (g_output_camera.valid) *cam = g_output_camera;
    }
    ReleaseSRWLockShared(&g_camera_state_lock);
}
#endif

static uint64_t cl_rot_model(void) {
    const uint64_t aim = g_aim_updater;
    if (!PL(aim) || !class_named(rr_u64(aim), "BattleAimTargetUpdater")) return 0;
    const uint64_t rot = rr_u64(aim + RR_OFF_AIM_ROT_INPUT);
    return PL(rot) && class_named(rr_u64(rot), nx_join2("Pla","yerRotationInputModel")) ? rot : 0;
}

/* The active virtual camera owns the lens the brain samples. Its pointer sits
 * on the brain as an IL2CPP interface reference, which is the object pointer. */
static uint64_t cl_vcam(void) {
    const uint64_t brain = cl_brain();
    if (!PL(brain)) return 0;
    const uint64_t vcam = rr_u64(brain + RR_OFF_BRAIN_ACTIVE_VCAM);
    float lens = 0.0f;
    if (!PL(vcam) || !rr_read(vcam + RR_OFF_VCAM_LENS, &lens, sizeof lens)) return 0;
    return (lens > 1.0f && lens < 180.0f) ? vcam : 0;
}

static void cl_apply_fov(uint64_t brain, uint64_t vcam, float degrees) {
    if (PL(brain)) rr_write(brain + RR_OFF_BRAIN_FOV, &degrees, sizeof degrees);
    if (PL(vcam)) rr_write(vcam + RR_OFF_VCAM_LENS, &degrees, sizeof degrees);
}

static int cl_cam_vec(uint32_t off, RR_V3* out) {
    const uint64_t cam = g_cam_obj;
    if (!PL(cam) || !rr_read(cam + off, out, sizeof *out)) return 0;
    return isfinite(out->x) && isfinite(out->y) && isfinite(out->z);
}

/* Engage: read the model's units and axis signs against the live camera once.
 * Everything after this is a straight error term in degrees. */
static int cl_engage(void) {
    const uint64_t rot = cl_rot_model();
    if (!rot) return 0;
    float yaw = 0.0f, pitch = 0.0f;
    RR_V3 fwd;
    if (!rr_read(rot + RR_OFF_ROTIN_YAW, &yaw, sizeof yaw) ||
        !rr_read(rot + RR_OFF_ROTIN_PITCH, &pitch, sizeof pitch) ||
        !isfinite(yaw) || !isfinite(pitch) || !cl_cam_vec(RR_OFF_CAM_FWD, &fwd)) return 0;
    const float cam_yaw = atan2f(fwd.x, fwd.z) * RR_CL_RAD2DEG;
    const float cam_pitch = asinf(fmaxf(-1.0f, fminf(1.0f, fwd.y))) * RR_CL_RAD2DEG;
    const float d_deg = fabsf(cl_wrap180(yaw - cam_yaw));
    const float d_rad = fabsf(cl_wrap180(yaw * RR_CL_RAD2DEG - cam_yaw));
    g_cl_yaw_unit = d_deg <= d_rad ? 1.0f : 1.0f / RR_CL_RAD2DEG;
    g_cl_pitch_unit = g_cl_yaw_unit;
    const float m_yaw = yaw * g_cl_yaw_unit, m_pitch = pitch * g_cl_pitch_unit;
    g_cl_yaw_sign = fabsf(cl_wrap180(m_yaw - cam_yaw)) <= fabsf(cl_wrap180(-m_yaw - cam_yaw))
                    ? 1.0f : -1.0f;
    g_cl_pitch_sign = fabsf(m_pitch - cam_pitch) <= fabsf(-m_pitch - cam_pitch) ? 1.0f : -1.0f;
    g_cl_pt_s_valid = 0;
    g_cl_rot = rot;
    return 1;
}

/* One batched read: camera eye, camera forward and the rotation pair. Field-
 * sized on purpose - a single 0x50-byte block read can run past the camera
 * object into the next page and die. */
static int cl_read_tick(uint64_t rot, RR_V3* eye, RR_V3* fwd, float* m_yaw, float* m_pitch) {
    float pair[2];
    const uint64_t cam = g_cam_obj;
    if (!PL(cam) || !PL(rot)) return 0;
    RR_RD_REQ req[3] = {
        { cam + RR_OFF_CAM_POS, (uint32_t)sizeof *eye, eye },
        { cam + RR_OFF_CAM_FWD, (uint32_t)sizeof *fwd, fwd },
        { rot + RR_OFF_ROTIN_YAW, (uint32_t)sizeof pair, pair },
    };
    if (rr_read_batch(req, 3) != 3) return 0;
    memcpy(m_yaw, &pair[0], sizeof *m_yaw);
    memcpy(m_pitch, &pair[1], sizeof *m_pitch);
    const float fl = fwd->x*fwd->x + fwd->y*fwd->y + fwd->z*fwd->z;
    return isfinite(eye->x) && isfinite(eye->y) && isfinite(eye->z) &&
           isfinite(fl) && fl > 0.81f && fl < 1.21f &&
           isfinite(*m_yaw) && isfinite(*m_pitch);
}

static DWORD WINAPI cam_lock_worker(LPVOID p) {
    (void)p;
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    const LONGLONG slot = freq.QuadPart / RR_CL_POLL_HZ;
    uint64_t rot = 0;
    unsigned tick = 0;
    for (;;) {
        const int on = InterlockedCompareExchange(&g_cl_on, 0, 0) != 0;
        const float fov = g_cl_fov;
        if (!on) {
            /* FOV alone does not need the fast window. */
            if (fov > 1.0f) { cl_apply_fov(cl_brain(), cl_vcam(), fov); Sleep(2); }
            else Sleep(10);
            continue;
        }
        LARGE_INTEGER start;
        QueryPerformanceCounter(&start);
        if (!InterlockedCompareExchange(&g_cl_engaged, 0, 0)) {
            if (!cl_engage()) { Sleep(2); continue; }
            InterlockedExchange(&g_cl_engaged, 1);
            tick = 0;
        }
        /* Respawns and scene swaps move the model; re-resolve at ~16 Hz. */
        if ((tick++ & 63u) == 0u) {
            rot = cl_rot_model();
            if (!rot || rot != g_cl_rot) { InterlockedExchange(&g_cl_engaged, 0); continue; }
        }
        RR_V3 eye, fwd;
        float m_yaw = 0.0f, m_pitch = 0.0f;
        const int live = rot && cl_read_tick(rot, &eye, &fwd, &m_yaw, &m_pitch);
        if (live) {
            const float dt = 1.0f / (float)RR_CL_POLL_HZ;
            const DWORD now = timeGetTime();
            const DWORD pt_at = g_cl_pt_at;
            /* A point nothing refreshed is a ghost: menu, focus loss or a
             * dropped target stop the feed and the lock must hold still. */
            if (pt_at && now - pt_at <= RR_CL_POINT_MAX_MS) {
                const float px = g_cl_pt[0], py = g_cl_pt[1], pz = g_cl_pt[2];
                if (g_cl_pt_s_valid) {
                    const float jx = px - g_cl_pt_s[0], jy = py - g_cl_pt_s[1], jz = pz - g_cl_pt_s[2];
                    if (jx*jx + jy*jy + jz*jz > 2.25f) g_cl_pt_s_valid = 0;
                }
                if (!g_cl_pt_s_valid) {
                    g_cl_pt_s[0] = px; g_cl_pt_s[1] = py; g_cl_pt_s[2] = pz;
                    g_cl_pt_s_valid = 1;
                } else {
                    const float blend = fminf(1.0f, dt / 0.015f);
                    g_cl_pt_s[0] += (px - g_cl_pt_s[0]) * blend;
                    g_cl_pt_s[1] += (py - g_cl_pt_s[1]) * blend;
                    g_cl_pt_s[2] += (pz - g_cl_pt_s[2]) * blend;
                }
                const float dx = g_cl_pt_s[0] - eye.x;
                const float dy = g_cl_pt_s[1] - eye.y;
                const float dz = g_cl_pt_s[2] - eye.z;
                const float rlen = sqrtf(dx*dx + dy*dy + dz*dz);
                if (rlen > 0.05f) {
                    const float cam_yaw = atan2f(fwd.x, fwd.z) * RR_CL_RAD2DEG;
                    const float cam_pitch = asinf(fmaxf(-1.0f, fminf(1.0f, fwd.y))) * RR_CL_RAD2DEG;
                    const float des_yaw = atan2f(dx, dz) * RR_CL_RAD2DEG;
                    const float des_pitch = asinf(fmaxf(-1.0f, fminf(1.0f, dy / rlen))) * RR_CL_RAD2DEG;
                    const float err_yaw = cl_wrap180(des_yaw - cam_yaw);
                    const float err_pitch = des_pitch - cam_pitch;
                    const float alpha = g_cl_smooth <= 0.5f ? 1.0f
                        : fminf(1.0f, dt / (RR_CL_TAU_S + 0.045f * g_cl_smooth));
                    const float step_yaw = err_yaw * alpha, step_pitch = err_pitch * alpha;
                    if (fabsf(step_yaw) > 0.01f || fabsf(step_pitch) > 0.01f) {
                        const float limit = 89.0f * g_cl_pitch_unit;
                        float yaw_out = m_yaw + g_cl_yaw_sign * step_yaw * g_cl_yaw_unit;
                        float pitch_out = m_pitch + g_cl_pitch_sign * step_pitch * g_cl_pitch_unit;
                        if (pitch_out > limit) pitch_out = limit;
                        else if (pitch_out < -limit) pitch_out = -limit;
                        if (isfinite(yaw_out) && isfinite(pitch_out)) {
                            rr_write(rot + RR_OFF_ROTIN_YAW, &yaw_out, sizeof yaw_out);
                            rr_write(rot + RR_OFF_ROTIN_PITCH, &pitch_out, sizeof pitch_out);
                        }
                    }
                }
            }
        }
        if (fov > 1.0f) cl_apply_fov(cl_brain(), cl_vcam(), fov);
        for (;;) {
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            if (now.QuadPart - start.QuadPart >= slot) break;
            Sleep(0);
        }
    }
    return 0;
}

static void cam_lock_start(void) {
    if (InterlockedCompareExchange(&g_cl_thread, 1, 0) != 0) return;
    HANDLE th = rr_thread_start(cam_lock_worker, NULL);
    if (th) CloseHandle(th);
    else InterlockedExchange(&g_cl_thread, 0);
}

void game_cam_lock(int on, RR_V3 target, float smooth) {
    if (!on) {
        InterlockedExchange(&g_cl_on, 0);
        InterlockedExchange(&g_cl_engaged, 0);
        g_cl_pt_s_valid = 0;
        g_cl_pt_at = 0;
        return;
    }
    if (!isfinite(target.x) || !isfinite(target.y) || !isfinite(target.z)) return;
    g_cl_pt[0] = target.x;
    g_cl_pt[1] = target.y;
    g_cl_pt[2] = target.z;
    /* Publish the feed time last: the worker treats an old stamp as a dead
     * target and stops steering, so anything that stops calling this cannot
     * drag the view at a ghost. */
    g_cl_pt_at = timeGetTime();
    /* 0 means instant: no slew, no smoothing, absolute write per tick. */
    g_cl_smooth = (isfinite(smooth) && smooth > 0.0f) ? smooth : 0.0f;
    InterlockedExchange(&g_cl_on, 1);
    cam_lock_start();
}

void game_cam_fov(float degrees) {
#ifdef RR_INTERNAL
    const float requested = (isfinite(degrees) && degrees >= 10.0f) ? fminf(degrees, 160.0f) : 0.0f;
    static int attempted;
    const BR_Config* cfg = br_get();
    if ((requested || cfg->world_sun || cfg->world_sky_glow || cfg->world_fog_custom ||
         cfg->world_fog_off || cfg->world_sky_off || cfg->world_sky_color ||
         BR_HAS_TRACERS(cfg) || cfg->enabled || cfg->tung_tung_model) &&
        !attempted && g_module) {
        attempted = install_camera_push() ? 1 : -1;
        if (attempted < 0) rr_int_log("cam > current GameAssembly layout did not match the scene hooks");
    }
    AcquireSRWLockExclusive(&g_camera_state_lock);
    g_cl_fov = requested;
    ReleaseSRWLockExclusive(&g_camera_state_lock);
#else
    g_cl_fov = (isfinite(degrees) && degrees > 1.0f) ? degrees : 0.0f;
    if (g_cl_fov > 1.0f) cam_lock_start();
#endif
}


/* Init. */
/* Diagnostic-only bootstrap: identify the character class from the live
 * UnityEntry roster instead of doing a full class discovery scan. */
int game_pose_diag_init(uint64_t world_hint) {
    ENTRY_ROOTS roots;
    if (!entry_roots(&roots)) {
        memset(&roots,0,sizeof(roots));
        if (!u_is(world_hint,"WorldEntitiesModel")) return 0;
        roots.world=world_hint;
    }
    uint64_t entries=0; int n=0, stride=0;
    uint64_t dict=rr_u64(roots.world + RR_OFF_WEM_BATTLE_CHARS);
    if (!u_dict(dict,&n,&entries,&stride) || stride!=0x18 || n<1 || n>4096) return 0;
    for (int i=0;i<n;++i) {
        uint64_t obj=rr_u64(entries+(uint64_t)i*stride+0x10);
        if (u_is(obj,"BattleCharacterModel")) { g_k_char=u_klass(obj); break; }
    }
    if (!g_k_char) return 0;
    g_world=roots.world; g_k_world=u_klass(roots.world); g_battle=roots.battle;g_battle_model=roots.battle_model;
    g_views_updater=roots.views;
    g_cam_obj=roots.camera; g_k_cam=roots.camera?u_klass(roots.camera):0;
    if (!g_cs_ready) { InitializeCriticalSection(&g_cache_cs); g_cs_ready=1; }
    xf_pool_init();
    find_heap_regions();
    instance_scan(g_inst_lo,g_inst_hi);
    if (InterlockedCompareExchange(&g_worker_started,1,0)==0) {
        HANDLE worker=rr_thread_start(scan_worker,NULL);
        if (worker) CloseHandle(worker); else InterlockedExchange(&g_worker_started,0);
    }
    return 1;
}
static int game_init_impl(void) {
    uint32_t size = 0;
    game_phase_set(GAME_PHASE_INIT_MODULE);
    if (!rr_module("GameAssembly.dll", &g_module, &size)) {
        set_status("GameAssembly.dll not found");
        game_phase_set(GAME_PHASE_IDLE);
        return 0;
    }
    game_phase_set(GAME_PHASE_INIT_RUNTIME);
    runtime_load();
    chain_load("robrun_chain.txt");

    /* A persisted class pointer is valid only inside the process that wrote
     * it. After a game restart the same address belongs to other data, so a
     * stale cache silently poisons every scan (live 2026-12-12: overlay
     * loaded k=0x1BAE1F9CC60 from the previous process and the world never
     * resolved). Validate the name and drop what does not match. */
    if (g_k_char && !class_named(g_k_char, "BattleCharacterModel")) g_k_char = 0;
    if (g_k_world && !class_named(g_k_world, "WorldEntitiesModel")) g_k_world = 0;
    if (g_k_cam && !class_named(g_k_cam, nx_join2("BattleC","ameraModel"))) g_k_cam = 0;
    dlog("[init] cached char=%llx world=%llx cam=%llx",
         (unsigned long long)g_k_char, (unsigned long long)g_k_world, (unsigned long long)g_k_cam);

    if (!g_cs_ready) { InitializeCriticalSection(&g_cache_cs); g_cs_ready = 1; }
    xf_pool_init();

    /* Dynamic discovery: nothing from the previous process is trusted.
     * The region list must exist before class discovery: collect_hits walks it
     * and finds nothing on an empty list. */
    game_phase_set(GAME_PHASE_INIT_CLASSES);
    /* The VAD walk is the most expensive step in init (tens of seconds on this
     * build, minutes when a 1.4 TB reservation is probed). The anchor chain
     * reads the manager and the roster directly and needs no heap list, so the
     * enumeration is deferred until the world class is actually missing. */
    /* The GOM anchor and the roster dictionary need no region list. Walking
     * the 1.2 TB VAD here blocked every fresh attach for minutes and produced
     * the "No game" pill after a game restart. The worker builds regions only
     * when the view/fallback path asks for them. */
    dlog("[init] heap regions deferred");
    /* Class pointers live inside the target process: when the pid changes
     * they are stale by definition. Drop them here - and only here - so a
     * reattach to the same process keeps them (game_reattach_reset no longer
     * clears them) while a new game process cannot inherit dead pointers. */
    static uint32_t classes_pid;
    /* The runtime cache records the pid that wrote it. Re-attaching to the
     * SAME game process (late injection, overlay restart) can keep the classes
     * and the saved world: they were just name-validated above. The old
     * unconditional reset dropped a valid world whenever the player injected
     * after loading in, and the fresh discovery then sat at world=0. */
    if (classes_pid != g_rr_pid && (g_saved_pid != g_rr_pid || !g_saved_pid)) {
        classes_pid = g_rr_pid;
        g_k_char = 0;
        g_k_cam = 0;
        g_k_world = 0;
        g_k_battle = 0;
    } else {
        classes_pid = g_rr_pid;
    }
    /* Seed the anchor classes straight from GameAssembly metadata-usage slots
     * (live-verified 2026-12-08: BattleCharacterModel slot rva 0x8223120 -> a
     * class whose name reads back correctly). The slots live in the module
     * image, which stays readable even when the metadata mapping degrades and
     * the name scans go blind, so this replaces the blind name scan for the
     * FIRST resolution. Per-object validation later adopts the runtime-copy
     * class actually carried by instances (fill_entry / cache_from_world),
     * which is what the name scan used to provide. Unpopulated slots (menu)
     * read 0 or a raw metadata index and fail the token check, leaving the
     * scan path unchanged. */
    if (!PL(g_module)) {
        uint32_t msz = 0; uint64_t mbase = 0;
        if (rr_module("GameAssembly.dll", &mbase, &msz)) { g_module = mbase; g_module_size = msz; }
    }
    if (PL(g_module)) {
        if (!PL(g_k_char)) {
            uint64_t k = rr_u64(g_module + RR_SF_BATTLECHARACTERMODEL);
            if (class_token_any(k)) { class_token_learn("BattleCharacterModel", k); g_k_char = k; }
        }
        if (!PL(g_k_cam)) {
            uint64_t k = rr_u64(g_module + RR_SF_BATTLECAMERAMODEL);
            if (class_token_any(k)) { class_token_learn(nx_join2("BattleC","ameraModel"), k); g_k_cam = k; }
        }
        if (!PL(g_k_world)) {
            uint64_t k = rr_u64(g_module + RR_SF_WORLDENTITIESMODEL);
            if (class_token_any(k)) { class_token_learn("WorldEntitiesModel", k); g_k_world = k; }
        }
    }
    if (!g_k_char || !class_named(g_k_char, "BattleCharacterModel"))
        g_k_char = 0;
    /* World seeded => the chain anchors in milliseconds; the blind sweeps
     * below are what made discovery churn for minutes. */
    if (!g_k_char && !PL(g_k_world)) g_k_char = resolve_class("BattleCharacterModel");
    if (!g_k_char && !PL(g_k_world)) {
        /* Name discovery is blind once the metadata mapping degrades (hours-
         * long sessions). Do not give up on the roster: the usage-slot chain
         * can still anchor the world without any name string, and the first
         * roster entry adopts g_k_char by token in fill_entry. */
        set_status("BattleCharacterModel name scan blind - using usage-slot chain [%s]", g_dbg);
        if (InterlockedCompareExchange(&g_worker_started, 1, 0) == 0) {
            if (!g_views_ready_event) g_views_ready_event = CreateEventW(NULL, FALSE, FALSE, NULL);
            HANDLE worker = rr_thread_start(scan_worker, NULL);
            if (worker) CloseHandle(worker);
            else InterlockedExchange(&g_worker_started, 0);
        }
    }
    if (!g_k_cam || !class_named(g_k_cam, nx_join2("BattleC","ameraModel"))) g_k_cam = 0;
    if (!g_k_cam && !PL(g_k_world)) g_k_cam = resolve_camera_class(nx_join2("BattleC","ameraModel"));

    /* The scene-level battle container is not used for roster reads. Avoid
     * scanning the entire process for it during every initialization. */
    game_phase_set(GAME_PHASE_INIT_ENTRY);
    ENTRY_ROOTS roots;
    if (entry_roots(&roots)) {
        g_world = roots.world;
        g_k_world = u_klass(roots.world);
        g_battle = roots.battle;
        g_battle_model = roots.battle_model;
        g_views_updater = roots.views;
        if (roots.camera) g_cam_obj = roots.camera;
    }
    if (g_k_world && !class_named(g_k_world, "WorldEntitiesModel")) g_k_world = 0;
    if (!g_k_world) g_k_world = resolve_world_class();
    /* The view dictionary is process-local but stable for one game session.
     * Reuse a cached updater only after the full class/battle validation. */
    if (!PL(g_views_updater) && PL(g_saved_views) && PL(g_battle) &&
        views_updater_valid(g_saved_views, g_battle))
        g_views_updater = g_saved_views;

    /* A heap-wide sweep stalls the title for tens of seconds, which reads as a
     * freeze right after injection. With a live world the roster is cheap, so
     * only fall back to sweeping after the scene walk has failed repeatedly. */
    int n = 0;
    const LONG tries = InterlockedIncrement(&g_init_tries);
    if (PL(g_world) || PL(g_battle) || tries > 8) {
        if (g_k_world && !PL(g_world) && g_saved_pid == g_rr_pid &&
            PL(g_saved_world) && rr_u64(g_saved_world) == g_k_world)
            g_world = g_saved_world;
        if (!PL(g_world) && g_k_world) g_world = find_world_instance();
        game_phase_set(GAME_PHASE_INIT_SCAN);
        n = instance_scan(g_inst_lo, g_inst_hi);
        g_last_scan = GetTickCount();
    }
    if (n > 0 && (!g_cam_obj || !camera_validate(g_cam_obj))) {
        game_phase_set(GAME_PHASE_CAMERA_SCAN);
        g_cam_obj = find_camera_scan();
    }
    runtime_save();

    if (InterlockedCompareExchange(&g_worker_started, 1, 0) == 0) {
        if (!g_views_ready_event) g_views_ready_event = CreateEventW(NULL, FALSE, FALSE, NULL);
        HANDLE worker = rr_thread_start(scan_worker, NULL);
        if (worker) CloseHandle(worker);
        else InterlockedExchange(&g_worker_started, 0);
    }
    /* Most diagnostic fields first: the menu column clips the tail. */
    /* Entity counts per category are what tells a reader whether the world
     * dictionary walk is producing anything at all.
     */
    set_status("ros=%ld wf=%ld bf=%ld st=%ld hits=%ld scan=%d wm=%ld w=%llx k=%llx reg=%d cam=%s "
               "markers=%d loot=%d/%d veh=%d",
               (long)g_diag_roster, (long)g_diag_wf, (long)g_diag_bf, (long)g_diag_stage,
               (long)g_diag_hits, n, (long)InterlockedCompareExchange(&g_world_misses, 0, 0),
               (unsigned long long)g_world,
               (unsigned long long)g_k_world, g_nregions,
               camera_near_local(g_cam_obj) == 1 ? "model" : "local",
               g_nworld_markers, g_nloot[0], g_nloot[1], g_ncache);
    game_phase_set(GAME_PHASE_IDLE);
    return n > 0;
}

int game_discovery_active(void) { return InterlockedCompareExchange(&g_worker_started, 0, 0) != 0; }
void game_request_rescan(void) { InterlockedExchange(&g_rescan_req, 1); }
unsigned game_world_generation(void) { return world_gen(); }

/* True once the scene worker holds a live world with at least one roster
 * entry. The init retry sleeps on this instead of a fixed interval, so a
 * join is picked up within half a second of the roster appearing. */
int game_roster_ready(void) {
    if (!PL(g_world) && !PL(g_battle)) return 0;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    const int n = g_ncache;
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    return n > 0;
}

#ifdef RR_PORT_DIAGNOSTICS
int game_is_aiming(void) {
    uint64_t local = 0, world = g_world;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    for (int i = 0; i < g_ncache; ++i) if (g_cache[i].local) { local = g_cache[i].obj; break; }
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    if (!PL(world) || !PL(local) || rr_u64(world) != g_k_world || rr_u64(local) != g_k_char) return 0;
    uint64_t priv = rr_u64(local + 0x10);
    if (!PL(priv) || !class_named(rr_u64(priv), "BattleCharacterPrivateModel")) return 0;
    uint64_t aiming = rr_u64(priv + 0x1F0);
    if (!PL(aiming) || !class_named(rr_u64(aiming), "AimingModel")) return 0;
    uint64_t data = rr_u64(aiming + 0x10);
    if (!PL(data) || !class_named(rr_u64(data), "BoolData")) return 0;
    uint8_t value = 0;
    return rr_read(data + 0x18, &value, 1) && value == 1 && world == g_world;
}

int game_shot_event(void) {
    static RR_THREAD_LOCAL uint64_t cached_world, cached_local, cached_event;
    static RR_THREAD_LOCAL DWORD validated_at;
    uint64_t local=0, world=g_world;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    for (int i=0;i<g_ncache;++i) if (g_cache[i].local) { local=g_cache[i].obj; break; }
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    if (!PL(world) || !PL(local)) { cached_event=0; return -1; }
    DWORD now=GetTickCount();
    if (!PL(cached_event) || cached_world!=world || cached_local!=local || now-validated_at>=100) {
        cached_event=0;
        if (rr_u64(world)!=g_k_world || rr_u64(local)!=g_k_char) return -1;
        uint64_t priv=rr_u64(local+0x10);
        if (!PL(priv) || !class_named(rr_u64(priv),"BattleCharacterPrivateModel")) return -1;
        uint64_t event=rr_u64(priv+0x18);
        if (!PL(event) || !class_named(rr_u64(event),"EventModel") || world!=g_world) return -1;
        cached_world=world; cached_local=local; cached_event=event; validated_at=now;
    }
    uint8_t invoked=0;
    if (!rr_read(cached_event+0x10,&invoked,1) || invoked>1 || world!=g_world) { cached_event=0; return -1; }
    return invoked ? 1 : 0;
}


#endif
/* This is an inference, not replicated hidden state. Keep it bounded and
 * world-scoped so a disconnect cannot create a permanent ghost. */
typedef struct {
    int used, id, near_object, seen;
    int object_id, voice_candidate;
    uint64_t identity;
    DWORD last_seen, last_near_check, last_near;
    RR_V3 object_pos;
    RR_V3 object_anchor;
    unsigned relationships;
    char name[RR_NAME_MAX], role[20], weapon[20];
} HIDE_GUESS;
static HIDE_GUESS g_hide_guesses[RR_MAX_PLAYERS];
static uint64_t g_guess_world;

static int update_hide_guesses(RR_PLAYER* out, int count, int max, uint64_t world,
                               const HIDE_OBJECT* objects, int nobjects, DWORD now) {
    if (!world || g_guess_world != world) {
        memset(g_hide_guesses, 0, sizeof(g_hide_guesses));
        g_guess_world = world;
    }
    if (!world) return count;
    int have_local = 0;
    for (int i = 0; i < count; ++i) if (out[i].valid && out[i].local == RR_LOCAL_CONFIRMED) have_local = 1;
    if (!have_local) return count;
    for (int j = 0; j < RR_MAX_PLAYERS; ++j) g_hide_guesses[j].seen = 0;
    for (int i = 0; i < count; ++i) {
        RR_PLAYER* p = &out[i];
        if (!p->valid || p->local || p->is_loot || p->is_vehicle || p->id <= 0) continue;
        HIDE_GUESS* slot = NULL; HIDE_GUESS* free_slot = NULL;
        for (int j = 0; j < RR_MAX_PLAYERS; ++j) {
            HIDE_GUESS* g = &g_hide_guesses[j];
            if (g->used && g->id == p->id) { slot = g; break; }
            if (!free_slot && (!g->used || now - g->last_seen > 60000)) free_slot = g;
        }
        if (!slot) { if (!free_slot) continue; slot = free_slot; memset(slot, 0, sizeof(*slot)); slot->used = 1; slot->id = p->id; }
        slot->seen = 1; slot->last_seen = now; slot->relationships = p->relationships;
        snprintf(slot->name, sizeof(slot->name), "%s", p->name);
        snprintf(slot->role, sizeof(slot->role), "%s", p->role);
        snprintf(slot->weapon, sizeof(slot->weapon), "%s", p->weapon);
        if (p->hidden_in_object || p->inveh) { slot->near_object = 0; continue; }
        if (!slot->last_near_check || now - slot->last_near_check >= 200) {
            slot->last_near_check = now; slot->near_object = 0; float closest = 4.0f;
            for (int j = 0; j < nobjects; ++j) {
                RR_V3 interaction=objects[j].has_interaction?objects[j].anchor:objects[j].pos;
                float dx = p->pos.x - interaction.x, dz = p->pos.z - interaction.z;
                float dy = fabsf(p->pos.y - objects[j].pos.y), d2 = dx*dx + dz*dz;
                if (dy <= 2.5f && d2 <= closest) {
                    closest = d2; slot->near_object = 1; slot->object_pos = objects[j].pos;
                    slot->object_id=objects[j].id;slot->object_anchor=objects[j].anchor;
                }
            }
            if (slot->near_object) slot->last_near = now;
        }
    }
    /* Retire old slot histories, but never publish a player row from one.
     * A parked voice slot produced a floating "player who does not exist"
     * card at the hide object, which is worse than losing a hidden marker the
     * current roster no longer contains. */
    for (int j = 0; j < RR_MAX_PLAYERS; ++j) {
        HIDE_GUESS* g = &g_hide_guesses[j];
        if (g->used && !g->seen && now - g->last_seen > 12000)
            memset(g, 0, sizeof(*g));
    }
    return count;
}

/* Slot membership survives streamed-out character models. Account identity
 * prevents a recycled slot from inheriting the previous player's guess. */
static int apply_hide_signals(RR_PLAYER* out,int count,int max,uint64_t world,
                              const RR_HIDE_SLOT* slots,int nslots,int slots_known,
                              const HIDE_OBJECT* objects,int nobjects) {
    if(g_guess_world!=world){memset(g_hide_guesses,0,sizeof(g_hide_guesses));g_guess_world=world;}
    if(!slots_known)return count;
    int local_id=-1;
    for(int i=0;i<count;++i)if(out[i].valid&&out[i].local==RR_LOCAL_CONFIRMED)local_id=out[i].id;
    for(int j=0;j<RR_MAX_PLAYERS;++j) {
        HIDE_GUESS* g=&g_hide_guesses[j];if(!g->used)continue;
        const RR_HIDE_SLOT* slot=NULL;
        for(int s=0;s<nslots;++s)if(slots[s].id==g->id){slot=&slots[s];break;}
        if(!slot||(g->identity&&slot->identity&&g->identity!=slot->identity)) {memset(g,0,sizeof(*g));continue;}
        if(slot->identity)g->identity=slot->identity;
        /* A default -1 alone has not been validated as an absence signal.
           Only clear a voice candidate after observing its positive->-1. */
        if(g->voice_candidate&&slot->voice_known&&slot->voice_hide_id==-1) {
            g->near_object=0;g->voice_candidate=0;
        }
    }
    if(local_id<0)return count;
    DWORD now = GetTickCount();
    for(int s=0;s<nslots;++s) {
        const RR_HIDE_SLOT* slot=&slots[s];
        if(slot->id==local_id||!slot->voice_known||slot->voice_hide_id<0)continue;
        const HIDE_OBJECT* object=NULL;
        for(int o=0;o<nobjects;++o)if(objects[o].id==slot->voice_hide_id){object=&objects[o];break;}
        if(!object)continue;
        int confirmed=object->occupant_known&&object->occupant==slot->id;
        if(object->occupant_known&&object->occupant>=0&&!confirmed)continue;
        RR_PLAYER* p=NULL;
        for(int i=0;i<count;++i)if(out[i].valid&&!out[i].is_vehicle&&!out[i].is_loot&&out[i].id==slot->id){p=&out[i];break;}
        HIDE_GUESS* history=NULL;
        for(int j=0;j<RR_MAX_PLAYERS;++j)if(g_hide_guesses[j].used&&g_hide_guesses[j].id==slot->id){history=&g_hide_guesses[j];break;}
        if(p&&(p->hidden_in_object==1||!confirmed)) {
            if(p->hidden_in_object==2&&history){history->voice_candidate=1;history->identity=slot->identity;}
            continue;
        }
        if(!p) {
            /* No current roster row means no body. Keep the history warm for
             * a confirmed occupant, but never synthesize a card: these were
             * the id-only "players who do not exist" markers. */
            if(history) {
                history->voice_candidate=1;
                history->identity=slot->identity;
            }
            continue;
        }
        p->valid=1;p->hidden_in_object=confirmed?1:2;p->pos=object->pos;p->head=object->anchor;
        p->cham_valid=0;p->nbones=0;p->mesh_bones=0;p->full_rig=0;
        if(history){history->voice_candidate=1;history->identity=slot->identity;}
    }
    return count;
}

/* Party membership for the local player, refreshed about once a second.
 * Parties keeps entity id -> PartyModel in one dictionary, so the local entry
 * identifies the squad and every other key pointing at the same PartyModel is
 * a teammate. Both lookups are class-checked; a failed walk leaves the list
 * empty and the team check simply does not filter. */
#define RR_PARTY_MAX 16

typedef struct {
    uint64_t world;
    int32_t  local;
    DWORD    at;
    int      n;
    int32_t  ids[RR_PARTY_MAX];
} PARTY_CACHE;

static PARTY_CACHE g_party;

static void party_refresh(uint64_t world, int32_t local_id) {
    const DWORD now = GetTickCount();
    if (world == g_party.world && local_id == g_party.local &&
        now - g_party.at < 1000) return;
    g_party.world = world;
    g_party.local = local_id;
    g_party.at = now;
    g_party.n = 0;
    if (!PL(world) || !local_id) return;

    const uint64_t veh = rr_u64(world + RR_OFF_WORLD_VEHICLES);
    if (!u_is(veh, "VehiclesWorldModel")) return;
    const uint64_t parties = rr_u64(veh + RR_OFF_VWORLD_PARTIES);
    if (!u_is(parties, "Parties")) return;
    const uint64_t dict = rr_u64(parties + RR_OFF_PARTIES_BY_ENTITY);
    int n = 0, stride = 0;
    uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n > 4096 || stride != 0x18) return;

    uint64_t mine = 0;
    for (int i = 0; i < n && !mine; ++i) {
        uint8_t e[0x18];
        int32_t key;
        uint64_t pm;
        if (!rr_read(entries + (uint64_t)i * 0x18, e, sizeof e)) continue;
        memcpy(&key, e + 8, sizeof key);
        memcpy(&pm, e + 0x10, sizeof pm);
        if (key == local_id && u_is(pm, "PartyModel")) mine = pm;
    }
    if (!mine) return;
    for (int i = 0; i < n && g_party.n < RR_PARTY_MAX; ++i) {
        uint8_t e[0x18];
        int32_t key;
        uint64_t pm;
        if (!rr_read(entries + (uint64_t)i * 0x18, e, sizeof e)) continue;
        memcpy(&key, e + 8, sizeof key);
        memcpy(&pm, e + 0x10, sizeof pm);
        if (key != local_id && pm == mine) g_party.ids[g_party.n++] = key;
    }
}

static int party_has(int32_t id) {
    for (int i = 0; i < g_party.n; ++i)
        if (g_party.ids[i] == id) return 1;
    return 0;
}

/* Never hand an untrusted game string to CRT %s: a missing terminator made
 * snprintf walk past the row and fault inside the CRT errno/output path. */
static void copy_bounded(char* dst, size_t n, const char* src) {
    if (!dst || !n) return;
    if (!src) { dst[0] = 0; return; }
    size_t i = 0;
    while (i + 1 < n && src[i]) { dst[i] = src[i]; ++i; }
    dst[i] = 0;
}
static int snapshot_read_impl(RR_PLAYER* out, int max, RR_CAMERA* cam) {
    if (!out || max <= 0) return 0;
    BR_Config* cfg = br_get();

    /* Published snapshot: copied under the lock so the scan worker can swap in
     * a new roster without the read thread ever seeing a half-written entry. */
    static ENT_CACHE snap[RR_MAX_PLAYERS];
    static VEH_CACHE vsnap[RR_MAX_VEHICLES];
    static LOOT_CACHE lsnap[2 * RR_MAX_LOOT + RR_MAX_WORLD_MARKERS];
    static HIDE_OBJECT hide_snap[RR_MAX_HIDE_OBJECTS];
    static RR_HIDE_SLOT hide_slots[RR_MAX_PLAYERS];
    int nl = 0;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    /* Capture the generation BEFORE copying rows: publish_cache stamps rows
     * with a new generation under this same lock, so rows and the count are
     * always consistent here. Capturing it after the copy let a concurrent
     * publish reject every just-copied row for one frame — the roster
     * flickered to 0 during scene churn ("0 players" + markers vanish). */
    const unsigned roster_gen = g_roster_gen;
    int n = g_ncache < max ? g_ncache : max;
    if (n > 0) memcpy(snap, g_cache, sizeof(ENT_CACHE) * (size_t)n);
    /* The roster is published by the scan worker, which is also the thread that
     * notices a world swap. Between those two moments the cached rows still
     * point into the unloaded scene, so the generation - not the class pointer -
     * decides whether a row may be read at all. */
    int fresh = 0;
    for (int i = 0; i < n; ++i) {
        if (snap[i].gen < roster_gen) continue;   /* stale: pre-world-swap row */
        if (fresh != i) snap[fresh] = snap[i];
        ++fresh;
    }
    n = fresh;
    /* BattleEntitiesModel can retain a simulated character that the world
     * dictionary has already dropped (or never published). Append those
     * missing sims so a visible body is not left with no ESP row. */
    for (int i = 0; i < g_nsim_pair && n < max; ++i) {
        uint64_t sim = g_sim_pair[i].sim;
        if (!PL(sim)) continue;
        int seen = 0;
        for (int j = 0; j < n; ++j) if (snap[j].obj == sim) { seen = 1; break; }
        if (seen) continue;
        fill_entry(&snap[n], sim, roster_gen);
        if (snap[n].obj == sim) ++n;
    }
    uint64_t vehicle_world = g_world;
    unsigned vehicle_generation = g_vehicle_generation;
    int want_vehicles = cfg->show_vehicle_markers;
#ifndef RR_INTERNAL
    want_vehicles |= cfg->vehicle_chams;
#endif
#ifdef RR_PORT_DIAGNOSTICS
    want_vehicles |= cfg->show_vehicles;
#endif
    /* The scan worker refreshes vehicles on its own cadence. The first card
     * otherwise appears seconds after injection; warm the cache once while the
     * renderer has no vehicles yet. */
    if (want_vehicles && g_nvehicles == 0 && PL(g_world)) {
        static DWORD last_warm;
        DWORD warm_now = GetTickCount();
        if (!last_warm || warm_now - last_warm >= 1000) {
            last_warm = warm_now;
            cache_vehicles();
        }
    }
    int nv = want_vehicles && g_vehicle_world == vehicle_world ? g_nvehicles : 0;
    if (nv > RR_MAX_VEHICLES) nv = RR_MAX_VEHICLES;   /* stale count overflowed vsnap */
    if (nv > 0) memcpy(vsnap, g_vehicles, sizeof(VEH_CACHE) * (size_t)nv);
    uint64_t loot_world = g_world;
    DWORD now = GetTickCount();
    int hide_fresh=g_hide_world==g_world&&now-g_hide_stamp<1500;
    int nhide = hide_fresh ? g_nhide_objects : 0;
    if (nhide > RR_MAX_HIDE_OBJECTS) nhide = RR_MAX_HIDE_OBJECTS;
    if (nhide > 0) memcpy(hide_snap, g_hide_objects, sizeof(hide_snap[0]) * (size_t)nhide);
    int hide_slots_known=hide_fresh&&g_hide_snapshot.slots_known;
    int nhide_slots=hide_slots_known?g_hide_snapshot.nslots:0;
    if (nhide_slots > RR_MAX_PLAYERS) nhide_slots = RR_MAX_PLAYERS;
    if(nhide_slots>0)memcpy(hide_slots,g_hide_snapshot.slots,sizeof(hide_slots[0])*(size_t)nhide_slots);
    const int loot_enabled[] = { cfg->show_loot, cfg->show_loot_nodes };
    for (int slot = 0; slot < 2; ++slot) {
        if (!loot_enabled[slot] || g_loot_world[slot] != loot_world || now - g_loot_stamp[slot] >= 5000) continue;
        int count = g_nloot[slot];
        const int lcap = (int)(sizeof lsnap / sizeof lsnap[0]);
        if (count > RR_MAX_LOOT) count = RR_MAX_LOOT;
        if (count > lcap - nl) count = lcap - nl;
        if (count > 0) memcpy(lsnap + nl, g_loot[slot], sizeof(LOOT_CACHE) * (size_t)count);
        nl += count;
    }
    if (g_markers_world == loot_world && now - g_markers_stamp < 5000) {
        const int lcap = (int)(sizeof lsnap / sizeof lsnap[0]);
        int mc = g_nworld_markers;
        if (mc > RR_MAX_WORLD_MARKERS) mc = RR_MAX_WORLD_MARKERS;
        if (mc > lcap - nl) mc = lcap - nl;
        if (mc > 0) memcpy(lsnap + nl, g_world_markers, sizeof(LOOT_CACHE) * (size_t)mc);
        nl += mc;
    }
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);

    RR_CAMERA camv;
    memset(&camv, 0, sizeof(camv));

    DWORD tnow = GetTickCount();
    DWORD pose_now = timeGetTime();

    const ENT_CACHE* local = NULL;
    for (int i = 0; i < n; ++i) {
        if (snap[i].local) { local = &snap[i]; break; }
    }
    int local_is_police = local && strcmp(local->role, "cop") == 0;
    const char* local_clan = local ? local->clan_tag : "";
    party_refresh(vehicle_world, local ? local->id : 0);

    int written = 0;
    /* Batch the per-entity transform reads: one driver round-trip for the
     * whole roster instead of n serial rr_read() calls — the single largest
     * per-frame cost with a full roster. Rows the batch missed fall back to
     * the serial read inside the loop, so a batch failure only costs the
     * old path, never correctness. */
    static float fbuf[RR_MAX_PLAYERS][6];
    static int batch_ok[RR_MAX_PLAYERS];
    {
        RR_RD_REQ reqs[RR_MAX_PLAYERS];
        int nreq = 0;
        memset(batch_ok, 0, sizeof(int) * (size_t)(n > 0 ? n : 1));
        for (int i = 0; i < n; ++i) {
            if (snap[i].hidden_in_object || !PL(snap[i].tr)) continue;
            /* Poison the row: rr_read_batch leaves FAILED items' dst
             * untouched, and a zeroed buffer would read as a valid (0,0,0)
             * position. NaN marks "not delivered" unambiguously. */
            for (int k = 0; k < 6; ++k) fbuf[i][k] = NAN;
            reqs[nreq].addr = snap[i].tr + RR_OFF_CTM_X;
            reqs[nreq].size = TR_READ_LEN;
            reqs[nreq].dst = fbuf[i];        /* indexed by roster row, not req */
            ++nreq;
        }
        if (nreq) (void)rr_read_batch(reqs, nreq);
        /* Mark the rows the batch actually filled; the rest fall back to the
         * serial read inside the loop. rr_read_batch only copies successful
         * items and leaves failed dst buffers untouched, so a row is "ok"
         * only when its bytes arrived. */
        for (int i = 0; i < n; ++i) {
            if (snap[i].hidden_in_object || !PL(snap[i].tr)) continue;
            const float* v = fbuf[i];
            if (isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]) &&
                fabsf(v[0]) <= 500000.0f && fabsf(v[1]) <= 500000.0f && fabsf(v[2]) <= 500000.0f)
                batch_ok[i] = 1;
        }
    }
    for (int i = 0; i < n && written < max; i++) {
        float f[6] = {0};
        if (snap[i].hidden_in_object) {
            f[0] = snap[i].hidden_pos.x; f[1] = snap[i].hidden_pos.y; f[2] = snap[i].hidden_pos.z;
        } else if (batch_ok[i]) {
            memcpy(f, fbuf[i], sizeof f);
        } else if (!rr_read(snap[i].tr + RR_OFF_CTM_X, f, TR_READ_LEN)) continue;
        if (!isfinite(f[0]) || !isfinite(f[1]) || !isfinite(f[2])) continue;
        if (fabsf(f[0]) > 500000.0f || fabsf(f[1]) > 500000.0f || fabsf(f[2]) > 500000.0f) continue;

        /* velocity from the previous sample, smoothed; resets on teleports */
        MOTION* m = motion_slot(snap[i].obj);
        m->t = tnow;
        m->ok = 1;
        RR_V3 sampled_pos = { f[0], f[1], f[2] };

        RR_PLAYER* p = &out[written];
        memset(p, 0, sizeof(*p));
        p->addr = snap[i].obj;
        p->id = snap[i].id;
        p->vel = track_velocity(snap[i].obj, sampled_pos, tnow);
        p->vel_at = tnow;
        if (snap[i].cham_ready) p->cham_rig = snap[i].cham_native[0];
        /* Remote battle models frequently expose -1 while max health is
         * present. A full rail is the only honest default before damage is
         * replicated; the fill then follows the live value when it appears. */
        p->health = (snap[i].health >= 0) ? snap[i].health
                  : (snap[i].max_health > 0 ? snap[i].max_health : -1);
        if (snap[i].max_health > 0) p->max_health = snap[i].max_health;
        /* Health fallback: Data 0x40 -> PrivateData 0x28 -> Health 0x38.
         * The simulated model carries the private data for the drawn pose when
         * the server row is public-only. Read the primitive payload directly
         * (value at +0x10, then +0x18, then float) so a renamed/gated wrapper
         * class cannot blank the bar. */
        if (p->health < 0 && cfg->show_health) {
            uint64_t source = PL(snap[i].sim) ? snap[i].sim : snap[i].obj;
            uint64_t data = rr_u64(source + RR_OFF_CHAR_DATA);
            uint64_t pd = PL(data) ? rr_u64(data + RR_OFF_DATA_PRIVATE) : 0;
            uint64_t h = PL(pd) ? rr_u64(pd + RR_OFF_PRIVATE_HEALTH) : 0;
            int hv = -1;
            if (prim_int_value(h, &hv) && hv >= 0 && hv <= 100000) {
                p->health = hv;
            } else if (PL(h)) {
                int32_t iv = -1;
                float fv = 0.0f;
                if (rr_read(h + 0x10, &iv, sizeof iv) && iv >= 0 && iv <= 100000) {
                    p->health = iv;
                } else if (rr_read(h + 0x18, &iv, sizeof iv) && iv >= 0 && iv <= 100000) {
                    p->health = iv;
                } else if (rr_read(h + 0x10, &fv, sizeof fv) && fv == fv && fv >= 0.0f && fv <= 100000.0f) {
                    p->health = (int)(fv + 0.5f);
                } else if (rr_read(h + 0x18, &fv, sizeof fv) && fv == fv && fv >= 0.0f && fv <= 100000.0f) {
                    p->health = (int)(fv + 0.5f);
                }
            }
            if (p->health < 0) {
                uint64_t privm = rr_u64(source + RR_OFF_CHAR_PRIVATE);
                uint64_t hm = PL(privm) ? rr_u64(privm + RR_OFF_PRIVATE_HEALTH_MODEL) : 0;
                if (PL(hm)) {
                    uint64_t hpv = rr_u64(hm + RR_OFF_HEALTH_VALUE);
                    if (prim_int_value(hpv, &hv) && hv >= 0 && hv <= 100000) p->health = hv;
                    int mx = rr_i32(hm + RR_OFF_HEALTH_MAX);
                    if (mx > 0 && mx <= 100000 && p->max_health <= 0) p->max_health = mx;
                }
            }
            if (p->max_health <= 0) {
                uint64_t cfg_model = rr_u64(source + RR_OFF_CHAR_CONFIG);
                int mx = PL(cfg_model) ? rr_i32(cfg_model + RR_OFF_CONFIG_MAXHEALTH) : 0;
                if (mx > 0 && mx <= 100000) p->max_health = mx;
            }
        }
        p->armor = snap[i].armor;
        p->crouch = snap[i].crouch;
        p->local = snap[i].local;
        p->hidden_in_object = snap[i].hidden_in_object;
        /* Remote rows without PrivateModel/nickname are still real characters
         * on this client: only the local side gets a PrivateModel, and the
         * slot nickname often resolves late. Keep the row so boxes/skeletons
         * work; the synthetic hide-slot ghosts are filtered separately. */
        if (!p->local) {
            if (local_clan[0] && strcmp(local_clan, snap[i].clan_tag) == 0)
                p->relationships |= RR_REL_CLAN;
            if (local_is_police && strcmp(snap[i].role, "cop") == 0)
                p->relationships |= RR_REL_POLICE;
            if (party_has(snap[i].id))
                p->relationships |= RR_REL_PARTY;
        }
        p->inveh = snap[i].inveh;
        p->vehicle_id = snap[i].vehicle_id;
        copy_bounded(p->veh, sizeof(p->veh), snap[i].veh);
        copy_bounded(p->role, sizeof(p->role), snap[i].role);
        copy_bounded(p->weapon, sizeof(p->weapon), snap[i].weapon);
        copy_bounded(p->name, sizeof(p->name), snap[i].name);
        {
            static LONG ident_logged;
            if (!p->local && InterlockedIncrement(&ident_logged) <= 6) {
                uint64_t data = rr_u64(snap[i].obj + RR_OFF_CHAR_DATA);
                uint64_t common = PL(data) ? rr_u64(data + 0x20) : 0;
                uint64_t pd = PL(data) ? rr_u64(data + RR_OFF_DATA_PRIVATE) : 0;
                uint64_t pub = PL(data) ? rr_u64(data + RR_OFF_DATA_PUBLIC) : 0;
                uint64_t hp = PL(pd) ? rr_u64(pd + RR_OFF_PRIVATE_HEALTH) : 0;
                uint64_t priv_model = rr_u64(snap[i].obj + RR_OFF_CHAR_PRIVATE);
                uint64_t sim = snap[i].sim;
                uint64_t sdata = PL(sim) ? rr_u64(sim + RR_OFF_CHAR_DATA) : 0;
                uint64_t spd = PL(sdata) ? rr_u64(sdata + RR_OFF_DATA_PRIVATE) : 0;
                uint64_t shp = PL(spd) ? rr_u64(spd + RR_OFF_PRIVATE_HEALTH) : 0;
                int raw = PL(hp) ? rr_i32(hp + 0x10) : -1;
                int sraw = PL(shp) ? rr_i32(shp + 0x10) : -1;
                dlog("[ident] id=%d name='%s' role='%s' wep='%s' hp=%d max=%d armor=%d "
                     "data=0x%llX common=0x%llX pd=0x%llX pub=0x%llX hp=0x%llX raw=%d "
                     "privM=0x%llX sim=0x%llX sdata=0x%llX spd=0x%llX shp=0x%llX sraw=%d",
                     (int)p->id, p->name, p->role, p->weapon,
                     p->health, p->max_health, p->armor,
                     (unsigned long long)data, (unsigned long long)common,
                     (unsigned long long)pd, (unsigned long long)pub,
                     (unsigned long long)hp, raw, (unsigned long long)priv_model,
                     (unsigned long long)sim, (unsigned long long)sdata,
                     (unsigned long long)spd, (unsigned long long)shp, sraw);
            }
            static LONG sim_logged;
            if (!p->local && snap[i].sim && InterlockedIncrement(&sim_logged) <= 6) {
                uint64_t sim = snap[i].sim;
                uint64_t sdata = rr_u64(sim + RR_OFF_CHAR_DATA);
                uint64_t spd = PL(sdata) ? rr_u64(sdata + RR_OFF_DATA_PRIVATE) : 0;
                uint64_t spub = PL(sdata) ? rr_u64(sdata + RR_OFF_DATA_PUBLIC) : 0;
                uint64_t shp = PL(spd) ? rr_u64(spd + RR_OFF_PRIVATE_HEALTH) : 0;
                uint64_t sarm = PL(spub) ? rr_u64(spub + RR_OFF_PUBLIC_ARMOR) : 0;
                uint64_t sskel = rr_u64(sim + RR_OFF_CHAR_SKELETON);
                uint64_t spriv = rr_u64(sim + RR_OFF_CHAR_PRIVATE);
                int sraw = PL(shp) ? rr_i32(shp + 0x10) : -1;
                int sarmv = -1;
                if (PL(sarm)) { uint8_t b = 0; if (rr_read(sarm + RR_OFF_PRIM_VALUE, &b, 1)) sarmv = b; }
                float tb[RR_MAX_BONES][3];
                int bn = PL(sskel) ? build_bones(sskel, 0.0f, 0.0f, 0.0f, 0.0f, tb) : 0;
                uint64_t scfg = PL(sskel) ? rr_u64(sskel + 0x10) : 0;
                uint64_t sarr = PL(sskel) ? rr_u64(sskel + 0x18) : 0;
                int scnt = PL(scfg) ? rr_i32(scfg + 0x10) : -1;
                int sstride = PL(scfg) ? rr_i32(scfg + 0x14) : -1;
                int sloff = PL(scfg) ? rr_i32(scfg + 0x18) : -1;
                int slen = PL(scfg) ? rr_i32(scfg + 0x20) : -1;
                int salen = PL(sarr) ? rr_i32(sarr + 0x18) : -1;
                char skc[64] = "?";
                if (PL(sskel)) u_class_name(u_klass(sskel), skc, sizeof skc);
                uint64_t sq10 = PL(sskel) ? rr_u64(sskel + 0x10) : 0;
                uint64_t sq18 = PL(sskel) ? rr_u64(sskel + 0x18) : 0;
                dlog("[simident] id=%d name='%s' sim=0x%llX sdata=0x%llX spd=0x%llX spub=0x%llX "
                     "shp=0x%llX sraw=%d sarm=%d sskel=0x%llX spriv=0x%llX nb=%d "
                     "scfg=0x%llX cnt=%d stride=%d loff=%d len=%d alen=%d "
                     "skc='%s' q10=0x%llX q18=0x%llX",
                     (int)p->id, p->name, (unsigned long long)sim,
                     (unsigned long long)sdata, (unsigned long long)spd,
                     (unsigned long long)spub, (unsigned long long)shp, sraw, sarmv,
                     (unsigned long long)sskel, (unsigned long long)spriv, bn,
                     (unsigned long long)scfg, scnt, sstride, sloff, slen, salen,
                     skc, (unsigned long long)sq10, (unsigned long long)sq18);
            }
        }
        p->pos.x = f[0]; p->pos.y = f[1]; p->pos.z = f[2];
        p->rot_yaw = f[4];
        p->head = p->pos;
        p->head.y += (snap[i].crouch == 1) ? 1.05f : 1.75f;
        if(p->hidden_in_object)p->head=snap[i].hidden_anchor;

        const int want_pose = needs_mesh_pose(cfg, p->inveh);
        int want_fallback_bones = cfg->show_box || cfg->show_skeleton || cfg->aa_on;
        int want_seated_mesh = cfg->show_box || cfg->cham_on || cfg->aa_on;
#ifdef RR_INTERNAL
        want_fallback_bones |= p->inveh && cfg->enabled;
        want_seated_mesh |= cfg->enabled;
#endif
        int mesh_ok=0;
        if (!p->hidden_in_object && (cfg->enabled || cfg->aa_on || (p->local && BR_HAS_TRACERS(cfg))) && snap[i].mesh_h &&
            (!p->inveh || want_seated_mesh)) {
            /* A malformed or recycled rig must not suppress every ESP marker. */
            if (g_pose_diag_enabled && !p->local) ++g_pose_diag.attempts;
            __try { mesh_ok=build_mesh_bones(&snap[i],p,pose_now); }
            __except (EXCEPTION_EXECUTE_HANDLER) { mesh_ok=0; p->cham_valid=0; }
            if (g_pose_diag_enabled && !p->local) { if (mesh_ok) ++g_pose_diag.success; else ++g_pose_diag.failed; }
        }
        else if (g_pose_diag_enabled && !p->local && !p->hidden_in_object && !snap[i].mesh_h) ++g_pose_diag.missing_rig;
        if (p->inveh) {
            static LONG sl;
            if (InterlockedIncrement(&sl) <= 24)
                dlog("[seated] id=%d mesh_h=%llX ok=%d full=%d cham=%d nb=%d skel=%llX",
                     p->id, (unsigned long long)snap[i].mesh_h, mesh_ok,
                     p->full_rig, p->cham_valid, p->nbones,
                     (unsigned long long)snap[i].skel);
        }
        if ((!mesh_ok || !p->full_rig) && !p->hidden_in_object &&
#ifndef RR_INTERNAL
            !p->local &&
#endif
            want_pose) {
            if (reuse_mesh_pose(&snap[i], m, p, sampled_pos, pose_now)) {
                mesh_ok = 1;
                if (g_pose_diag_enabled) ++g_pose_diag.reused_mesh;
            }
        }
        if (mesh_ok && !p->full_rig) {
            /* Anchor markers to the resolved rig for standing and seated players.
             * This keeps the head marker aligned with the displayed body instead of a
             * fixed-height estimate. build_mesh_bones() validates the pose before use.
             * The head slot is the crown, not the head joint: M_head_1 sits at eye
             * height, so the palette anchor is half the step toward M_head_2. Using
             * the eyelid index here put the box top across the eyes. */
            p->pos.x=p->bone[0][0]; p->pos.y=p->bone[0][1]; p->pos.z=p->bone[0][2];
            const float* h1 = p->bone[RR_RIG_M_HEAD_1_JNT];
            p->head.x=h1[0]; p->head.y=h1[1]; p->head.z=h1[2];
            const float* h2 = p->bone[RR_RIG_M_HEAD_2_JNT];
            if (p->nbones > RR_RIG_M_HEAD_2_JNT && isfinite(h2[0]) && isfinite(h2[1]) && isfinite(h2[2])) {
                const float dx = h2[0]-h1[0], dy = h2[1]-h1[1], dz = h2[2]-h1[2];
                /* A crown that far off the head joint is a bad read, not a tall hat. */
                if (dx*dx + dy*dy + dz*dz < 0.09f) {
                    p->head.x += 0.5f*dx; p->head.y += 0.5f*dy; p->head.z += 0.5f*dz;
                }
            }
        }
        if (!mesh_ok) {
            p->nbones = p->mesh_bones = p->full_rig = 0;
            if (!p->hidden_in_object && want_fallback_bones && snap[i].skel) {
                const int nb = build_bones(snap[i].skel, f[4], p->pos.x, p->pos.y, p->pos.z, p->bone);
                p->nbones = (nb > 0 && nb <= RR_MAX_BONES) ? nb : 0;
                if (p->nbones) {
                    memcpy(p->bone_group, g_skelcfg.group, sizeof(p->bone_group));
                    /* The skeleton model is available before the native mesh
                     * arrives. Mark it as mesh-sourced so the spine chain draws
                     * on the first sample instead of waiting tens of seconds. */
                    p->mesh_bones = 1;
                }
            }
        }
        /* Retain the last rendered pose through a brief read gap. The skeleton
         * and the box read this pose, so the hold has to follow the ESP
         * toggles, not just chams: a skeleton-only setup dropped the smoothed
         * pose every time a mesh read hiccuped. */
        if (!p->hidden_in_object && want_pose &&
            !p->local && !p->cham_valid) {
            reuse_cham_pose(&snap[i], m, p, sampled_pos, pose_now);
            if (g_pose_diag_enabled && p->cham_valid) ++g_pose_diag.reused_cham;
        }
        p->valid = 1;
        written++;
    }

    /* The roster can expose the same character through two models while a
     * respawn/slot swap settles. Two plates with the same name and nearly the
     * same screen position looked like one label printed twice. Keep one row
     * per id; the local row is never dropped. */
    for (int i = 0; i < written; ++i) {
        if (!out[i].valid || out[i].is_vehicle || out[i].is_loot || out[i].local) continue;
        for (int j = i + 1; j < written; ++j) {
            if (!out[j].valid || out[j].is_vehicle || out[j].is_loot || out[j].local) continue;
            int same_id = out[i].id && out[j].id && out[i].id == out[j].id;
            int same_name = out[i].name[0] && strcmp(out[i].name, out[j].name) == 0;
            float dx = out[i].pos.x - out[j].pos.x;
            float dy = out[i].pos.y - out[j].pos.y;
            float dz = out[i].pos.z - out[j].pos.z;
            int close = (dx * dx + dy * dy + dz * dz) < 0.7f;
            if (same_id || (same_name && close)) out[j].valid = 0;
        }
    }
    int compact = 0;
    for (int i = 0; i < written; ++i) if (out[i].valid) {
        if (compact != i) out[compact] = out[i];
        ++compact;
    }
    written = compact;

    written=apply_hide_signals(out,written,max,vehicle_world,hide_slots,nhide_slots,hide_slots_known,hide_snap,nhide);
    written = update_hide_guesses(out, written, max, vehicle_world, hide_snap, nhide, tnow);
    /* New inference slots are created by update_hide_guesses; associate their
       current account before they can survive a disconnect or slot reuse. */
    written=apply_hide_signals(out,written,max,vehicle_world,hide_slots,nhide_slots,hide_slots_known,hide_snap,nhide);
    for(int i=0;i<written;++i)if(out[i].hidden_in_object) {
        float dx=out[i].pos.x-camv.pos.x,dy=out[i].pos.y-camv.pos.y,dz=out[i].pos.z-camv.pos.z;
        out[i].dist=sqrtf(dx*dx+dy*dy+dz*dz);
    }

    const VEH_CHAM_POSE* poses = (cfg->vehicle_chams || cfg->show_vehicle_markers) &&
                                  nv > 0 && vehicle_world == g_world
        ? sample_vehicle_poses(vsnap, nv, vehicle_generation, GetTickCount()) : NULL;
    for (int i = 0; i < nv && written < max && vehicle_world == g_world; ++i) {
        const VEH_CACHE* vehicle = &vsnap[i];
        RR_V3 pos;
        int cham_ok = poses && poses[i].valid;
        if (cham_ok) pos = (RR_V3){poses[i].matrix[3], poses[i].matrix[7], poses[i].matrix[11]};
        int marker_ok = 0;
        if (!cham_ok && (cfg->show_vehicle_markers
#ifdef RR_PORT_DIAGNOSTICS
                         || cfg->show_vehicles
#endif
        )) {
            RR_V3 rendered;
            if (vehicle_marker_position(vehicle, NULL, &rendered)) {
                pos = rendered;
                marker_ok = 1;
            } else if (!prop_position(vehicle->obj, &pos)) {
                /* The direct transform slot moved between game builds; the
                 * class-aware resolver tries the documented car/heli/vehicle
                 * slots and recognises TransformModel's split X/Y/Z fields. */
                continue;
            }
        } else if (!cham_ok) continue;
        RR_PLAYER* p = &out[written++];
        memset(p, 0, sizeof(*p));
        p->valid = 1; p->is_vehicle = vehicle->kind + 1; p->id = vehicle->id; p->addr = vehicle->obj;
        p->pos = p->head = pos;
        p->vel = vehicle->vel;
        p->vel_at = vehicle->last_at ? vehicle->last_at : GetTickCount();
        p->occupants=vehicle->occupants; p->occupants_known=vehicle->occupants_known; p->vehicle_rendered=marker_ok;
        p->vehicle_speed = vehicle->speed;
        p->vehicle_cham_valid = cham_ok;
        if (cham_ok) memcpy(p->vehicle_pose, poses[i].matrix, sizeof(p->vehicle_pose));
        copy_bounded(p->name, sizeof(p->name), vehicle->name);
        copy_bounded(p->role, sizeof(p->role), vehicle->role);
    }

#ifdef RR_PORT_DIAGNOSTICS
    /* Occupancy is partial: only characters present in the current roster can
     * be counted. An absent count does not imply the vehicle is empty. */
    for (int i = 0; i < written; ++i) if (out[i].is_vehicle && !out[i].occupants_known)
        for (int j = 0; j < written; ++j)
            if (!out[j].is_vehicle && !out[j].is_loot && out[j].inveh && out[j].vehicle_id == out[i].id)
                ++out[i].occupants;

#endif
    /* The vehicle row can be published before its occupancy property is
     * readable. Players already carry vehicle_id; count them here so an
     * occupied car turns red on the same frame. */
    for (int i = 0; i < written; ++i) {
        if (!out[i].is_vehicle) continue;
        int count = 0;
        for (int j = 0; j < written; ++j) {
            if (out[j].is_vehicle || out[j].is_loot) continue;
            if (out[j].inveh && out[j].vehicle_id && out[j].vehicle_id == out[i].id) ++count;
        }
        if (count > 0) { out[i].occupants = count; out[i].occupants_known = 1; }
    }

    if (loot_world == g_world) for (int i = 0; i < nl && written < max; ++i) {
        const LOOT_CACHE* loot = &lsnap[i];
        RR_PLAYER* p = &out[written++];
        memset(p, 0, sizeof(*p));
        p->valid = 1;
        p->is_loot = loot->kind;
        p->loot_rarity = loot->rarity;
        p->loot_value = loot->value;
        p->id = loot->id;
        p->pos = p->head = loot->pos;
        copy_bounded(p->name, sizeof(p->name), loot->name);
    }
    /* Sample the camera after entity reads so turning the view does not wait
     * behind the whole player/skeleton update. */
    int cam_ok = read_camera(&camv);
    /* Disambiguate the local marker: fill_entry marks every character whose
     * PlayerBattleModel slot is readable as "local" (it is a pointer check,
     * not identity), so in a match EVERY player carried the flag and the
     * draw path's `(local && !show_self)` filter hid them all - only cars
     * drew. The third-person camera follows the local player, so when more
     * than one row claims local, the one nearest the camera is the real one. */
    if (cam_ok) {
        int n_local = 0, best = -1;
        float best_d = 1e30f;
        for (int i = 0; i < written; ++i) {
            if (!out[i].local || out[i].is_loot || out[i].is_vehicle) continue;
            ++n_local;
            float dx = out[i].pos.x - camv.pos.x, dy = out[i].pos.y - camv.pos.y,
                  dz = out[i].pos.z - camv.pos.z;
            float d = dx * dx + dy * dy + dz * dz;
            if (d < best_d) { best_d = d; best = i; }
        }
        if (n_local > 1) {
            for (int i = 0; i < written; ++i)
                if (out[i].local && i != best) out[i].local = 0;
            if (best >= 0) out[best].local = 1;
        }
    }
    if (cam) *cam = camv;
    if (cam_ok) for (int i = 0; i < written; ++i) {
        float dx = out[i].pos.x - camv.pos.x, dy = out[i].pos.y - camv.pos.y, dz = out[i].pos.z - camv.pos.z;
        out[i].dist = sqrtf(dx * dx + dy * dy + dz * dz);
    }

    int have_local = 0;
    for (int i = 0; i < written; i++) if (out[i].local) have_local = 1;
    if (!have_local) {
        int best = -1; float best_d = 1e30f;
        for (int i = 0; i < written; i++)
            if (!out[i].is_vehicle && !out[i].is_loot && out[i].dist > 0.0f && out[i].dist < best_d) { best_d = out[i].dist; best = i; }
        if (best >= 0 && best_d < 10.0f) out[best].local = RR_LOCAL_ESTIMATED;
    }
    return written;
}

/* Shot tracers.
 *
 * The local character keeps its current ray in ShotArgsModel (0xF8) and the
 * resolved contacts in ShotResultModel (0x100). Results land a few ticks after
 * the shot, so a new TargetTickIndex is what ports one batch: the args origin
 * plus every ContactPosition in the result array. A batch with no contact is a
 * miss and falls back to a fixed ray along the stored direction.
 *
 * ShotResult is a value type (InstanceSize 0x54, header 0x10), so array stride
 * is 0x44 and ContactPosition sits at +0x18 unboxed. Capture runs with
 * the snapshot sampler; the render thread copies completed segments.
 */
#define RR_OFF_CHAR_SHOTARGS  0xF8u   /* BattleCharacterModel.ShotArgsModel    */
#define RR_OFF_CHAR_SHOTRES   0x100u  /* BattleCharacterModel.ShotResultModel  */
#define RR_OFF_ARGS_POS       0x10u   /* IPrimitiveData<Vector3> _position     */
#define RR_OFF_ARGS_DIR       0x18u   /* IPrimitiveData<Vector3> _direction    */
#define RR_OFF_RES_ARRAY      0x10u   /* ShotResult[]                          */
#define RR_OFF_RES_HAS        0x18u   /* bool HasResult                        */
#define RR_OFF_RES_TICK       0x20u   /* long TargetTickIndex                  */
#define RR_OFF_RES_COUNT      0x28u   /* int Count                             */
#define RR_SHOTRES_STRIDE     0x44u
#define RR_SHOTRES_HAS        0x00u
#define RR_SHOTRES_CONTACT    0x18u   /* Vector3 ContactPosition               */
#define RR_SHOTRES_DIRECTION  0x30u   /* Vector3 ShotDirection                 */
#define RR_SHOT_SEGMENTS      8       /* widest result set the client draws    */
#define RR_SHOT_FALLBACK_M    150.0f
#define RR_TRACER_CAP         128

static struct { uint64_t local, world; int64_t tick; int initialized; } g_tr_seen;
static SRWLOCK g_tr_lock = SRWLOCK_INIT;
static RR_TRACER g_tr_ring[RR_TRACER_CAP];
static DWORD     g_tr_born[RR_TRACER_CAP];
static int       g_tr_head;

/* NaN fails every comparison and inf fails the range, so one test covers both. */
static int tr_plausible(const RR_V3* v) {
    return fabsf(v->x) < 1e6f && fabsf(v->y) < 1e6f && fabsf(v->z) < 1e6f;
}

/* Vector3Data is 0x10 bytes wider than IntData/BoolData in this dump while the
 * generic base hides its instance layout, so both candidate value slots are
 * probed. The look direction is unit length, which tells the right slot apart;
 * the position only has to be finite and non-zero. */
#ifndef RR_INTERNAL
static int tr_read_vec(uint64_t prim, RR_V3* out, int unit) {
    static const uint32_t kOffset[] = { RR_OFF_PRIM_VALUE, 0x20u };
    for (int i = 0; i < 2; ++i) {
        RR_V3 v;
        if (!rr_read(prim + kOffset[i], &v, sizeof v) || !tr_plausible(&v)) continue;
        if (unit) {
            const float len2 = v.x * v.x + v.y * v.y + v.z * v.z;
            if (len2 < 0.25f || len2 > 2.25f) continue;
        } else if (v.x == 0.0f && v.y == 0.0f && v.z == 0.0f) {
            continue;
        }
        *out = v;
        return 1;
    }
    return 0;
}
#else
static int tr_read_args(uint64_t args, RR_V3* origin, RR_V3* direction) {
    const unsigned position_rva = 0x4890320u, direction_rva = 0x4890250u;
    const uint64_t module = g_module;
    if (!module) return 0;
    const unsigned char expected[] = {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x30,0x80,0x3D};
    unsigned char actual[sizeof(expected)];
    if (!rr_read(module + position_rva, actual, sizeof actual) || memcmp(actual, expected, sizeof actual) ||
        !rr_read(module + direction_rva, actual, sizeof actual) || memcmp(actual, expected, sizeof actual)) return 0;
    typedef RR_V3* (*GET_VECTOR)(RR_V3*, uint64_t, void*);
    __try {
        ((GET_VECTOR)(uintptr_t)(module + position_rva))(origin, args, NULL);
        ((GET_VECTOR)(uintptr_t)(module + direction_rva))(direction, args, NULL);
        return tr_plausible(origin) && tr_plausible(direction);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
#endif

#ifdef RR_INTERNAL
static SRWLOCK g_muzzle_lock = SRWLOCK_INIT;
static struct { uint64_t world, local; DWORD at; RR_V3 point; } g_muzzle;
static struct { uint64_t world, local; DWORD at; RR_V3 point; } g_rig_muzzle;

static int tr_weapon_height(const RR_V3* point, const RR_V3* feet) {
    const float dx = point->x-feet->x, dz = point->z-feet->z;
    const float height = point->y-feet->y;
    return tr_plausible(point) && height > .34f && height < 2.7f && dx*dx + dz*dz < 6.25f;
}

static void tracer_rig_muzzle(const RR_PLAYER* players, int count, uint64_t world) {
    g_rig_muzzle.at = 0;
    for (int i=0; i<count; ++i) {
        const RR_PLAYER* p = &players[i];
        if (p->local != RR_LOCAL_CONFIRMED || !p->full_rig || !p->valid) continue;
        const int joints[] = {RR_RIG_WEAPONE1_JNT, RR_RIG_R_ARM_3_JNT};
        for (int j=0; j<_countof(joints); ++j) {
            const float* bone = p->bone[joints[j]];
            const RR_V3 point = {bone[0], bone[1], bone[2]};
            if (!tr_weapon_height(&point, &p->pos)) continue;
            g_rig_muzzle.world = world;
            g_rig_muzzle.local = p->addr;
            g_rig_muzzle.point = point;
            g_rig_muzzle.at = GetTickCount();
            return;
        }
        return;
    }
}


static uint64_t local_character_view(uint64_t local) {
    const uint64_t updater = g_views_updater, battle = g_battle;
    if (!views_updater_valid(updater, battle) || rr_u64(battle + RR_OFF_BATTLE_WORLD) != g_world) return 0;
    uint64_t entries = 0;
    int n = 0, stride = 0;
    if (!u_dict(rr_u64(updater + RR_OFF_VIEWS_CHARACTERS), &n, &entries, &stride) ||
        n > 4096 || stride != 0x18) return 0;

    const int id = rr_i32(local + RR_OFF_CHAR_ID);
    for (int i=0; i<n; ++i) {
        const uint64_t entry = entries + (uint64_t)i*0x18;
        if (rr_i32(entry + 8) != id) continue;
        const uint64_t view = rr_u64(entry + 0x10);
        if (!u_is(view, "BattleCharacterEntityView")) continue;
        return view;
    }
    return 0;
}

#include "rig/rr_local_model.inc"

static void capture_muzzle(uint64_t world) {
    typedef uint64_t (*GET_CHILD)(uint64_t, uint64_t, unsigned char, void*);
    static uint64_t last_local, view, weapon_type;
    static DWORD view_at;
    const uint64_t local = sa_local();
    if (!local) return;
    const DWORD now = GetTickCount();
    if (local != last_local || !scene_alive(view) || now-view_at >= 250) {
        view = local_character_view(local);
        view_at = now;
        last_local = local;
    }
    if (!scene_alive(view)) return;
    if (!weapon_type) weapon_type = scene_type("CharacterWeaponView");
    if (!weapon_type) return;
    const uint64_t position = rr_u64(local + RR_OFF_CHAR_TRANSFORM);
    RR_V3 feet;
    if (!rr_read(position + RR_OFF_CTM_X, &feet, sizeof feet)) return;
    const unsigned roots[] = {0x48, 0x88, 0x90};
    for (int i=0; i<_countof(roots); ++i) {
        const uint64_t root = rr_u64(view + roots[i]);
        if (!u_is(root, "Transform") || !scene_alive(root)) continue;
        const uint64_t weapon = UNITY_FN(0x627D6B0u, GET_CHILD)(root, weapon_type, 0, NULL);
        const uint64_t muzzle = u_is(weapon, "CharacterWeaponView") ? rr_u64(weapon + 0x30) : 0;
        if (!u_is(muzzle, "Transform") || !scene_alive(muzzle)) continue;
        RR_V3 point;
        UNITY_FN(0x62D0B80u, SC_GET_POS)(&point, muzzle, NULL);
        if (!tr_weapon_height(&point, &feet)) continue;
        AcquireSRWLockExclusive(&g_muzzle_lock);
        g_muzzle.world = world;
        g_muzzle.local = local;
        g_muzzle.at = now;
        g_muzzle.point = point;
        ReleaseSRWLockExclusive(&g_muzzle_lock);
        return;
    }
}
#endif

static void tracer_push(const RR_V3* a, const RR_V3* b, int hit) {
    g_tr_ring[g_tr_head].a = *a;
    g_tr_ring[g_tr_head].b = *b;
    g_tr_ring[g_tr_head].hit = hit;
    g_tr_ring[g_tr_head].age_ms = 0;
    g_tr_born[g_tr_head] = timeGetTime();
    g_tr_head = (g_tr_head + 1) % RR_TRACER_CAP;
}

void game_update_tracers(int enabled) {
    static int was_enabled;
    if (!enabled && !was_enabled) return;
    was_enabled = enabled;
    const uint64_t local = sa_local();
    const uint64_t world = g_world;
    AcquireSRWLockExclusive(&g_tr_lock);
    if (!enabled || local != g_tr_seen.local || world != g_tr_seen.world) {
        memset(g_tr_born, 0, sizeof g_tr_born);
        g_tr_head = 0;
        g_tr_seen.local = local;
        g_tr_seen.world = world;
        g_tr_seen.initialized = 0;
    }
    const uint64_t res = enabled && local ? rr_u64(local + RR_OFF_CHAR_SHOTRES) : 0;
    if (!u_is(res, "ShotResultModel")) goto done;
    unsigned char has = 0;
    int64_t tick = 0;
    if (!rr_read(res + RR_OFF_RES_HAS, &has, 1) ||
        !rr_read(res + RR_OFF_RES_TICK, &tick, sizeof tick)) goto done;
    if (!g_tr_seen.initialized) {
        g_tr_seen.initialized = 1;
        g_tr_seen.tick = has ? tick : -1;
        goto done;
    }
    if (!has || tick == g_tr_seen.tick) goto done;

    const uint64_t args = rr_u64(local + RR_OFF_CHAR_SHOTARGS);
    if (!u_is(args, "ShotArgsModel")) goto done;
    RR_V3 origin, aim;
#ifdef RR_INTERNAL
    if (!tr_read_args(args, &origin, &aim)) goto done;
#else
    const uint64_t pos = rr_u64(args + RR_OFF_ARGS_POS);
    const uint64_t dir = rr_u64(args + RR_OFF_ARGS_DIR);
    if (!PL(pos) || !tr_read_vec(pos, &origin, 0)) goto done;
    if (!PL(dir) || !tr_read_vec(dir, &aim, 1)) goto done;
#endif

    const uint64_t arr = rr_u64(res + RR_OFF_RES_ARRAY);
    uint64_t data = 0;
    int len = PL(arr) ? u_array(arr, &data) : 0;
    int count = 0;
    if (!rr_read(res + RR_OFF_RES_COUNT, &count, sizeof count) || count < 0) count = 0;
    if (count > len) count = len;
    if (count > RR_SHOT_SEGMENTS) count = RR_SHOT_SEGMENTS;

    RR_V3 endpoints[RR_SHOT_SEGMENTS];
    int hits[RR_SHOT_SEGMENTS];
    int segs = 0;
    for (int i = 0; i < count; ++i) {
        const uint64_t ri = data + (uint64_t)i * RR_SHOTRES_STRIDE;
        unsigned char contact = 0;
        RR_V3 end;
        if (!rr_read(ri + RR_SHOTRES_HAS, &contact, 1) || contact > 1) continue;
        if (contact) {
            if (!rr_read(ri + RR_SHOTRES_CONTACT, &end, sizeof end)) continue;
        } else {
            RR_V3 dir;
            if (!rr_read(ri + RR_SHOTRES_DIRECTION, &dir, sizeof dir)) continue;
            const float norm = dir.x*dir.x + dir.y*dir.y + dir.z*dir.z;
            if (!(norm > 0.25f && norm < 2.25f)) continue;
            end = (RR_V3){origin.x + dir.x*RR_SHOT_FALLBACK_M, origin.y + dir.y*RR_SHOT_FALLBACK_M,
                          origin.z + dir.z*RR_SHOT_FALLBACK_M};
        }
        if (tr_plausible(&end)) {
            endpoints[segs] = end;
            hits[segs++] = contact;
        }
    }
    if (!segs) {
        RR_V3 end = { origin.x + aim.x * RR_SHOT_FALLBACK_M,
                      origin.y + aim.y * RR_SHOT_FALLBACK_M,
                      origin.z + aim.z * RR_SHOT_FALLBACK_M };
        const float norm = aim.x*aim.x + aim.y*aim.y + aim.z*aim.z;
        if (norm > 0.25f && norm < 2.25f && tr_plausible(&end)) {
            endpoints[segs] = end;
            hits[segs++] = 0;
        }
    }
    int64_t latest_tick;
    if (world == g_world && rr_read(res + RR_OFF_RES_TICK, &latest_tick, sizeof latest_tick) &&
        latest_tick == tick && segs) {
#ifdef RR_INTERNAL
        int have_muzzle = 0;
        const DWORD now = GetTickCount();
        if (TryAcquireSRWLockShared(&g_muzzle_lock)) {
            if (g_muzzle.world == world && g_muzzle.local == local && now-g_muzzle.at <= 60) {
                origin = g_muzzle.point;
                have_muzzle = 1;
            }
            ReleaseSRWLockShared(&g_muzzle_lock);
        }
        if (!have_muzzle && g_rig_muzzle.at && g_rig_muzzle.world == world &&
            g_rig_muzzle.local == local && now-g_rig_muzzle.at <= 60) {
            origin = g_rig_muzzle.point;
            const float len = hypotf(hypotf(aim.x, aim.z), aim.y);
            if (len > .5f && len < 1.5f) {
                origin.x += aim.x/len*.15f;
                origin.y += aim.y/len*.15f;
                origin.z += aim.z/len*.15f;
            }
            have_muzzle = 1;
        }
        if (!have_muzzle) goto done;
#endif
        g_tr_seen.tick = tick;
        for (int i = 0; i < segs; ++i) tracer_push(&origin, &endpoints[i], hits[i]);
    }
done:
    ReleaseSRWLockExclusive(&g_tr_lock);
}

int game_tracers(RR_TRACER* out, int max, uint32_t life_ms) {
    if (!out || max <= 0) return 0;
    if (!life_ms) life_ms = 600;
    if (!TryAcquireSRWLockShared(&g_tr_lock)) return 0;
    const DWORD now = timeGetTime();
    int n = 0;
    /* Newest first. The ring is chronological, so the first expired slot also
       ends the walk; unused slots carry birth 0 and expire immediately. */
    for (int k = 1; k <= RR_TRACER_CAP && n < max; ++k) {
        const int i = (g_tr_head - k + RR_TRACER_CAP) % RR_TRACER_CAP;
        const uint32_t age = (uint32_t)(now - g_tr_born[i]);
        if (!g_tr_born[i] || age >= life_ms) break;
        out[n] = g_tr_ring[i];
        out[n].age_ms = age;
        ++n;
    }
    ReleaseSRWLockShared(&g_tr_lock);
    return n;
}

typedef struct {
    uint64_t world, model;
    int period;
    int64_t server, simulated, player;
} FRAME_CLOCK;
static int read_frame_clock(FRAME_CLOCK* clock) {
    memset(clock, 0, sizeof(*clock));
    uint64_t world = (uint64_t)InterlockedCompareExchange64(&g_time_world, 0, 0);
    uint64_t model = (uint64_t)InterlockedCompareExchange64(&g_time_model, 0, 0);
    if (!world || world != g_world || !u_is(model, "TimeModel")) return 0;
    unsigned char fields[0x68];
    if (!rr_read(model + 0x10, fields, sizeof(fields))) return 0;
    uint64_t simulated, player;
    memcpy(&clock->period, fields, 4);
    memcpy(&simulated, fields + 0x50, 8);
    memcpy(&player, fields + 0x58, 8);
    memcpy(&clock->server, fields + 0x60, 8);
    if (clock->period < 1 || clock->period > 1000 ||
        !u_is(simulated, "SetNow") || !u_is(player, "SetNow") ||
        !rr_read(simulated + 0x10, &clock->simulated, 8) ||
        !rr_read(player + 0x10, &clock->player, 8) || world != g_world) return 0;
    clock->world = world;
    clock->model = model;
    InterlockedExchange(&g_tick_period, clock->period);
    return 1;
}

static int frame_clock_changed(const FRAME_CLOCK* a, const FRAME_CLOCK* b) {
    return a->world != b->world || a->model != b->model || a->period != b->period ||
           a->server != b->server || a->simulated != b->simulated || a->player != b->player;
}

int game_init(void) {
    __try {
        return game_init_impl();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        static LONG n;
        if (InterlockedIncrement(&n) <= 6)
            dlog("[fault] game_init code=0x%08lX", GetExceptionCode());
        InterlockedIncrement(&g_rej_fault);
        return 0;
    }
}

/* One bad cached row must not kill the overlay. snapshot_read_impl walks
 * hundreds of stale managed objects after a scene swap; an SEH boundary keeps
 * the reader alive and lets the next generation republish clean rows. */
static int snapshot_read(RR_PLAYER* out, int max, RR_CAMERA* cam) {
    __try {
        return snapshot_read_impl(out, max, cam);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        dlog("[snap] guarded fault");
        return 0;
    }
}
static int game_snapshot_impl(RR_PLAYER* out, int max, RR_CAMERA* cam) {
    static FRAME_CLOCK previous;
    FRAME_CLOCK before, after;
    const BR_Config* cfg = br_get();
    int have_clock = read_frame_clock(&before);
    g_pose_clock_changed = have_clock && frame_clock_changed(&before, &previous);
    int count = snapshot_read(out, max, cam);
    /* A boundary can split entity and camera reads. Retry once with fresh rigs.
       The external reader cannot make Unity's transform writes atomic. */
    if (have_clock && read_frame_clock(&after)) {
        if (frame_clock_changed(&before, &after)) {
            g_pose_clock_changed = 1;
            frame_split_retry(&g_frame_stats);
            count = snapshot_read(out, max, cam);
        }
        previous = after;
    } else {
        memset(&previous, 0, sizeof(previous));
        InterlockedExchange(&g_tick_period, 0);
    }
    g_pose_clock_changed = 0;
    /* Light-on-CPU: when the simulated clock has not advanced since the last
     * pass, nothing in the scene has changed either, so the reader waits one
     * tick instead of polling the whole heap at hundreds of Hz. The clock read
     * itself is two small reads and already happened above.
     */
    if (have_clock) {
        static int64_t last_sim = -1;
        static DWORD last_pass;
        DWORD now = GetTickCount();
        if (after.simulated == last_sim) {
            int period = (int)InterlockedCompareExchange(&g_tick_period, 0, 0);
            /* Clock unchanged: the scene is the same, so wait one tick before
             * the next heap pass instead of polling hundreds of times a second. */
            Sleep(period > 0 && period < 100 ? period : 8);
        } else if (count > 0 && last_pass && now - last_pass < 50) {
            /* The scene advanced and we just read it: the renderer extrapolates
             * from velocity between passes, so 20 Hz of full-roster heap passes
             * is indistinguishable from 40+ Hz on screen — but back-to-back
             * 50 ms passes were ~a full core of driver reads and memory
             * bandwidth stolen from the game, which read as game lag. */
            Sleep(50 - (now - last_pass));
        }
        if (count > 0) last_pass = GetTickCount();
        last_sim = after.simulated;
    } else {
        /* No clock (menu, loading): nothing to read this pass either, so do not
         * spin. 689 Hz idle was a full core for an empty screen.
         */
        Sleep(12);
    }
#ifdef RR_INTERNAL
    if (BR_HAS_TRACERS(cfg)) tracer_rig_muzzle(out, count, g_world);
#endif
    game_update_tracers(BR_HAS_TRACERS(cfg));
    return count;
}

/* Project. */

int game_w2s(const RR_CAMERA* cam, const RR_V3* world, int w, int h,
             float* sx, float* sy) {
    return rr_project(cam, world, w, h, sx, sy);
}

/* Normalize the camera and compute the lens once per mesh projection
 * batch instead of repeating square roots and tanf for every vertex.
 */
void game_w2s_many(const RR_CAMERA* cam, const RR_V3* world, int count, int w, int h, float* xy) {
    if (!world || !xy || count<=0) return;
    for (int i=0;i<count;++i) xy[i*2]=xy[i*2+1]=NAN;
    if (!cam || !cam->valid || w<=0 || h<=0) return;
    float fx=cam->fwd.x,fy=cam->fwd.y,fz=cam->fwd.z;
    float fl=sqrtf(fx*fx+fy*fy+fz*fz); if (fl<1e-6f || !isfinite(fl)) return;
    fx/=fl;fy/=fl;fz/=fl;
    float rx=cam->right.x,ry=cam->right.y,rz=cam->right.z,rl=sqrtf(rx*rx+ry*ry+rz*rz);
    float ux=cam->up.x,uy=cam->up.y,uz=cam->up.z,ul=sqrtf(ux*ux+uy*uy+uz*uz);
    if (rl<0.5f || rl>1.5f || ul<0.5f || ul>1.5f) {
        rx=fz;ry=0;rz=-fx;rl=sqrtf(rx*rx+rz*rz);
        if (rl<1e-4f) { rx=1;ry=rz=0;rl=1; }
        ux=fy*rz-fz*ry;uy=fz*rx-fx*rz;uz=fx*ry-fy*rx;
        ul=sqrtf(ux*ux+uy*uy+uz*uz);if(ul<1e-4f)ul=1;
    }
    rx/=rl;ry/=rl;rz/=rl;ux/=ul;uy/=ul;uz/=ul;
    float t=tanf(cam->fov*3.14159265f/360.0f);
    if (!isfinite(t) || fabsf(t)<1e-6f) return;
    float px=(float)h*0.5f/t,py=px;
    for (int i=0;i<count;++i) {
        float dx=world[i].x-cam->pos.x,dy=world[i].y-cam->pos.y,dz=world[i].z-cam->pos.z;
        float depth=dx*fx+dy*fy+dz*fz;
        if (!isfinite(depth) || depth<=0.05f) continue;
        float x=(dx*rx+dy*ry+dz*rz)/depth, y=(dx*ux+dy*uy+dz*uz)/depth;
        if (isfinite(x) && isfinite(y)) { xy[2*i]=w*0.5f+x*px; xy[2*i+1]=h*0.5f-y*py; }
    }
}

/* ---- free camera -------------------------------------------------------
 *
 * Moves the camera model itself along its own basis, so the view goes through
 * walls without touching the player. WASD-style keys are read straight from the
 * keyboard state; Shift multiplies the speed. The model's position is written
 * in place, so the value is overwritten by the game as soon as the mode is off.
 */
static volatile LONG g_fc_on;
static float g_fc_pos[3];
static int   g_fc_have;

/* The camera is rebuilt from the local character every frame, so writing the
 * camera model position was overwritten before it rendered - which is why free
 * cam looked dead. The transform that matters is the local character's: move
 * that and the camera follows, which is also what "fly" and "speed" do.
 */
void game_freecam(int on, float speed, float dir[3]) {
    if (!on) { g_fc_have = 0; InterlockedExchange(&g_fc_on, 0); return; }
    uint64_t tr = 0;
    if (g_cs_ready) EnterCriticalSection(&g_cache_cs);
    for (int i = 0; i < g_ncache; ++i)
        if (g_cache[i].local && PL(g_cache[i].tr)) { tr = g_cache[i].tr; break; }
    if (g_cs_ready) LeaveCriticalSection(&g_cache_cs);
    if (!PL(tr)) return;

    RR_V3 pos;
    if (!rr_read(tr + RR_OFF_CTM_X, &pos, sizeof pos)) return;
    if (!g_fc_have) { g_fc_pos[0] = pos.x; g_fc_pos[1] = pos.y; g_fc_pos[2] = pos.z; g_fc_have = 1; }
    InterlockedExchange(&g_fc_on, 1);
    g_fc_pos[0] += dir[0] * speed;
    g_fc_pos[1] += dir[1] * speed;
    g_fc_pos[2] += dir[2] * speed;
    RR_V3 out = { g_fc_pos[0], g_fc_pos[1], g_fc_pos[2] };
    rr_write(tr + RR_OFF_CTM_X, &out, sizeof out);
}

int game_freecam_active(void) { return InterlockedCompareExchange(&g_fc_on, 0, 0) != 0; }

/* Instant loot reveal.
 *
 * Opening a container spawns its item entities one at a time with a short
 * animation. This walks the container's inventory model and clears the "still
 * hidden" flag on each entry, so everything is present in the same frame the
 * container opens. Runs only while the feature is on and only for containers
 * the game reports as open (IsEmpty false and the inventory model present).
 */
static volatile LONG g_il_on;
void game_instant_loot(int on) { InterlockedExchange(&g_il_on, on ? 1 : 0); }

int game_instant_loot_tick(uint64_t world) {
    if (!InterlockedCompareExchange(&g_il_on, 0, 0)) return 0;
    if (!PL(world) || rr_u64(world) != g_k_world) return 0;
    uint64_t dict = rr_u64(world + RR_OFF_WEM_CONTAINER_INV);
    if (!PL(dict)) return 0;
    int n = 0, stride = 0, revealed = 0;
    uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n < 0 || n > 4096 || stride != 0x18) return 0;
    for (int i = 0; i < n && revealed < 64; ++i) {
        uint64_t obj = rr_u64(entries + (uint64_t)i * 0x18 + 0x10);
        if (!PL(obj)) continue;
        /* The inventory model exposes a list of item slots; each slot carries a
         * "revealed"/"spawned" primitive at 0x18 like the loot flags.
         */
        uint64_t list = rr_u64(obj + 0x18);
        if (!PL(list)) continue;
        uint64_t items = rr_u64(list + 0x10);
        int count = rr_i32(list + 0x18);
        if (!PL(items) || count <= 0 || count > 256) continue;
        for (int k = 0; k < count && revealed < 64; ++k) {
            uint64_t slot = rr_u64(items + (uint64_t)k * 8);
            if (!PL(slot)) continue;
            uint8_t flag = 0;
            if (rr_read(slot + 0x18, &flag, 1) && flag == 0) {
                uint8_t one = 1;
                if (rr_write(slot + 0x18, &one, 1)) ++revealed;
            }
        }
    }
    return revealed;
}

/* Detach: forget the process, keep the loader running.
 *
 * Everything the world scan caches is keyed to the dead process; reset it so a
 * fresh attach starts clean instead of revalidating addresses against a new
 * process and matching by luck.
 */
void game_clear(void) {
    g_world = 0; g_ncache = 0; g_nvehicles = 0; g_nloot[0] = 0; g_nloot[1] = 0;
    g_nworld_markers = 0;
    g_vehicle_world = 0; g_vehicle_generation++;
    g_hide_world = 0; g_nhide_objects = 0;
    g_hide_world = 0;
}


/* ---- plot panel, trunks, buyer cash (WP-06/WP-08) ----------------------
 * All three read dictionaries that already exist on WorldEntitiesModel, so no
 * new chain is invented. Offsets come from the metadata-39 dump; a missing or
 * malformed dictionary returns 0 / -1 instead of guessing.
 */
static int dict_first_uint64(uint64_t dict, int* count, uint64_t* entries, int* stride) {
    return u_dict(dict, count, entries, stride);
}

/* Primitive<T> at `addr`, value at +RR_OFF_PRIM_VALUE. Returns 1 on success. */
static int prim_read_u64(uint64_t addr, uint64_t* out) {
    if (!PL(addr)) return 0;
    return rr_read(addr + RR_OFF_PRIM_VALUE, out, sizeof *out) && *out != 0;
}

int game_plot_info(uint64_t world, RR_V3 local_pos, RR_PLOT_INFO* out) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!PL(world) || rr_u64(world) != g_k_world) return 0;
    uint64_t dict = rr_u64(world + RR_OFF_WEM_PLOTS);
    int n = 0, stride = 0; uint64_t entries = 0;
    if (!dict_first_uint64(dict, &n, &entries, &stride) || n <= 0 || n > 4096 || stride != 0x18) return 0;
    float best = 1e9f;
    for (int i = 0; i < n; ++i) {
        uint64_t obj = rr_u64(entries + (uint64_t)i * 0x18 + 0x10);
        if (!PL(obj)) continue;
        uint64_t data = rr_u64(obj + 0x10);              /* PlotModel._data */
        uint64_t desc = rr_u64(obj + 0x28);              /* PlotDescription */
        if (!PL(desc)) continue;
        RR_V3 v;
        if (!rr_read(desc + 0x10, &v, sizeof v)) continue;
        if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z) ||
            fabsf(v.x) > 500000 || fabsf(v.y) > 500000 || fabsf(v.z) > 500000) continue;
        float dx = v.x - local_pos.x, dy = v.y - local_pos.y, dz = v.z - local_pos.z;
        float dist = sqrtf(dx*dx + dy*dy + dz*dz);
        if (dist >= best) continue;
        best = dist;
        out->found = 1; out->pos = v; out->dist = dist;
        out->owner_id = 0; out->main_building = 0; out->wall = 0; out->outbuildings = 0;
        out->vip_end_ts = 0; out->expiring_amount = 0; out->expiring_ts = 0;
        if (!PL(data)) continue;
        uint64_t owner = 0;
        if (prim_read_u64(rr_u64(data + 0x28), &owner)) out->owner_id = (int)(owner & 0xFFFFFFFF);
        uint64_t vip = 0;
        if (prim_read_u64(rr_u64(data + 0x38), &vip)) out->vip_end_ts = (long)vip;
        out->main_building = PL(rr_u64(data + 0x40)) ? 1 : 0;
        out->wall = PL(rr_u64(data + 0x48)) ? 1 : 0;
        /* OutbuildingSlots: ReferenceMapData<...>; count its entries when the
         * dictionary shape is the usual (stride 0x18).
         */
        {
            int on = 0, os = 0; uint64_t oe = 0;
            if (dict_first_uint64(rr_u64(data + 0x50), &on, &oe, &os) && on > 0 && on < 256 && os == 0x18)
                out->outbuildings = on;
        }
        uint64_t amt = 0, ts = 0;
        if (prim_read_u64(rr_u64(data + 0x90), &amt)) out->expiring_amount = (int)amt;
        if (prim_read_u64(rr_u64(data + 0x88), &ts)) out->expiring_ts = (long)ts;
    }
    return out->found;
}

int game_vehicle_trunk_count(uint64_t world, int vehicle_id) {
    if (!PL(world) || rr_u64(world) != g_k_world || vehicle_id < 0) return -1;
    uint64_t dict = rr_u64(world + 0xC0);                 /* _vehicleTrunks */
    int n = 0, stride = 0; uint64_t entries = 0;
    if (!dict_first_uint64(dict, &n, &entries, &stride) || n <= 0 || n > 4096 || stride != 0x18) return -1;
    for (int i = 0; i < n; ++i) {
        uint64_t slot = entries + (uint64_t)i * 0x18;
        int key = rr_i32(slot + 8);
        if (key != vehicle_id) continue;
        uint64_t trunk = rr_u64(slot + 0x10);
        if (!PL(trunk)) return -1;
        uint64_t inv = rr_u64(trunk + 0x20);              /* Inventory */
        if (!PL(inv)) return -1;
        uint64_t list = rr_u64(inv + 0x18);
        if (!PL(list)) return 0;
        int count = rr_i32(list + 0x18);
        if (count < 0 || count > 256) return -1;
        return count;
    }
    return -1;
}

int game_buyer_cash(uint64_t world, int buyer_id) {
    if (!PL(world) || rr_u64(world) != g_k_world || buyer_id < 0) return -1;
    uint64_t dict = rr_u64(world + 0x2A0);                /* _buyers */
    int n = 0, stride = 0; uint64_t entries = 0;
    if (!dict_first_uint64(dict, &n, &entries, &stride) || n <= 0 || n > 4096 || stride != 0x18) return -1;
    for (int i = 0; i < n; ++i) {
        uint64_t slot = entries + (uint64_t)i * 0x18;
        int key = rr_i32(slot + 8);
        if (key != buyer_id) continue;
        uint64_t model = rr_u64(slot + 0x10);
        if (!PL(model)) return -1;
        uint64_t data = rr_u64(model + 0x10);             /* BuyerModel._data */
        if (!PL(data)) return -1;
        uint64_t cash = 0;
        if (!prim_read_u64(rr_u64(data + 0x28), &cash)) return -1;
        return (int)cash;
    }
    return -1;
}

/* Nearest-plot panel data.
 *
 * The plot model carries the owner through PlotDescription, and the main
 * building through MainBuilding. The panel shows: owner id, whether the main
 * building exists, and the cargo count on the plot. Distance is measured from
 * the local player, and the nearest plot wins.
 */
int game_nearest_plot(uint64_t world, RR_V3 local_pos, int* out_owner_id,
                      RR_V3* out_pos, float* out_dist) {
    if (!PL(world) || rr_u64(world) != g_k_world) return 0;
    uint64_t dict = rr_u64(world + RR_OFF_WEM_PLOTS);
    if (!PL(dict)) return 0;
    int n = 0, stride = 0; uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n <= 0 || n > 4096 || stride != 0x18) return 0;
    float best = 1e9f;
    int found = 0;
    for (int i = 0; i < n; ++i) {
        uint64_t obj = rr_u64(entries + (uint64_t)i * 0x18 + 0x10);
        if (!PL(obj)) continue;
        /* PlotModel._data (0x10) -> PlotData: position lives in the transform
         * chain; use the description position when present.
         */
        uint64_t data = rr_u64(obj + 0x10);              /* PlotModel._data   */
        uint64_t desc = rr_u64(obj + 0x28);              /* PlotModel.PlotDescription */
        if (!PL(desc)) continue;
        long owner_public = 0;
        if (PL(data)) {
            uint64_t owner_prim = rr_u64(data + 0x28);   /* PlotData.OwnerPublicId */
            if (PL(owner_prim))
                rr_read(owner_prim + RR_OFF_PRIM_VALUE, &owner_public, sizeof owner_public);
        }
        int owner_id = (int)(owner_public & 0xFFFFFFFF);
        RR_V3 v;
        if (!rr_read(desc + 0x10, &v, sizeof v)) continue;   /* PlotDescription.Position */
        if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z) ||
            fabsf(v.x) > 500000 || fabsf(v.y) > 500000 || fabsf(v.z) > 500000) continue;
        float dx = v.x - local_pos.x, dy = v.y - local_pos.y, dz = v.z - local_pos.z;
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist < best) { best = dist; if (out_owner_id) *out_owner_id = owner_id;
                           if (out_pos) *out_pos = v; found = 1; }
    }
    if (found && out_dist) *out_dist = best;
    return found;
}

/* Door toggle.
 *
 * The game queues an OpenCloseRequestModel per door in
 * WorldEntitiesModel._openCloseRequests. Writing the request entry for the
 * nearest door (IsRequested = true, Request = the Open/Close singleton the game
 * is missing) is what the interact key produces. The toggle writes IsRequested
 * on the nearest door within 6 m and rate-limits to one request per second.
 *
 * The Request singleton needs IL2CPP static field resolution; until that is
 * plumbed, the write flips IsRequested alone and the game reads the paired
 * static on its own tick.
 */
int game_door_toggle(uint64_t world, RR_V3 local_pos, int* out_id) {
    if (!PL(world) || rr_u64(world) != g_k_world) return 0;
    uint64_t dict = rr_u64(world + RR_OFF_WEM_DOORS);
    if (!PL(dict)) return 0;
    int n = 0, stride = 0; uint64_t entries = 0;
    if (!u_dict(dict, &n, &entries, &stride) || n <= 0 || n > 4096 || stride != 0x18) return 0;
    float best = 6.0f * 6.0f;
    int best_id = 0; RR_V3 best_pos = {0,0,0};
    for (int i = 0; i < n; ++i) {
        uint8_t row[0x18]; int32_t id; uint64_t obj;
        if (!rr_read(entries + (uint64_t)i * 0x18, row, sizeof row)) break;
        memcpy(&id, row + 8, 4); memcpy(&obj, row + 0x10, 8);
        if (!PL(obj)) continue;
        RR_V3 v;
        if (!prop_position(obj, &v)) continue;
        float dx = v.x - local_pos.x, dy = v.y - local_pos.y, dz = v.z - local_pos.z;
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best) { best = d2; best_id = id; best_pos = v; }
    }
    if (!best_id) return 0;
    if (out_id) *out_id = best_id;
    /* Queue the request on the door model itself. */
    uint64_t req = 0;
    for (int i = 0; i < n; ++i) {
        uint8_t row[0x18]; int32_t id; uint64_t obj;
        if (!rr_read(entries + (uint64_t)i * 0x18, row, sizeof row)) break;
        memcpy(&id, row + 8, 4); memcpy(&obj, row + 0x10, 8);
        if (obj && id == best_id) {
            req = rr_u64(obj + 0x48);           /* DoorModel.OpenCloseRequestModel */
            break;
        }
    }
    if (!PL(req)) return 0;
    unsigned char one = 1;
    return rr_write(req + RR_OFF_OCR_IS_REQUESTED, &one, 1);
}

/* Probe state set by the CLI (--espdp/--espindex/--classfind). */
static uint64_t g_wem_dp;
static int g_wem_index;
static char g_probe_class_name[128];

/* ============================================================================
 * CLI diagnostics (--espworld/--espprobe/--typescan/--mrscan/--worldprobe/
 * --findwem/--entrydiag/--entryclass/--classfind/--classarray/--codetest/
 * --inject=/--injecttest/--dumpmodule=). These are offline probes: they print
 * what the discovery chain sees right now so a broken scan can be located
 * without a debugger. They never feed the render path.
 * ==========================================================================*/

/* WEM dictionary table used by several probes: offset + label. */
static const struct { unsigned off; const char* label; } k_wem_dicts[] = {
    { RR_OFF_WEM_BATTLE_CHARS,  "battleCharacters" },
    { RR_OFF_WEM_CONTAINERS,    "containers"       },
    { RR_OFF_WEM_DOORS,         "doors"            },
    { RR_OFF_WEM_DROPPED_LOOT,  "droppedLoot"      },
    { RR_OFF_WEM_VEHICLE_LOOT,  "vehicleLoot"      },
    { RR_OFF_WEM_LOOT_NODES,    "lootNodes"        },
    { RR_OFF_WEM_STORAGES,      "storages"         },
    { RR_OFF_WEM_PLOT_CONTAINERS,"plotContainers"  },
    { RR_OFF_WEM_SAFE_DOORS,    "safeDoors"        },
    { RR_OFF_WEM_LOCATION_DOORS,"locationDoors"    },
    { RR_OFF_WEM_BUILDER_DOORS, "builderDoors"     },
    { RR_OFF_WEM_CRYPTO_WB,     "cryptoWorkbench"  },
    { RR_OFF_WEM_CARGO_OPEN_WB, "cargoOpenWb"      },
    { RR_OFF_WEM_MONEY_WB,      "moneyWb"          },
    { RR_OFF_WEM_FIRST_AID,     "firstAid"         },
    { RR_OFF_WEM_COP_EQUIP,     "copEquip"         },
    { RR_OFF_WEM_COP_REWARD,    "copReward"        },
    { RR_OFF_WEM_CASH_NODES,    "cashNodes"        },
    { RR_OFF_WEM_PLOT_LOOTS,    "plotLoots"        },
    { RR_OFF_WEM_CARGOS,        "cargos"           },
};

/* --worldprobe: the world anchor and its dictionaries as seen right now. */
void game_world_probe(FILE* f) {
    if (!f) return;
    fprintf(f, "world=0x%llX class_world=0x%llX pid=%u\n",
            (unsigned long long)g_world, (unsigned long long)g_k_world, g_rr_pid);
    if (!PL(g_world)) { fprintf(f, "no world anchor\n"); return; }
    uint64_t klass = rr_u64(g_world);
    char cn[96] = "?";
    if (PL(klass)) u_class_name(klass, cn, sizeof cn);
    fprintf(f, "world class='%s' matches=%d\n", cn, rr_u64(g_world) == g_k_world);
    for (size_t s = 0; s < sizeof(k_wem_dicts) / sizeof(k_wem_dicts[0]); ++s) {
        uint64_t dict = rr_u64(g_world + k_wem_dicts[s].off), entries = 0;
        int n = 0, stride = 0;
        int ok = u_dict(dict, &n, &entries, &stride);
        fprintf(f, "  %-16s off=0x%02X dict=0x%llX ok=%d n=%d stride=0x%X\n",
                k_wem_dicts[s].label, k_wem_dicts[s].off,
                (unsigned long long)dict, ok, n, stride);
    }
}

/* --mrscan: metadata-registration scan. il2cpp keeps a type-key hash table of
 * instances at UnityPlayer+0x2230768 (see typeinfo_find); this probe lists
 * every WorldEntitiesModel-shaped hit so a broken class resolution is visible
 * even when the dictionary chain fails. */
void game_mr_scan(FILE* f) {
    if (!f) return;
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) { fprintf(f, "no engine\n"); return; }
    uint64_t root = rr_u64(up + 0x2230768ULL);
    fprintf(f, "typeinfo root=0x%llX\n", (unsigned long long)root);
    if (!PL(root)) return;
    uint64_t entries = rr_u64(root);
    uint32_t mask = rr_u32(root + 8);
    if (!PL(entries) || mask == 0 || mask > 0x40000) { fprintf(f, "bad table\n"); return; }
    uint64_t bytes = ((uint64_t)mask + 1) * 0x18ULL;
    static uint8_t buf[0x10000];
    int shown = 0;
    for (uint64_t off = 0; off < bytes && shown < 64; off += sizeof(buf)) {
        size_t n = (size_t)((bytes - off) < sizeof(buf) ? (bytes - off) : sizeof(buf));
        n -= n % 0x18;
        if (n < 0x18) break;
        if (!rr_read(entries + off, buf, n)) continue;
        for (size_t i = 0; i + 0x18 <= n && shown < 64; i += 0x18) {
            uint32_t key; memcpy(&key, buf + i + 8, 4);
            if (key == 0xFFFFFFFFu) continue;
            uint64_t value; memcpy(&value, buf + i + 0x10, 8);
            if (!PL(value)) continue;
            uint64_t node = rr_u64(value + 8);
            if (!PL(node) || node == value) continue;
            for (int step = 0; step < 32 && PL(node) && node != value && shown < 64; ++step) {
                uint64_t payload = rr_u64(node + 0x10);
                if (PL(payload)) {
                    uint64_t cls = rr_u64(payload);
                    char cn[96] = {0};
                    if (PL(cls)) u_class_name(cls, cn, sizeof cn);
                    if (strstr(cn, "WorldEntitiesModel") || strstr(cn, "BattleCharacterModel")) {
                        fprintf(f, "  hit class='%s' obj=0x%llX\n", cn, (unsigned long long)payload);
                        ++shown;
                    }
                }
                node = rr_u64(node + 8);
            }
        }
    }
    fprintf(f, "shown=%d\n", shown);
}

/* --typescan: resolve the core classes and print where each came from. */
void game_type_scan(FILE* f) {
    if (!f) return;
    find_heap_regions();          /* collect_hits needs the region list */
    const char* names[] = {
        "WorldEntitiesModel", "BattleCharacterModel", nx_join2("Cam","eraModel"),
        "TimeModel", "BattleAimTargetUpdater", "UnityEntry",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        uint64_t k = resolve_class(names[i]);
        fprintf(f, "%-28s class=0x%llX (%s)\n", names[i],
                (unsigned long long)k, g_dbg);
    }
    fprintf(f, "cached: k_world=0x%llX k_char=0x%llX k_cam=0x%llX\n",
            (unsigned long long)g_k_world, (unsigned long long)g_k_char,
            (unsigned long long)g_k_cam);
}

/* --findwem: sweep the instance range for WorldEntitiesModel objects and
 * validate each candidate's dictionary table. */
void game_findwem(FILE* f) {
    if (!f) return;
    find_heap_regions();          /* probes run outside game_init */
    uint64_t k = g_k_world ? g_k_world : resolve_class("WorldEntitiesModel");
    fprintf(f, "k_world=0x%llX inst=0x%llX..0x%llX regs=%d\n", (unsigned long long)k,
            (unsigned long long)g_inst_lo, (unsigned long long)g_inst_hi, g_nregions);
    if (!PL(k)) return;
    /* Scan every heap REGION (like collect_hits), not just g_inst_lo/hi:
     * the GC heap can sit anywhere (0x1AB.., 0x1F38.., 0x7FFB..), and the
     * GameAssembly-derived instance window misses it entirely. */
    int found = 0;
    static uint8_t buf[0x10000];
    for (int r = 0; r < g_nregions && found < 16; ++r) {
        const RR_HEAP* rg = &g_regions[r];
        if (rg->size < 0x10000) continue;                       /* tiny pool */
        if (rg->base >= g_module && rg->base < g_module + (uint64_t)g_module_size) continue;
        for (uint64_t a = rg->base; a < rg->base + rg->size && found < 16; a += sizeof(buf)) {
            size_t n = (size_t)((rg->base + rg->size - a) < sizeof(buf) ? (rg->base + rg->size - a) : sizeof(buf));
            if (!rr_read(a, buf, n)) break;
            for (size_t i = 0; i + 8 <= n && found < 32; i += 8) {
                uint64_t v; memcpy(&v, buf + i, 8);
                if (v != k) continue;
                uint64_t p = a + i;
                uint64_t dict = rr_u64(p + RR_OFF_WEM_BATTLE_CHARS);
                int cnt = 0, stride = 0; uint64_t entries = 0;
                int ok = u_dict(dict, &cnt, &entries, &stride);
                fprintf(f, "wem=0x%llX battleChars(+0x%X) ok=%d n=%d\n",
                        (unsigned long long)p, RR_OFF_WEM_BATTLE_CHARS, ok, cnt);
                /* v1.3.0 field-shift check: probe any offset for a live
                 * Dictionary-shaped field, roster_live style. */
                for (uint64_t o = 0x10; o <= 0xC0 && !ok; o += 8) {
                    uint64_t d2 = rr_u64(p + o);
                    if (!dict_looks_valid(d2)) continue;
                    int n2 = 0; uint64_t e2 = 0;
                    if (u_dict(d2, &n2, &e2, NULL) && n2 > 0) {
                        char nm[64] = {0};
                        uint64_t kc = rr_u64(d2);
                        if (PL(kc)) u_class_name(kc, nm, sizeof nm);
                        fprintf(f, "  live-dict at +0x%llX dict=0x%llX n=%d class='%s'\n",
                                (unsigned long long)o, (unsigned long long)d2, n2, nm);
                        ++ok;
                    }
                }
                ++found;
            }
        }
    }
    fprintf(f, "found=%d\n", found);
}

/* --entrydiag: the UnityEntry chain the worker prefers over heap scans. */
void game_entry_diag(FILE* f) {
    if (!f) return;
    ENTRY_ROOTS roots;
    if (!entry_roots(&roots)) { fprintf(f, "entry_roots failed\n"); }
    else {
        fprintf(f, "world=0x%llX battle=0x%llX cam=0x%llX bm=0x%llX views=0x%llX\n",
                (unsigned long long)roots.world, (unsigned long long)roots.battle,
                (unsigned long long)roots.camera, (unsigned long long)roots.battle_model,
                (unsigned long long)roots.views);
    }
    fprintf(f, "current: world=0x%llX battle=0x%llX cam_obj=0x%llX\n",
            (unsigned long long)g_world, (unsigned long long)g_battle,
            (unsigned long long)g_cam_obj);
}

/* --entryclass: what the class-based entry resolution sees. */
void game_entryclass_scan(FILE* f) {
    if (!f) return;
    ENTRY_ROOTS roots;
    int ok = entry_roots_class(&roots);
    fprintf(f, "entry_roots_class=%d world=0x%llX battle=0x%llX cam=0x%llX\n",
            ok, (unsigned long long)roots.world, (unsigned long long)roots.battle,
            (unsigned long long)roots.camera);
}

/* --classfind NAME: resolve one class and dump its instance count. */
void game_set_probe_class(const char* name) {
    snprintf(g_probe_class_name, sizeof g_probe_class_name, "%s", name ? name : "");
}
void game_classfind(FILE* f) {
    if (!f) return;
    find_heap_regions();          /* collect_hits needs the region list */
    {   /* Direct pattern scan over the metadata mapping: isolates whether
         * the scan transport (rr_read 64K chunks) or the region walk is
         * what misses the class-name string. */
        static uint8_t buf[0x10000];
        int direct = 0;
        for (uint64_t a = 0x1FB9B000000ULL; a < 0x1FB9B000000ULL + 0x1EA3000ULL;
             a += sizeof(buf)) {
            size_t n = 0x10000;
            if (a + n > 0x1FB9B000000ULL + 0x1EA3000ULL)
                n = (size_t)(0x1FB9B000000ULL + 0x1EA3000ULL - a);
            if (!rr_read(a, buf, n)) { fprintf(f, "direct read fail 0x%llX\n", (unsigned long long)a); continue; }
            for (size_t i = 0; i + 10 <= n; i++)
                if (memcmp(buf + i, "WorldModel", 10) == 0) {
                    fprintf(f, "direct hit 0x%llX\n", (unsigned long long)(a + i));
                    ++direct;
                }
        }
        fprintf(f, "direct=%d\n", direct);
    }
    const char* want = g_probe_class_name;
    if (!want || !*want) { fprintf(f, "no class name given\n"); return; }
    uint64_t k = resolve_class(want);
    fprintf(f, "%s class=0x%llX (%s)\n", want, (unsigned long long)k, g_dbg);
    {   /* Diagnostic: where did the name-string hits land? A hit in a
         * MEM_MAPPED RO region is the metadata file mapping (v39 class-name
         * source); a hit in MEM_PRIVATE RW is the managed string heap. */
        LONG nh = g_nhits < MAX_HITS ? g_nhits : MAX_HITS;
        for (LONG i = 0; i < nh && i < 6; ++i) {
            RR_REGION rg;
            const char* kind = rr_query_region(g_hits[i], &rg)
                ? ((rg.type == 0x40000) ? "MAPPED" : "PRIVATE") : "?";
            fprintf(f, "  hit[%ld]=0x%llX %s\n", i, (unsigned long long)g_hits[i], kind);
        }
        for (int c = 0; c < g_ncands; ++c)
            fprintf(f, "  cand[%d]=0x%llX\n", c, (unsigned long long)g_cands[c]);
    }
    if (!PL(k)) return;
    /* Region-wide instance scan: [obj+0] == classptr marks a live object;
     * the GameAssembly-derived inst window misses the GC heap. */
    int found = 0;
    static uint8_t buf[0x10000];
    for (int r = 0; r < g_nregions && found < 32; ++r) {
        const RR_HEAP* rg = &g_regions[r];
        if (rg->size < 0x10000) continue;
        if (rg->base >= g_module && rg->base < g_module + (uint64_t)g_module_size) continue;
        for (uint64_t a = rg->base; a < rg->base + rg->size && found < 32; a += sizeof(buf)) {
            size_t n = (size_t)((rg->base + rg->size - a) < sizeof(buf) ? (rg->base + rg->size - a) : sizeof(buf));
            if (!rr_read(a, buf, n)) break;
            for (size_t i = 0; i + 8 <= n && found < 32; i += 8) {
                uint64_t v; memcpy(&v, buf + i, 8);
                if (v != k) continue;
                fprintf(f, "  inst=0x%llX\n", (unsigned long long)(a + i));
                ++found;
            }
        }
    }
    fprintf(f, "found=%d\n", found);
}

/* --classarray: dump the il2cpp class array (typeinfo table) class names. */
void game_classarray(FILE* f) {
    if (!f) return;
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) { fprintf(f, "no engine\n"); return; }
    uint64_t root = rr_u64(up + 0x2230768ULL);
    if (!PL(root)) { fprintf(f, "no typeinfo root\n"); return; }
    uint64_t entries = rr_u64(root);
    uint32_t mask = rr_u32(root + 8);
    if (!PL(entries) || mask == 0 || mask > 0x40000) { fprintf(f, "bad table\n"); return; }
    uint64_t bytes = ((uint64_t)mask + 1) * 0x18ULL;
    static uint8_t buf[0x10000];
    int shown = 0;
    for (uint64_t off = 0; off < bytes && shown < 400; off += sizeof(buf)) {
        size_t n = (size_t)((bytes - off) < sizeof(buf) ? (bytes - off) : sizeof(buf));
        n -= n % 0x18;
        if (n < 0x18) break;
        if (!rr_read(entries + off, buf, n)) continue;
        for (size_t i = 0; i + 0x18 <= n && shown < 400; i += 0x18) {
            uint32_t key; memcpy(&key, buf + i + 8, 4);
            if (key == 0xFFFFFFFFu) continue;
            uint64_t value; memcpy(&value, buf + i + 0x10, 8);
            if (!PL(value)) continue;
            uint64_t node = rr_u64(value + 8);
            if (!PL(node) || node == value) continue;
            uint64_t payload = rr_u64(node + 0x10);
            if (!PL(payload)) continue;
            uint64_t cls = rr_u64(payload);
            char cn[96] = {0};
            if (PL(cls)) u_class_name(cls, cn, sizeof cn);
            fprintf(f, "  [%d] class='%s' obj=0x%llX\n", shown, cn, (unsigned long long)payload);
            ++shown;
        }
    }
    fprintf(f, "shown=%d\n", shown);
}

/* --espprobe: the ESP chain end to end — anchors, roster, one snapshot. */
void game_esp_probe(FILE* f) {
    if (!f) return;
    fprintf(f, "pid=%u world=0x%llX k_world=0x%llX k_char=0x%llX cam=0x%llX\n",
            g_rr_pid, (unsigned long long)g_world, (unsigned long long)g_k_world,
            (unsigned long long)g_k_char, (unsigned long long)g_cam_obj);
    fprintf(f, "roster: ncache=%d nvehicles=%d nmarkers=%d nloot=%d/%d gen=%u\n",
            g_ncache, g_nvehicles, g_nworld_markers, g_nloot[0], g_nloot[1], g_roster_gen);
    if (g_wem_dp) fprintf(f, "wem_dp=0x%llX wem_index=%d\n",
                          (unsigned long long)g_wem_dp, g_wem_index);
    RR_PLAYER tmp[8];
    RR_CAMERA cam;
    int n = game_snapshot(tmp, 8, &cam);
    fprintf(f, "snapshot n=%d cam.valid=%d cam.pos=(%.1f,%.1f,%.1f)\n", n,
            cam.valid, cam.pos.x, cam.pos.y, cam.pos.z);
    for (int i = 0; i < n; ++i)
        fprintf(f, "  [%d] id=%d local=%d pos=(%.1f,%.1f,%.1f) name='%s'\n",
                i, tmp[i].id, tmp[i].local, tmp[i].pos.x, tmp[i].pos.y, tmp[i].pos.z,
                tmp[i].name);
}

/* --codetest: execute the game's own il2cpp API resolution path and report
 * whether calling exported functions is possible at all. */
void game_codetest(FILE* f) {
    if (!f) return;
    uint64_t ga = 0; uint32_t gs = 0;
    if (!rr_module("GameAssembly.dll", &ga, &gs)) { fprintf(f, "no GameAssembly\n"); return; }
    fprintf(f, "GameAssembly=0x%llX size=0x%X\n", (unsigned long long)ga, gs);
    /* Exports exist but calling them from an external reader is unsafe (they
     * run game code on our thread); the probe only verifies they resolve. */
    static const char* fns[] = {
        "il2cpp_domain_get", "il2cpp_domain_get_assemblies",
        "il2cpp_class_from_name", "il2cpp_class_get_fields",
    };
    for (size_t i = 0; i < sizeof(fns) / sizeof(fns[0]); ++i) {
        uint64_t up = 0; uint32_t us2 = 0;
        int ok = rr_module("GameAssembly.dll", &up, &us2);
        /* Resolve by scanning the export directory is heavy; the helper DLL
         * (nexus_helper.c) does this properly from inside the process. Here we
         * only confirm the module is mapped. */
        fprintf(f, "  %s module_mapped=%d\n", fns[i], ok);
        (void)up; (void)us2;
    }
}

/* --dumpmodule: write a module image to disk for offline analysis. */
void game_dump_module(const char* path, FILE* f) {
    if (!f) return;
    uint64_t base = 0; uint32_t size = 0;
    const char* name = path && *path ? path : "GameAssembly.dll";
    if (!rr_module(name, &base, &size)) { fprintf(f, "module %s not found\n", name); return; }
    char out_path[MAX_PATH];
    snprintf(out_path, sizeof out_path, "%s.dump", name);
    FILE* o = fopen(out_path, "wb");
    if (!o) { fprintf(f, "cannot open %s\n", out_path); return; }
    /* Page-granular dump: a 64 KB rr_read of the module image failed flat
     * (live: "read failed at 0x7FFE68080000" on the first chunk) while 4 KB
     * and 16 KB reads of the same address succeed - the transfer, not the
     * pages, is what fails at large sizes. One unreadable page (guard page,
     * paged-out header) must not abort the whole 9 MB image either: zero-
     * fill it and log, so offline analysis gets the full VA layout. */
    static uint8_t buf[0x1000];
    uint64_t written = 0;
    uint32_t failed_pages = 0;
    for (uint64_t a = base; a < base + size; a += sizeof(buf)) {
        size_t n = (size_t)((base + size - a) < sizeof(buf) ? (base + size - a) : sizeof(buf));
        if (!rr_read(a, buf, n)) {
            memset(buf, 0, n);
            if (n == sizeof(buf)) failed_pages++;
            if ((failed_pages & 0x3FF) == 1)
                fprintf(f, "page read failed at 0x%llX (filled 0, %u so far)\n",
                        (unsigned long long)a, failed_pages);
        }
        fwrite(buf, 1, n, o);
        written += n;
    }
    fprintf(f, "pages failed: %u\n", failed_pages);
    fclose(o);
    fprintf(f, "dumped %s: 0x%llX / 0x%X bytes -> %s\n", name,
            (unsigned long long)written, size, out_path);
}

/* --inject PATH: load a DLL into the game through the standard loader
 * (rr_spawn). The DLL must match the target bitness. */
void game_inject_dll(const char* path, FILE* f) {
    if (!f) return;
    if (!path || !*path) { fprintf(f, "no dll path\n"); return; }
    char err[256] = {0};
    DWORD pid = rr_spawn_and_inject_dll(g_rr_pid, NULL, NULL, 0, path,
                                        "probe_inject", err, sizeof err);
    fprintf(f, "inject %s -> pid=%lu err='%s'\n", path, (unsigned long)pid, err);
}

/* --injecttest: the nexus_helper.dll round trip. The helper writes
 * %TEMP%\nexus_il2cpp.txt from inside the game; this reads it back. */
int game_helper_inject(void) {
    char dir[MAX_PATH], path[MAX_PATH];
    DWORD n = GetTempPathA(MAX_PATH, dir);
    if (!n) return 0;
    snprintf(path, sizeof path, "%snexus_il2cpp.txt", dir);
    DeleteFileA(path);
    char err[256] = {0};
    char self[MAX_PATH]; DWORD sn = GetModuleFileNameA(NULL, self, sizeof self);
    if (!sn) return 0;
    char* slash = strrchr(self, '\\');
    if (slash) *slash = 0;
    char dll[MAX_PATH];
    snprintf(dll, sizeof dll, "%s\\nexus_helper.dll", self);
    DWORD pid = rr_spawn_and_inject_dll(g_rr_pid, NULL, NULL, 0, dll,
                                        "nexus_helper", err, sizeof err);
    if (!pid) return 0;
    for (int i = 0; i < 40; ++i) {           /* helper writes async: wait */
        Sleep(250);
        FILE* f = fopen(path, "r");
        if (f) { fclose(f); return 1; }
    }
    return 0;
}
uint64_t game_helper_read_class(void) {
    char dir[MAX_PATH], path[MAX_PATH];
    DWORD n = GetTempPathA(MAX_PATH, dir);
    if (!n) return 0;
    snprintf(path, sizeof path, "%snexus_il2cpp.txt", dir);
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    char line[256]; uint64_t cls = 0;
    while (fgets(line, sizeof line, f)) {
        char* nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
        if (strncmp(line, "class=", 6) == 0) cls = strtoull(line + 6, NULL, 0);
    }
    fclose(f);
    return cls;
}
int game_helper_stage(void) {
    char dir[MAX_PATH], path[MAX_PATH];
    DWORD n = GetTempPathA(MAX_PATH, dir);
    if (!n) return -1;
    snprintf(path, sizeof path, "%snexus_il2cpp.txt", dir);
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    char line[256]; int stage = 1;
    while (fgets(line, sizeof line, f)) {
        char* nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
        if (strncmp(line, "stage=", 6) == 0) stage = 2;   /* any stage line = helper ran */
    }
    fclose(f);
    return stage;
}
uint64_t game_helper_local_k32(void) {
    return (uint64_t)(uintptr_t)GetModuleHandleA("kernel32.dll");
}
uint64_t game_helper_target_k32(void) {
    uint64_t base = 0; uint32_t size = 0;
    return rr_module("kernel32.dll", &base, &size) ? base : 0;
}

/* Vehicle count for the espworld probe. */
int game_vehicle_count(void) {
    return g_vehicle_world == g_world ? g_nvehicles : 0;
}

/* --espworld: run the caches once and report the dictionary stats. */
void game_run_caches(void) {
    find_heap_regions();
    instance_scan(0, 0);
    cache_vehicles();
    cache_loot(1);
    cache_loot(2);
    cache_world_markers();
    cache_hide_objects();
}
void game_wm_stats(int* d, int* e, int* k, int* p) {
    if (d) *d = g_wm_dicts;
    if (e) *e = g_wm_entries;
    if (k) *k = g_wm_kinds;
    if (p) *p = g_wm_pos;
}

/* --espdp/--espindex: pin the world anchor and WEM dictionary manually. */
void game_set_wem_dp(uint64_t dp) { g_wem_dp = dp; }
void game_set_wem_index(int idx) { g_wem_index = idx; }

/* Manual world override for --espworld. */
void game_set_world_override(uint64_t w) {
    g_world = w;
    g_k_world = PL(w) ? u_klass(w) : 0;
}
uint64_t game_world_override(void) { return g_world; }


/* --tablescan: the typeinfo instance table root used to live at the fixed
 * RVA 0x2230768 in UnityPlayer.dll. A game update moved it, which breaks
 * every class resolution above. This probe scans UnityPlayer's image for
 * qwords that look like GC-heap pointers, dereferences each through the
 * driver and validates the (entries, mask) shape, then walks a slice of
 * the table and counts payloads whose class name resolves. The winner is
 * printed as a new RVA to hardcode. */
void game_table_scan(FILE* f) {
    if (!f) return;
    uint64_t up = 0; uint32_t us = 0;
    if (!rr_module(nx_join2("UnityPla","yer.dll"), &up, &us)) { fprintf(f, "no engine\n"); return; }
    static uint8_t img[0x100000];           /* 1 MB window at a time */
    int found = 0;
    for (uint64_t off = 0; off + 8 <= us && found < 4; off += sizeof(img)) {
        size_t n = (size_t)((us - off) < sizeof(img) ? (us - off) : sizeof(img));
        n &= ~(size_t)7;
        if (!rr_read(up + off, img, n)) continue;
        for (size_t i = 0; i + 8 <= n && found < 4; i += 8) {
            uint64_t root; memcpy(&root, img + i, 8);
            if (root < 0x100000000000ull || root >= 0x7FF000000000ull || (root & 0xF)) continue;
            uint64_t entries = 0; uint32_t mask = 0;
            if (!rr_read(root, &entries, 8)) continue;
            if (!rr_read(root + 8, &mask, 4)) continue;
            if (entries < 0x100000000000ull || entries >= 0x7FF000000000ull) continue;
            if (mask == 0 || mask > 0x40000 || (mask & (mask + 1)) != 0) continue;
            /* Shape is right: confirm the content. Walk the first 64 buckets
             * and count entries whose payload yields a readable class name. */
            int named = 0, checked2 = 0;
            uint64_t bytes2 = ((uint64_t)mask + 1) * 0x18ULL;
            uint64_t lim = bytes2 < 0x1000 ? bytes2 : 0x1000;
            static uint8_t tbl[0x1000];
            if (rr_read(entries, tbl, (size_t)lim)) {
                for (size_t t = 0; t + 0x18 <= (size_t)lim && checked2 < 64; t += 0x18) {
                    uint32_t key; memcpy(&key, tbl + t + 8, 4);
                    if (key == 0xFFFFFFFFu) continue;
                    uint64_t value; memcpy(&value, tbl + t + 0x10, 8);
                    if (!PL(value)) continue;
                    uint64_t node = rr_u64(value + 8);
                    if (!PL(node) || node == value) continue;
                    uint64_t payload = rr_u64(node + 0x10);
                    if (!PL(payload)) continue;
                    uint64_t cls = rr_u64(payload);
                    char cn[96] = {0};
                    if (PL(cls) && u_class_name(cls, cn, sizeof cn) && cn[0]) {
                        if (named < 8) fprintf(f, "  sample class='%s' payload=0x%llX\n",
                                               cn, (unsigned long long)payload);
                        ++named;
                    }
                    ++checked2;
                }
            }
            if (named >= 4) {
                fprintf(f, "TABLE rva=0x%llX root=0x%llX entries=0x%llX mask=0x%X named=%d/64\n",
                        (unsigned long long)(off + i), (unsigned long long)root,
                        (unsigned long long)entries, mask, named);
                ++found;
            }
        }
    }
    fprintf(f, "found=%d (old rva 0x2230768 gave root=0x%llX)\n", found,
            (unsigned long long)rr_u64(up + 0x2230768ULL));
}


/* --fullscan: force the broken-world fallback and run one object scan.
 * Validates the v1.3.0 fallback path end-to-end: resolves classes,
 * opens the gate (g_world_misses >= 12), runs instance_scan and
 * reports the resulting roster. */
void game_full_scan(FILE* f) {
    if (!f) return;
    find_heap_regions();
    if (!PL(g_module)) {
        uint32_t msz = 0; uint64_t mbase = 0;
        if (rr_module("GameAssembly.dll", &mbase, &msz)) { g_module = mbase; g_module_size = msz; }
    }
    if (PL(g_module)) {
        if (!PL(g_k_char)) {
            uint64_t k = rr_u64(g_module + RR_SF_BATTLECHARACTERMODEL);
            if (class_token_any(k)) g_k_char = k;
        }
        if (!PL(g_k_world)) {
            uint64_t k = rr_u64(g_module + RR_SF_WORLDENTITIESMODEL);
            if (class_token_any(k)) g_k_world = k;
        }
    }
    if (!PL(g_k_char)) g_k_char = resolve_class("BattleCharacterModel");
    if (!PL(g_k_world)) g_k_world = resolve_class("WorldEntitiesModel");
    fprintf(f, "k_char=0x%llX k_world=0x%llX regs=%d\n",
            (unsigned long long)g_k_char, (unsigned long long)g_k_world, g_nregions);
    if (!PL(g_k_char)) { fprintf(f, "no char class\n"); return; }
    {   /* Reproduce the live path first: resolve k_world the way
         * game_init does, then run find_world_instance and see whether
         * the miss counter moves. */
        g_k_world = resolve_world_class();
        fprintf(f, "resolve_world_class k=0x%llX\n", (unsigned long long)g_k_world);
        uint64_t w = find_world_instance();
        fprintf(f, "find_world_instance w=0x%llX wm=%ld\n",
                (unsigned long long)w,
                (long)InterlockedCompareExchange(&g_world_misses, 0, 0));
    }
    InterlockedExchange(&g_world_misses, 12);   /* open the fallback gate */
    int n = instance_scan(g_inst_lo, g_inst_hi);
    fprintf(f, "instance_scan n=%d stage=%d\n", n, g_stage_n);
    /* Name-based sweep: finds instances whose class word is a runtime
     * copy (the exact-compare scan misses them). */
    {
        g_scan_idx = 0;
        DWORD dl = GetTickCount() + 20000;
        InterlockedExchange(&g_scan_deadline, (LONG)dl);
        int nfound = 0;
        for (int r = 0; r < g_nregions; ++r) {
            const RR_HEAP* rg = &g_regions[r];
            if (rg->size < 0x10000) continue;
            if (rg->base >= g_module && rg->base < g_module + (uint64_t)g_module_size) continue;
            nfound += name_scan_region(rg->base, rg->base + rg->size, "BattleCharacterModel");
            if ((DWORD)GetTickCount() >= dl) { fprintf(f, "name scan budget at r=%d\n", r); break; }
        }
        InterlockedExchange(&g_scan_deadline, 0);
        fprintf(f, "name_scan found=%d idx=%d\n", nfound, (int)g_scan_idx);
        n = nfound;
    }
    for (int i = 0; i < n && i < 32; ++i) {
        uint64_t p = g_stage[i].obj;
        char nm[40] = {0};
        uint64_t tr = g_stage[i].tr;
        fprintf(f, "  [%d] obj=0x%llX id=%d tr=0x%llX local=%d\n",
                i, (unsigned long long)p, g_stage[i].id,
                (unsigned long long)tr, g_stage[i].local);
        (void)nm;
    }
    fprintf(f, "done n=%d ncache=%d\n", n, g_ncache);
}
