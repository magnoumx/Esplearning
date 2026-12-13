/* rr_render_internal.h - the seams between the renderer's feature modules.
 *
 * Each feature lives in its own file so it can be read, tested and changed
 * alone. This header is the only coupling between them: it declares the few
 * entry points one module calls in another.
 */
#ifndef RR_RENDER_INTERNAL_H
#define RR_RENDER_INTERNAL_H

#include "gpu.h"
#include "menu_bridge.h"
#include "rr_game.h"
#include "rr_cham_model.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The last rendered pose for a rig, held so a read gap does not snap the
 * body back to the replicated transform. Defined once here because both the
 * skin module and the orchestrator resolve it.
 */
typedef struct {
    uint64_t object, rig;
    int32_t id;
    uint32_t sampled_at;
    uint32_t last_used;
    int crouch, dead, inveh, full_rig;
    RR_V3 root;
    RR_V3 diag_delta, diag_bone;
    int diag_have_delta, diag_have_bone;
    RR_V3 diag_shape[3], diag_shape_older[3];
    int diag_shape_count;
    RR_V3 anchors[RR_MAX_BONES + 2]; /* feet, head, then skeleton points */
    float skin[RR_CHAM_BONES][12];
} CHAM_VISUAL_POSE;

/* One resolved contact. Built once per player so the box, the health bar, the
 * head dot and the plates share the projection, the colour and the line width
 * instead of recomputing them.
 */
typedef struct {
    const RR_PLAYER* p;
    const BR_Config* b;
    RGBA   col;
    float  fx, fy;      /* feet, screen space        */
    float  hx, hy;      /* head, screen space        */
    float  bx, by, bw, bh;  /* box rectangle         */
    float  line_w;
    int    vw, vh;
} CONTACT;

void boxes_draw(const CONTACT* c, int vw, int vh);
void plates_draw(const CONTACT* c, int* plates_drawn);

/* Role gating is shared by every feature that filters contacts. */
int  role_distance_cap(const char* role, const BR_Config* b);
int  role_allowed(const char* role, const BR_Config* b);

/* skin: skeletal overlay, chams and the rig diagnostics */
const CHAM_VISUAL_POSE* cham_visual_pose(const RR_PLAYER* p);
int  mesh_highlight(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh, RGBA color);
void draw_full_skeleton(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh);
void skin_draw_skeleton(const CONTACT* c, const RR_CAMERA* cam, int vw, int vh, int look_on);
void hitboxes_draw(const CONTACT* c, const RR_CAMERA* cam, int vw, int vh);

/* radar: minimap contacts and the world-prop visibility rules it shares */
int  world_marker_visible(const RR_PLAYER* p, const BR_Config* b);
int  local_vehicle_id(const RR_PLAYER* arr, int n);
void draw_radar(const RR_PLAYER* arr, int n, const RR_CAMERA* cam,
                int vw, int vh, const BR_Config* b);

/* vehicles: body outline, class glyph and chams */
void draw_vehicle_cham(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh);
void draw_vehicle_outline(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh,
                          RGBA color, float weight);
void draw_vehicle_icon(float cx, float cy, int kind, RGBA color, float dist,
                       const char* name);
void draw_vehicle_marker(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh);

/* loot and off-screen arrows */
void draw_loot(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh);
void draw_oof(const RR_PLAYER* arr, int n, const RR_CAMERA* cam,
              int vw, int vh, const BR_Config* b);

#ifdef __cplusplus
}
#endif

#endif /* RR_RENDER_INTERNAL_H */
