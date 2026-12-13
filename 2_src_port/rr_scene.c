/* rr_scene.c - deterministic scene builders. See rr_scene.h.
 *
 * Every builder is a pure function of (id, tick): no clock reads, no rand(),
 * no accumulated state. That is what lets a 30 fps capture and a 144 fps
 * capture be compared frame for frame.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "rr_scene.h"

#define SCENE_PI 3.14159265f

static const char* const k_scene_names[SCENE_COUNT] = {
    "empty", "stand", "walk", "run", "jump", "crouch", "rotate", "crowd",
    "vehicles", "world", "fov_sweep", "cam_move", "teleport", "pose_gap", "gallery"
};

const char* scene_name(SCENE_ID id) {
    if (id < 0 || id >= SCENE_COUNT) return "empty";
    return k_scene_names[id];
}

SCENE_ID scene_from_name(const char* name) {
    if (!name) return SCENE_STAND;
    for (int i = 0; i < SCENE_COUNT; ++i)
        if (!strcmp(name, k_scene_names[i])) return (SCENE_ID)i;
    return SCENE_STAND;
}

const char* scene_enumerate(int index) {
    if (index < 0 || index >= SCENE_COUNT) return NULL;
    return k_scene_names[index];
}

/* ---- helpers ---------------------------------------------------------- */

static void player_init(RR_PLAYER* p, int i, float x, float y, float z) {
    memset(p, 0, sizeof(*p));
    p->addr = 0x2000 + (uint64_t)i;
    p->id = 200 + i;
    p->pos = (RR_V3){ x, y, z };
    p->head = (RR_V3){ x, y + 1.75f, z };
    p->health = 100;
    p->valid = 1;
    p->armor = (i % 3) * 30;
    p->crouch = (p->armor > 40) ? 1 : 0;
    p->full_rig = 1;
    snprintf(p->name, sizeof p->name, "SCENE %02d", i);
    snprintf(p->role, sizeof p->role, "%s",
             (i % 4 == 0) ? "police" : (i % 4 == 1) ? "robber" : "civilian");
    if (i % 5 == 0) p->relationships |= RR_REL_CLAN;
    if (i % 7 == 0) p->relationships |= RR_REL_PARTY;
    /* A believable skeleton so the renderer has real segments to draw: a
     * vertical spine with arms and legs. Optional joints stay as the head. */
    p->nbones = 8;
    for (int b = 0; b < 8; ++b) {
        p->bone[b][0] = x;
        p->bone[b][1] = y + 0.30f * (float)b;
        p->bone[b][2] = z;
    }
    p->bone_group[0] = 7;   /* head    */
    p->bone_group[1] = 6;   /* neck    */
    p->bone_group[2] = 5;   /* chest   */
    p->bone_group[3] = 3;   /* pelvis  */
    /* Every scene has one confirmed local player: the radar needs it to place
     * the HUD, and without it the radar path drew nothing and the digest was
     * zero for that component.
     */
    if (i == 0) {
        p->local = RR_LOCAL_CONFIRMED;
        p->relationships |= RR_REL_CLAN;
        snprintf(p->name, sizeof p->name, "YOU");
    }
}

static void camera_default(RR_CAMERA* cam, float fov) {
    memset(cam, 0, sizeof(*cam));
    cam->pos = (RR_V3){ 0.0f, 1.7f, 0.0f };
    cam->fwd = (RR_V3){ 0.0f, 0.0f, 1.0f };
    cam->right = (RR_V3){ 1.0f, 0.0f, 0.0f };
    cam->up = (RR_V3){ 0.0f, 1.0f, 0.0f };
    cam->rot.w = 1.0f;
    cam->fov = fov > 10.0f ? fov : 70.0f;
    cam->valid = 1;
}

static void camera_look(RR_CAMERA* cam, RR_V3 from, RR_V3 at) {
    cam->pos = from;
    float dx = at.x - from.x, dy = at.y - from.y, dz = at.z - from.z;
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (len < 0.001f) { cam->fwd = (RR_V3){ 0, 0, 1 }; return; }
    cam->fwd = (RR_V3){ dx / len, dy / len, dz / len };
    cam->right = (RR_V3){ cam->fwd.z, 0.0f, -cam->fwd.x };
    float rl = sqrtf(cam->right.x * cam->right.x + cam->right.z * cam->right.z);
    if (rl > 0.001f) { cam->right.x /= rl; cam->right.z /= rl; }
    cam->up = (RR_V3){ 0, 1, 0 };
    cam->valid = 1;
}

