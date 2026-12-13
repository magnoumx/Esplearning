/* rr_scene.h - deterministic scene library for offline rendering tests.
 *
 * The point of this module is that a visual bug can be reproduced: same scene,
 * same tick, same bytes out. Everything here is driven by an explicit tick
 * counter and an explicit camera, never by wall-clock time, so a 30 fps run and
 * a 144 fps run produce the same picture at the same tick number.
 *
 * It is used two ways:
 *   2_src_port/rr_scene.c  - linked into the overlay for --demo
 *   2_src_port/scene_test.c - standalone, renders to PNG without a game
 */
#ifndef RR_SCENE_H
#define RR_SCENE_H

#include <stdint.h>
#include "rr_game.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Named scenarios. Add one here, add its builder below, and it becomes
 * reproducible from --demo --scene=<name> without touching anything else.
 */
typedef enum {
    SCENE_EMPTY = 0,
    SCENE_STAND,        /* one stationary player, centred */
    SCENE_WALK,         /* player walks a straight line */
    SCENE_RUN,          /* player runs, larger steps */
    SCENE_JUMP,         /* player arcs vertically */
    SCENE_CROUCH,       /* posture changes, head marker must follow */
    SCENE_ROTATE,       /* player orbits the camera */
    SCENE_CROWD,        /* 40 players, label de-confliction stress */
    SCENE_VEHICLES,     /* cars and helis with poses, outline + owner */
    SCENE_WORLD,        /* containers, doors, loot, mixed categories */
    SCENE_FOV_SWEEP,    /* camera FOV 40..120 across ticks */
    SCENE_CAMERA_MOVE,  /* camera pans and dollies */
    SCENE_TELEPORT,     /* a player jumps 30 m in one tick */
    SCENE_POSE_GAP,     /* a player's pose goes stale for N ticks */
    SCENE_GALLERY,      /* live asset preview: vehicles, loot, cards */
    SCENE_COUNT
} SCENE_ID;

/* Frame pacing presets, in ticks-per-second terms only. */
typedef enum {
    SCENE_FPS_30 = 30,
    SCENE_FPS_60 = 60,
    SCENE_FPS_120 = 120,
    SCENE_FPS_144 = 144
} SCENE_FPS;

typedef struct {
    SCENE_ID   id;
    uint32_t   tick;          /* monotonically increasing, drives everything  */
    int        fps;           /* pacing hint; does not change scene content  */
    float      fov;           /* degrees                                      */
    int        width, height; /* surface size                                 */
} SCENE_INPUT;

typedef struct {
    uint32_t   seq;           /* publication sequence number                  */
    uint32_t   tick;
    uint32_t   camera_sample_tick;   /* tick the camera was sampled at       */
    int        entities;
    int        camera_valid;
} SCENE_FRAME_INFO;

/* Fills `out` with the scene's entities and `cam` with its camera.
 * Returns the entity count. Deterministic for a given (id, tick).
 */
int scene_build(const SCENE_INPUT* in, RR_PLAYER* out, int max, RR_CAMERA* cam);

/* Name <-> id, for --scene=<name> and for test reports. */
const char* scene_name(SCENE_ID id);
SCENE_ID    scene_from_name(const char* name);

/* Iterates every available scenario name, for --scene=list. Returns 0 at end. */
const char* scene_enumerate(int index);

#ifdef __cplusplus
}
#endif

#endif /* RR_SCENE_H */