static void vehicle_init(RR_PLAYER* p, int i, float x, float z, const char* name, int kind) {
    player_init(p, i, x, 0.0f, z);
    /* The camera sits at the origin looking down +Z; without this the card
     * printed a stale/zero distance and the range filters had nothing to read. */
    p->dist = sqrtf(x * x + z * z);
    p->is_vehicle = kind;
    p->vehicle_cham_valid = 1;
    p->vehicle_rendered = 1;
    p->vehicle_speed = 8.0f + (float)i;
    snprintf(p->name, sizeof p->name, "%s", name);
    snprintf(p->role, sizeof p->role, "%s", (i & 1) ? "robber" : "police");
    /* Identity pose: cars point down +Z, a reasonable default. */
    static const float identity[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };
    memcpy(p->vehicle_pose, identity, sizeof identity);
    p->vehicle_pose[3] = x;
    p->vehicle_pose[7] = 0.6f;
    p->vehicle_pose[11] = z;
}

static void marker_init(RR_PLAYER* p, int i, float x, float z, int kind, const char* label) {
    player_init(p, i, x, 0.0f, z);
    p->is_loot = kind;
    p->loot_rarity = 1 + (i % 6);
    p->loot_value = 50 + i * 25;
    snprintf(p->name, sizeof p->name, "%s", label);
}

/* ---- builders --------------------------------------------------------- */

static int build_single(SCENE_ID id, uint32_t tick, RR_PLAYER* out, int max,
                        RR_CAMERA* cam) {
    if (max < 1) return 0;
    camera_default(cam, 70.0f);
    float t = (float)tick * (1.0f / 60.0f);     /* seconds at 60 Hz reference */
    float x = 0.0f, y = 0.0f, z = 12.0f;

    switch (id) {
    case SCENE_WALK:
        x = sinf(t * 0.8f) * 4.0f;
        z = 12.0f + cosf(t * 0.8f) * 2.0f;
        break;
    case SCENE_RUN:
        x = sinf(t * 2.4f) * 9.0f;
        z = 14.0f + cosf(t * 2.4f) * 6.0f;
        break;
    case SCENE_JUMP: {
        /* A parabola with a 1.2 s period: reproducible arcs to compare. */
        float phase = fmodf(t, 1.2f) / 1.2f;
        y = 2.2f * 4.0f * phase * (1.0f - phase);
        break;
    }
    case SCENE_CROUCH: {
        /* Posture alternates every 30 ticks; a head marker that ignores the
         * crouch flag lands 40 cm too high. */
        int crouched = (tick / 30) & 1;
        y = crouched ? -0.45f : 0.0f;
        break;
    }
    case SCENE_ROTATE:
        x = sinf(t * 1.0f) * 10.0f;
        z = 12.0f + cosf(t * 1.0f) * 10.0f;
        break;
    case SCENE_TELEPORT:
        /* One 30 m jump at tick 45, then it stays: a discontinuity test. */
        z = (tick >= 45) ? 42.0f : 12.0f;
        break;
    case SCENE_POSE_GAP:
        /* Normal until tick 40, then the pose stops updating for 40 ticks. */
        z = (tick >= 40 && tick < 80) ? 12.0f : 12.0f + (float)(tick % 40) * 0.1f;
        break;
    default:
        break;
    }

    player_init(&out[0], 0, x, y, z);
    out[0].dist = sqrtf(z * z + y * y);
    return 1;
}

static int build_crowd(uint32_t tick, RR_PLAYER* out, int max, RR_CAMERA* cam) {
    camera_default(cam, 75.0f);
    int n = max < 40 ? max : 40;
    float t = (float)tick * (1.0f / 60.0f);
    for (int i = 0; i < n; ++i) {
        float ring = 8.0f + (float)(i % 8) * 4.0f;
        float a = (float)i * (2.0f * SCENE_PI / (float)n) + t * 0.3f;
        float x = sinf(a) * ring;
        float z = 14.0f + cosf(a) * ring;
        player_init(&out[i], i, x, 0.0f, z);
        out[i].dist = sqrtf(x * x + z * z);
    }
    return n;
}

static int build_vehicles(uint32_t tick, RR_PLAYER* out, int max, RR_CAMERA* cam) {
    camera_default(cam, 70.0f);
    int n = 0;
    if (max < 1) return 0;
    float t = (float)tick * (1.0f / 60.0f);
    vehicle_init(&out[n++], 0, -10.0f, 14.0f, "Longhorn Wild", 1);
    if (n < max) vehicle_init(&out[n++], 1, 0.0f, 22.0f, "Buletti Soltempra", 1);
    if (n < max) vehicle_init(&out[n++], 2, 10.0f, 14.0f, "Longhorn Titan", 1);
    if (n < max) vehicle_init(&out[n++], 3, 6.0f, 30.0f, "Police Romanov R22", 2);
    if (n < max) {
        vehicle_init(&out[n], 4, -14.0f, 38.0f, "Fukurou Tensa", 1);
        out[n].vehicle_speed = 22.0f;
        ++n;
    }
    (void)t;
    return n;
}

static int build_world(uint32_t tick, RR_PLAYER* out, int max, RR_CAMERA* cam) {
    camera_default(cam, 70.0f);
    int n = 0;
    struct { float x, z; int kind; const char* label; } items[] = {
        { -4.0f, 10.0f, 3, "Container" },
        {  0.0f, 12.0f, 4, "Door"       },
        {  4.0f, 10.0f, 5, "Dropped"    },
        { -8.0f, 16.0f, 1, "Loot"       },
        {  8.0f, 16.0f, 2, "Node"       },
        { -2.0f, 20.0f, 20, "Cam"    },
        {  2.0f, 20.0f, 21, "Alarm"     },
        { -6.0f, 24.0f, 24, "ATM"       },
        {  6.0f, 24.0f, 26, "Storage"   },
        {  0.0f, 28.0f, 30, "Crypto"    },
    };
    int count = (int)(sizeof items / sizeof items[0]);
    for (int i = 0; i < count && n < max; ++i, ++n)
        marker_init(&out[n], i, items[i].x, items[i].z, items[i].kind, items[i].label);
    return n;
}

int scene_build(const SCENE_INPUT* in, RR_PLAYER* out, int max, RR_CAMERA* cam) {
    if (!in || !out || !cam || max <= 0) return 0;
    memset(out, 0, sizeof(RR_PLAYER) * (size_t)max);

    switch (in->id) {
    case SCENE_EMPTY:
        camera_default(cam, in->fov > 10.0f ? in->fov : 70.0f);
        return 0;
    case SCENE_CROWD:      return build_crowd(in->tick, out, max, cam);
    case SCENE_VEHICLES:   return build_vehicles(in->tick, out, max, cam);
    case SCENE_WORLD:      return build_world(in->tick, out, max, cam);
    case SCENE_GALLERY: {
        int n = build_vehicles(in->tick, out, max, cam);
        struct { float x, z; int kind; const char* label; } loot[] = {
            { -7.0f, 10.0f, 1, "Cash" },
            { -3.5f, 10.0f, 1, "Medkit" },
            {  0.0f, 10.0f, 1, "Armor" },
            {  3.5f, 10.0f, 3, "Container" },
            {  7.0f, 10.0f, 1, "Crypto" },
            { -5.0f, 18.0f, 1, "Weapon" },
        };
        int lc = (int)(sizeof loot / sizeof loot[0]);
        for (int i = 0; i < lc && n < max; ++i, ++n)
            marker_init(&out[n], 100 + i, loot[i].x, loot[i].z, loot[i].kind, loot[i].label);
        return n;
    }
    case SCENE_FOV_SWEEP: {
        int n = build_single(SCENE_STAND, in->tick, out, max, cam);
        /* 40..120 degrees over 80 ticks, then back: a smooth sweep. */
        float phase = fmodf((float)in->tick, 160.0f) / 160.0f;
        cam->fov = 40.0f + 80.0f * (phase < 0.5f ? phase * 2.0f : (1.0f - phase) * 2.0f);
        return n;
    }
    case SCENE_CAMERA_MOVE: {
        int n = build_single(SCENE_STAND, in->tick, out, max, cam);
        float t = (float)in->tick * (1.0f / 60.0f);
        camera_look(cam, (RR_V3){ sinf(t) * 6.0f, 1.7f + sinf(t * 0.7f) * 0.4f, 0.0f },
                    out[0].head);
        return n;
    }
    default:
        return build_single(in->id, in->tick, out, max, cam);
    }
}
