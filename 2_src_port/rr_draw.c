/* rr_draw.c - Render ROB RUN snapshots with the gpu.cpp drawing interface.
 *
 * The frame includes player labels, boxes, radar, world markers, vehicle hulls
 * and a skinned reference body. Full-rig poses are filtered in world space
 * before projection. When a rig is unavailable, estimated body points keep
 * basic markers visible. rr_game.c supplies snapshots; this module draws them.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#include "gpu.h"
#include "menu_bridge.h"
#include "rr_game.h"
#include "rr_draw.h"
#include "rr_cham_model.h"
#include "rr_body_joints.h"
#include "rr_vehicle_cham_model.h"
#include "rr_icons.h"
#include "rr_auth.h"

extern LONG g_aim_cx, g_aim_cy;   /* published by the aim worker */
extern volatile LONG g_aim_valid;

/* defined below; the radar draws before them */
static RGBA loot_color(const RR_PLAYER* p);
static RGBA world_kind_color(int kind);

static float label_place(float cx, float y, float w, float h, float* out_x);

#include "nexus_theme.h"

static RGBA slot_color(int i) {
    BR_Config* b = br_get();
    if (i < 0 || i >= BR_COLOR_COUNT) return NX_RGB(NX_TEXT);
    const unsigned char* c = b->color[i].rgb;
    return RARGB(255, c[0], c[1], c[2]);
}

/* Everything on screen is drawn from the Nexus ramp: one green signal for a
 * neutral contact, red for a hostile role, blue for police, mute for the rest.
 * Slot colors still win where the user picked one explicitly.
 */
static RGBA role_color(const char* role) {
    if (strstr(role, "cop")) return slot_color(2);
    if (strstr(role, "robber")) return slot_color(1);
    if (strstr(role, "hubber") || strstr(role, "civilian")) return slot_color(3);
    if (strstr(role, "citizen")) return slot_color(3);
    return 0;
}

static RGBA player_color(const RR_PLAYER* p) {
    if (p->relationships & RR_REL_CLAN) return slot_color(4);
    if (p->relationships & RR_REL_POLICE) return slot_color(2);
    if (p->dead) return slot_color(5);
    if (p->local) return slot_color(4);
    return role_color(p->role);
}

/* Role gate: every role class has its own switch so a player can hide the
 * civilians they do not care about. Unknown roles pass.
 */
/* Per-role render distance in metres; 0 falls back to the global cap. */
static int role_distance_cap(const char* role, const BR_Config* b) {
    int own = 0;
    if (strstr(role, "cop")) own = b->dist_cop;
    else if (strstr(role, "robber")) own = b->dist_robber;
    else if (strstr(role, "citizen") || strstr(role, "civilian") || strstr(role, "hubber"))
        own = b->dist_citizen;
    if (own > 0) return own;
    return b->max_distance;
}

static int role_allowed(const char* role, const BR_Config* b) {
    if (strstr(role, "cop"))     return b->show_cop;
    if (strstr(role, "robber"))  return b->show_robber;
    if (strstr(role, "prisoner"))return b->show_prisoner;
    if (strstr(role, "soldier")) return b->show_soldier;
    if (strstr(role, "citizen") || strstr(role, "civilian") || strstr(role, "hubber"))
        return b->show_citizen;
    return 1;
}

/* Box. Four styles, all drawn from the same rectangle so the outline is
 * identical at any size:
 *   0 corner ticks only, 1 ticks plus a hairline frame, 2 frame only,
 *   3 side brackets. `fill` adds a faint interior wash for busy backdrops.
 */
static void draw_box(float x, float y, float w, float h, RGBA col, float stroke,
                     int style, int fill) {
    float l = x, t = y, r = x + w, b = y + h;
    float cx = w * 0.24f;
    float cy = h * 0.20f;
    if (cx > 16.0f) cx = 16.0f;
    if (cy > 16.0f) cy = 16.0f;
    if (cx < 3) cx = 3;
    if (cy < 3) cy = 3;

    if (fill) r_fill(l, t, w, h, NX_RGBA(26, col));

    if (style == 2 || style == 1) {
        gpu_pen(NX_RGBA(style == 2 ? 200 : 110, col), style == 2 ? stroke : 1.0f);
        r_line(l, t, r, t);
        r_line(l, b, r, b);
        r_line(l, t, l, b);
        r_line(r, t, r, b);
    }
    if (style == 2) return;

    gpu_pen(col, stroke + 0.35f);
    if (style == 3) {
        /* Side brackets: two vertical runs per side, no horizontal ticks. */
        float seg = h * 0.34f;
        r_line(l, t, l, t + seg);
        r_line(l, b, l, b - seg);
        r_line(r, t, r, t + seg);
        r_line(r, b, r, b - seg);
        return;
    }
    r_line(l, t, l + cx, t);
    r_line(l, t, l, t + cy);
    r_line(r, t, r - cx, t);
    r_line(r, t, r, t + cy);
    r_line(l, b, l + cx, b);
    r_line(l, b, l, b - cy);
    r_line(r, b, r - cx, b);
    r_line(r, b, r, b - cy);
}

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
static int g_cham_diag_enabled;
static RR_CHAM_DIAG g_cham_diag;
void cham_diag_enable(void) { memset(&g_cham_diag,0,sizeof(g_cham_diag)); g_cham_diag_enabled=1; }
RR_CHAM_DIAG cham_diag_results(void) { return g_cham_diag; }

static const CHAM_VISUAL_POSE* cham_visual_pose(const RR_PLAYER* p) {
    static CHAM_VISUAL_POSE poses[RR_MAX_PLAYERS];
    static uint32_t serial;
    ++serial;
    CHAM_VISUAL_POSE* previous = &poses[0];
    for (int i = 0; i < RR_MAX_PLAYERS; ++i) {
        CHAM_VISUAL_POSE* candidate = &poses[i];
        if (candidate->object == p->addr && candidate->id == p->id && candidate->rig == p->cham_rig) {
            previous = candidate;
            break;
        }
        if (serial - candidate->last_used > serial - previous->last_used) previous = candidate;
    }
    previous->last_used = serial;
    int same = previous->object == p->addr && previous->id == p->id && previous->rig == p->cham_rig &&
               previous->crouch == p->crouch && previous->dead == p->dead && previous->inveh == p->inveh &&
               previous->full_rig == p->full_rig;
    uint32_t elapsed = p->cham_sample_at - previous->sampled_at;
    if (same && elapsed == 0) {
        if (g_cham_diag_enabled) ++g_cham_diag.repeated;
        return previous;
    }

    const float* first_bone = p->cham_skin[0];
    /* A skin matrix includes the inverse bind transform. Its translation
       moves as the torso rotates, even when the character root is stationary. */
    RR_V3 root = p->mesh_bones ? p->pos :
        (RR_V3){first_bone[3], first_bone[7], first_bone[11]};
    float dx = root.x - previous->root.x;
    float dy = root.y - previous->root.y;
    float dz = root.z - previous->root.z;
    int reset = !same || elapsed >= 100 || dx*dx + dy*dy + dz*dz > 0.64f;
    if (g_cham_diag_enabled) {
        ++g_cham_diag.fresh;
        int identity = previous->object == p->addr && previous->id == p->id && previous->rig == p->cham_rig;
        if (!identity) ++g_cham_diag.initial;
        else {
            if (!same) ++g_cham_diag.state;
            if (elapsed >= 100) ++g_cham_diag.gap;
            if (dx*dx+dy*dy+dz*dz > 0.64f) ++g_cham_diag.jump;
            if (elapsed > g_cham_diag.max_gap_ms) g_cham_diag.max_gap_ms=elapsed;
            float jump=sqrtf(dx*dx+dy*dy+dz*dz);
            if (jump > g_cham_diag.max_jump_m) g_cham_diag.max_jump_m=jump;
            RR_V3 bone={p->cham_skin[RR_RIG_M_HEAD_1_JNT][3]-root.x,p->cham_skin[RR_RIG_M_HEAD_1_JNT][7]-root.y,p->cham_skin[RR_RIG_M_HEAD_1_JNT][11]-root.z};
            if (same && elapsed>0 && elapsed<100) {
                if (jump>.01f) {
                    ++g_cham_diag.moving_samples;
                    float prev_len=sqrtf(previous->diag_delta.x*previous->diag_delta.x + previous->diag_delta.y*previous->diag_delta.y + previous->diag_delta.z*previous->diag_delta.z);
                    float dot=dx*previous->diag_delta.x+dy*previous->diag_delta.y+dz*previous->diag_delta.z;
                    if (previous->diag_have_delta && prev_len>.01f && dot<-.5f*jump*prev_len) ++g_cham_diag.reversals;
                }
                if (previous->diag_have_bone) {
                    float bx=bone.x-previous->diag_bone.x, by=bone.y-previous->diag_bone.y, bz=bone.z-previous->diag_bone.z;
                    float delta=sqrtf(bx*bx+by*by+bz*bz);
                    if (delta>.15f) ++g_cham_diag.bone_jumps;
                    if (delta>g_cham_diag.max_bone_delta_m) g_cham_diag.max_bone_delta_m=delta;
                }
                const int indices[3]={RR_RIG_M_HEAD_1_JNT,RR_RIG_L_ARM_2_JNT,RR_RIG_R_ARM_2_JNT};
                for (int q=0;q<3;++q) {
                    const float* mat=p->cham_skin[indices[q]];
                    RR_V3 now_shape={mat[3]-root.x,mat[7]-root.y,mat[11]-root.z};
                    RR_V3 last=previous->diag_shape[q], older=previous->diag_shape_older[q];
                    float dx1=now_shape.x-last.x,dy1=now_shape.y-last.y,dz1=now_shape.z-last.z;
                    float dx2=now_shape.x-older.x,dy2=now_shape.y-older.y,dz2=now_shape.z-older.z;
                    if (previous->diag_shape_count>=2 && dx1*dx1+dy1*dy1+dz1*dz1>.0225f && dx2*dx2+dy2*dy2+dz2*dz2<.0064f) {
                        if (q==0) ++g_cham_diag.head_spikes;
                        else if (q==1) ++g_cham_diag.left_spikes;
                        else ++g_cham_diag.right_spikes;
                    }
                    previous->diag_shape_older[q]=last;
                    previous->diag_shape[q]=now_shape;
                }
                if (previous->diag_shape_count<2) ++previous->diag_shape_count;
            } else {
                previous->diag_shape_count=0;
            }
            previous->diag_delta=(RR_V3){dx,dy,dz}; previous->diag_have_delta=same && elapsed>0 && elapsed<100;
            previous->diag_bone=bone; previous->diag_have_bone=1;
        }
        if (!identity) { previous->diag_have_delta=0; previous->diag_have_bone=0; previous->diag_shape_count=0; }
    }
    /* Keep the filtered rig close to the current pose while damping small
     * animation jitter. A long filter makes moving targets visibly trail. */
    float blend = (float)elapsed / ((float)elapsed + 3.0f);
    if (reset) {
        memcpy(previous->skin, p->cham_skin, sizeof(previous->skin));
    } else {
        /* Carry the entire pose with the live root immediately. Filter only
         * the remaining bone motion so the body stays with the runner. */
        for (int bone = 0; bone < RR_CHAM_BONES; ++bone) {
            float* smoothed = previous->skin[bone];
            const float* live = p->cham_skin[bone];
            if(!isfinite(live[0]) || !isfinite(smoothed[0])) {
                memcpy(smoothed,live,sizeof(previous->skin[bone]));continue;
            }
            /* Keep the root and torso responsive; damp arm/hand jitter and
             * damp the legs separately while seated in a moving vehicle. */
            float bone_blend=blend;
            if (bone>=RR_RIG_L_ARM_0_JNT && bone<=RR_RIG_R_ARMTWIST_JNT)
                bone_blend=(float)elapsed/((float)elapsed+20.0f);
            else if (p->inveh && bone>=RR_RIG_L_LEG_1_JNT && bone<=RR_RIG_R_FOOT_2_JNT)
                bone_blend=(float)elapsed/((float)elapsed+14.0f);
            smoothed[3] += dx;
            smoothed[7] += dy;
            smoothed[11] += dz;
            for (int component = 0; component < 12; ++component)
                smoothed[component] += (live[component] - smoothed[component]) * bone_blend;
        }
    }
    /* Project markers from the same filtered world pose as the mesh. Keep
       camera motion immediate by applying this before screen projection. */
    for (int i = 0; i < RR_MAX_BONES + 2; ++i) {
        if (p->full_rig && i>=2) {
            int bone=i-2;
            if(!isfinite(p->bone[bone][0]) || !isfinite(p->bone[bone][1]) || !isfinite(p->bone[bone][2])) {
                previous->anchors[i]=(RR_V3){NAN,NAN,NAN};continue;
            }
            const float* m=previous->skin[bone];
            const float* a=rr_cham_bones[bone].anchor;
            previous->anchors[i]=(RR_V3){
                m[0]*a[0]+m[1]*a[1]+m[2]*a[2]+m[3],
                m[4]*a[0]+m[5]*a[1]+m[6]*a[2]+m[7],
                m[8]*a[0]+m[9]*a[1]+m[10]*a[2]+m[11]};
            continue;
        }
        RR_V3 live;
        if (i == 0) live = p->pos;
        else if (i == 1) live = p->head;
        else memcpy(&live, p->bone[i - 2], sizeof(live));
        RR_V3* anchor = &previous->anchors[i];
        if (reset) *anchor = live;
        else {
            anchor->x += dx + (live.x - anchor->x - dx) * blend;
            anchor->y += dy + (live.y - anchor->y - dy) * blend;
            anchor->z += dz + (live.z - anchor->z - dz) * blend;
        }
    }
    previous->object = p->addr;
    previous->id = p->id;
    previous->rig = p->cham_rig;
    previous->sampled_at = p->cham_sample_at;
    previous->crouch = p->crouch;
    previous->dead = p->dead;
    previous->inveh = p->inveh;
    previous->full_rig = p->full_rig;
    previous->root = root;
    return previous;
}
void cham_diag_sample(const RR_PLAYER* player) {
    if (player && player->valid && !player->local && !player->is_vehicle && !player->is_loot &&
        player->cham_valid && player->cham_rig && player->cham_sample_at) (void)cham_visual_pose(player);
}

/* Render the offline shared game mesh, skinned to this character's live rig.
 * Clothing and body variations may differ from this shared reference mesh. */
static int mesh_highlight(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh, RGBA color) {
    if (!p->cham_valid) return 0;
    const float (*skin)[12] = p->cham_skin;
    if (p->cham_rig && p->cham_sample_at) skin = cham_visual_pose(p)->skin;
    float points[RR_CHAM_VERTICES*2];
    RR_V3 positions[RR_CHAM_VERTICES];
    for (int i=0;i<RR_CHAM_VERTICES;++i) {
        const RR_CHAM_VERTEX* v=&rr_cham_vertices[i]; RR_V3 world={0,0,0}; float total=0;
        for (int k=0;k<4;++k) {
            float w=v->weight[k]; int bone=v->bone[k];
            if (w<=0.0001f || bone>=RR_CHAM_BONES) continue;
            const float* m=skin[bone];
            world.x+=w*(m[0]*v->p[0]+m[1]*v->p[1]+m[2]*v->p[2]+m[3]);
            world.y+=w*(m[4]*v->p[0]+m[5]*v->p[1]+m[6]*v->p[2]+m[7]);
            world.z+=w*(m[8]*v->p[0]+m[9]*v->p[1]+m[10]*v->p[2]+m[11]);
            total+=w;
        }
        positions[i].x=positions[i].y=positions[i].z=NAN;
        if (total<0.9f || total>1.1f || !isfinite(world.x) || !isfinite(world.y) || !isfinite(world.z)) continue;
        float dx=world.x-p->pos.x,dy=world.y-p->pos.y,dz=world.z-p->pos.z;
        if (dx*dx+dy*dy+dz*dz>36.0f) continue;
        positions[i]=world;
    }
    game_w2s_many(cam,positions,RR_CHAM_VERTICES,vw,vh,points);
    unsigned alpha = (unsigned)(br_get()->cham_alpha * 255 / 100);
    return r_fill_triangles(points,RR_CHAM_VERTICES,rr_cham_triangles,RR_CHAM_TRIANGLES,
                            (color&0x00FFFFFFu)|(alpha<<24))>0;
}

/* Draw anatomical parent links. Attachment helpers can be parked at the
 * character origin and must not appear as body skeleton segments. */
static void draw_full_skeleton(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh) {
    RR_V3 world[RR_CHAM_BONES]; float xy[RR_CHAM_BONES*2];
    memcpy(world,p->bone,sizeof(world));
    game_w2s_many(cam,world,RR_CHAM_BONES,vw,vh,xy);
    for (int b=0;b<RR_CHAM_BONES;++b) {
        int parent=rr_cham_bones[b].parent;
        if (parent<0 || parent>=RR_CHAM_BONES) continue;
        if(!rr_rig_is_skeleton_joint(b) || !rr_rig_is_skeleton_joint(parent))continue;
        float x=xy[b*2],y=xy[b*2+1],px=xy[parent*2],py=xy[parent*2+1];
        if (isfinite(x) && isfinite(y) && isfinite(px) && isfinite(py)) r_line(px,py,x,y);
    }
}

/* Build short labels without variadic formatting in the draw loop. */
static void fmt_num(char* out, size_t n, unsigned v, const char* suffix) {
    char tmp[16];
    int k = 0;
    size_t o = 0;
    if (!n) return;
    do { tmp[k++] = (char)('0' + (v % 10u)); v /= 10u; } while (v && k < 15);
    while (k > 0 && o + 1 < n) out[o++] = tmp[--k];
    while (suffix && *suffix && o + 1 < n) out[o++] = *suffix++;
    out[o] = 0;
}
static void fmt_copy(char* out, size_t n, const char* a, const char* b) {
    size_t o = 0;
    if (!n) return;
    if (a) while (*a && o + 1 < n) out[o++] = *a++;
    if (b) while (*b && o + 1 < n) out[o++] = *b++;
    out[o] = 0;
}

/* Kind to switch. Value 1/2 are carryables (loose loot, loot nodes); 3..6 are
 * the original prop families; 20+ are the classified world props.
 */
/* Entity id of the vehicle the local player occupies, or -1. Suppressing it is
 * what stops the ESP from drawing a hull around the camera.
 */
static int local_vehicle_id(const RR_PLAYER* arr, int n) {
    for (int i = 0; i < n; ++i)
        if (arr[i].local && arr[i].inveh) return arr[i].vehicle_id;
    return -1;
}

static int world_marker_visible(const RR_PLAYER* p, const BR_Config* b) {
    /* value == -1 is the "empty" mark published by the scanner for containers. */
    if (b->hide_empty_containers && p->is_loot == 3 && p->loot_value < 0) return 0;
    switch (p->is_loot) {
        case 1: return b->show_loot && br_loot_rarity_visible(b, p->loot_rarity);
        case 2: return b->show_loot_nodes && br_loot_rarity_visible(b, p->loot_rarity);
        case 3: return b->show_containers;
        case 4: return b->show_doors;
        case 5: return b->show_dropped_loot;
        case 6: return b->show_vehicle_loot;
        case 20: return b->show_cameras;
        case 21: return b->show_alarms;
        case 22: return b->show_bases;
        case 23: return b->show_workbenches;
        case 24: return b->show_atms;
        case 25: return b->show_bodybags;
        case 26: return b->show_storage;
        case 27: return b->show_defences;
        case 28: return b->show_garages;
        case 29: return b->show_growtables;
        case 30: return b->show_crypto;
        case 31: return b->show_medkits;
        case 32: return b->show_cop_boxes;
        case 33: return b->show_cop_boxes;
        case 34: return b->show_cash_nodes;
        case 35: return b->show_static_loot;
        case 36: return b->show_vehicle_markers;
        case 37: return b->show_cargo;
        case 38: return b->show_buyers;
        case 39: return b->show_points;
        default: return b->show_misc_world;
    }
}

static void draw_radar(const RR_PLAYER* arr, int n, const RR_CAMERA* cam,
                       int vw, int vh, const BR_Config* b) {
    const RR_PLAYER* local = NULL;
    for (int i = 0; i < n; ++i) {
        if (arr[i].valid && arr[i].local == RR_LOCAL_CONFIRMED) {
            local = &arr[i];
            break;
        }
    }
    /* Match the centre of ROB RUN's top-left minimap at 1920x1080; scale the
     * HUD coordinates with height so the overlay follows the game client. */
    float width = fminf((float)vh * (210.0f / 1080.0f), (float)vw * .25f);
    float height = fminf((float)vh * (180.0f / 1080.0f), (float)vw * .25f);
    if (!local || width < 70.0f || height < 70.0f || b->radar_range <= 0) return;
    float fx = cam->fwd.x, fz = cam->fwd.z;
    float length = hypotf(fx, fz);
    if (!(length > 0.01f) || !isfinite(length)) {
        fx = sinf(local->rot_yaw);
        fz = cosf(local->rot_yaw);
    } else {
        fx /= length;
        fz /= length;
    }
    /* Position: the game's own minimap centre by default; a non-zero
     * radar_x / radar_y moves the plot, which is how dragging persists (the page
     * writes the two settings).
     */
    float cx = (float)vh * (148.0f / 1080.0f);
    float cy = (float)vh * (130.0f / 1080.0f);
    if (b->radar_x || b->radar_y) {
        cx = (b->radar_x > 0) ? (float)b->radar_x : cx;
        cy = (b->radar_y > 0) ? (float)b->radar_y : cy;
    }
    float left = cx - width * .5f, top = cy - height * .5f;
    float plot_x = width * .5f - 6.0f, plot_y = height * .5f - 6.0f;
    float range = (float)b->radar_range;
    /* Faint wash first: 0 keeps the game's map visible, higher values make the
     * plot readable over bright terrain.
     */
    if (b->radar_bg > 0) {
        int alpha = b->radar_bg * 255 / 100;
        if (alpha > 230) alpha = 230;
        r_fill(left, top, width, height, NX_RGBA((unsigned)alpha, NX_BG));
    }
    r_rect(left, top, width, height, NX_RGBA(150, NX_LINE), 1.0f);
    if (b->show_radar_local) {
        /* Own triangle, always at the plot centre, pointing where the camera
         * looks so the orientation is readable at a glance. */
        float tri[6] = { cx, cy - 5.0f, cx - 3.6f, cy + 3.4f, cx + 3.6f, cy + 3.4f };
        r_polyline(tri, 3, slot_color(4), 1.3f);
    }
    if (b->radar_cone) {
        /* Two rays at half the vertical FOV, scaled by aspect, so the wedge is
         * the area the camera actually covers.
         */
        float half = b->aa_fov_px > 0 ? 0.0f : 0.0f;
        (void)half;
        float fov_v = 60.0f;
        if (cam && cam->valid && cam->fov > 5.0f && cam->fov < 170.0f) fov_v = cam->fov;
        float aspect = (vh > 0) ? (float)vw / (float)vh : 1.7778f;
        float half_h = atanf(tanf(fov_v * 3.14159265f / 360.0f) * aspect);
        for (int k = -1; k <= 1; k += 2) {
            float a = (float)k * half_h;
            float dxr = sinf(a), dyr = -cosf(a);
            gpu_pen(NX_RGBA(70, slot_color(4)), 1.0f);
            r_line(cx, cy, cx + dxr * plot_x, cy + dyr * plot_y);
        }
    }

    for (int i = 0; i < n; ++i) {
        const RR_PLAYER* p = &arr[i];
        if (!p->valid || p->local) continue;
        if (p->is_vehicle && (!b->radar_world || !b->show_vehicle_markers)) continue;
        if (p->is_loot) {
            if (!b->radar_world || !world_marker_visible(p, b)) continue;
        } else if (!p->is_vehicle && !rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
        float dx = p->pos.x - local->pos.x, dz = p->pos.z - local->pos.z;
        float lateral=dx*fz-dz*fx, forward=dx*fx+dz*fz;
        if (!(fabsf(lateral)<=range && fabsf(forward)<=range)) continue;
        /* radar_rotate 0 pins north up, 1 rotates the plot with the view. */
        float x, y;
        if (b->radar_rotate) { x = cx + lateral*(plot_x/range); y = cy - forward*(plot_y/range); }
        else { x = cx + dx*(plot_x/range); y = cy - dz*(plot_y/range); }
        if (p->is_vehicle) {
            if (b->radar_blips == 2) continue;
            if (b->radar_blips == 1) r_fill_ellipse(x, y, 1.9f, 1.9f, slot_color(20));
            else r_fill_ellipse(x, y, 2.6f, 2.6f, slot_color(20));
            continue;
        }
        if (p->is_loot) {
            /* Clutter keeps a dim version of its ESP colour, so a container and a
             * coin stack are still distinguishable on the plot.
             */
            if (b->radar_blips == 2) continue;
            RGBA wc = (p->is_loot >= 20) ? world_kind_color(p->is_loot) : loot_color(p);
            if (p->loot_value == -2) wc = RRGB(90, 90, 90);      /* camera broken  */
            else if (p->loot_value == -3) wc = RRGB(255, 240, 90);/* alarm hacked  */
            r_fill_ellipse(x, y, 1.8f, 1.8f, NX_RGBA(150, wc));
            continue;
        }
        /* Radar keeps two bands only: contacts hostile to the local crew read
         * red, everyone else green. The full role ramp is unreadable at 2 px.
         */
        RGBA color = (p->relationships & (RR_REL_CLAN | RR_REL_PARTY)) ||
                     strcmp(p->role, "robber") != 0 ? slot_color(19) : slot_color(18);
        float ms = (float)(b->radar_marker_size > 0 ? b->radar_marker_size : 3);
        if (p->dead) r_ellipse(x, y, ms + 0.4f, ms + 0.4f, color, 1.2f);   /* knocked: hollow */
        else {
            r_fill_ellipse(x, y, ms + 1.4f, ms + 1.4f, NX_RGBA(220, NX_BG));
            r_fill_ellipse(x, y, ms, ms, color);
        }
    }
}

static const RR_VEHICLE_MESH* vehicle_mesh(const RR_PLAYER* p) {
    char key[RR_NAME_MAX];
    size_t length = 0;
    for (const unsigned char* c = (const unsigned char*)p->name; *c && length < sizeof(key) - 1; ++c) {
        if (isalnum(*c)) key[length++] = (char)tolower(*c);
    }
    key[length] = '\0';
    for (size_t i = 0; i < sizeof(rr_vehicle_meshes) / sizeof(rr_vehicle_meshes[0]); ++i) {
        const RR_VEHICLE_MESH* mesh = &rr_vehicle_meshes[i];
        if (strstr(key, mesh->name)) return mesh;
    }
    return NULL;
}

static void draw_vehicle_cham(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh) {
    const RR_VEHICLE_MESH* mesh = vehicle_mesh(p);
    if (!mesh) return;
    RR_V3 positions[RR_VEHICLE_MESH_MAX_VERTICES];
    float projected[2 * RR_VEHICLE_MESH_MAX_VERTICES];
    const float* pose = p->vehicle_pose;
    for (int i = 0; i < mesh->vertices; ++i) {
        const short* v = mesh->positions + 3 * i;
        float x = v[0] * 0.001f, y = v[1] * 0.001f, z = v[2] * 0.001f;
        positions[i] = (RR_V3){
            pose[0] * x + pose[1] * y + pose[2] * z + pose[3],
            pose[4] * x + pose[5] * y + pose[6] * z + pose[7],
            pose[8] * x + pose[9] * y + pose[10] * z + pose[11]
        };
    }
    game_w2s_many(cam, positions, mesh->vertices, vw, vh, projected);
    float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (int i = 0; i < mesh->vertices; ++i) {
        float x = projected[2 * i], y = projected[2 * i + 1];
        if (!isfinite(x) || !isfinite(y)) continue;
        left = fminf(left, x); right = fmaxf(right, x);
        top = fminf(top, y); bottom = fmaxf(bottom, y);
    }
    if (right < 0 || bottom < 0 || left > vw || top > vh || right - left < 2.0f || bottom - top < 2.0f) return;
    /* A single translucent amber identifies the vehicle independently of the
     * role colors used for its occupants. */
    RGBA color = NX_RGBA(70, slot_color(10));
    r_fill_triangles(projected, mesh->vertices, mesh->triangles, mesh->faces, color);
}

/* Real body outline.
 *
 * The small glyph says "a car"; this draws the car. The vehicle mesh already
 * carried for the translucent cham is projected through the same pose and
 * reduced to its convex silhouette, so the shape follows the actual body, its
 * orientation and the perspective. Cheap: one hull over a few dozen points.
 */
static void draw_vehicle_outline(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh,
                                 RGBA color, float width) {
    const RR_VEHICLE_MESH* mesh = vehicle_mesh(p);
    if (!mesh || mesh->vertices < 3 || mesh->vertices > RR_VEHICLE_MESH_MAX_VERTICES) return;
    RR_V3 positions[RR_VEHICLE_MESH_MAX_VERTICES];
    float projected[2 * RR_VEHICLE_MESH_MAX_VERTICES];
    const float* pose = p->vehicle_pose;
    for (int i = 0; i < mesh->vertices; ++i) {
        const short* v = mesh->positions + 3 * i;
        float x = v[0] * 0.001f, y = v[1] * 0.001f, z = v[2] * 0.001f;
        positions[i] = (RR_V3){
            pose[0] * x + pose[1] * y + pose[2] * z + pose[3],
            pose[4] * x + pose[5] * y + pose[6] * z + pose[7],
            pose[8] * x + pose[9] * y + pose[10] * z + pose[11]
        };
    }
    game_w2s_many(cam, positions, mesh->vertices, vw, vh, projected);

    /* Convex hull (monotone chain) of the projected points. */
    float pts[2 * RR_VEHICLE_MESH_MAX_VERTICES];
    int n = 0;
    for (int i = 0; i < mesh->vertices; ++i) {
        float x = projected[2 * i], y = projected[2 * i + 1];
        if (!isfinite(x) || !isfinite(y)) continue;
        pts[2 * n] = x; pts[2 * n + 1] = y; ++n;
    }
    if (n < 3) return;
    /* Insertion sort by x then y: the mesh is small and this runs per vehicle. */
    for (int i = 1; i < n; ++i) {
        float kx = pts[2 * i], ky = pts[2 * i + 1];
        int j = i - 1;
        while (j >= 0 && (pts[2 * j] > kx || (pts[2 * j] == kx && pts[2 * j + 1] > ky))) {
            pts[2 * (j + 1)] = pts[2 * j]; pts[2 * (j + 1) + 1] = pts[2 * j + 1];
            --j;
        }
        pts[2 * (j + 1)] = kx; pts[2 * (j + 1) + 1] = ky;
    }
    float hull[2 * RR_VEHICLE_MESH_MAX_VERTICES + 2];
    int h = 0;
    /* Lower hull, then upper hull; a point is dropped while the turn is not
     * counter-clockwise. Standard monotone chain.
     */
    for (int i = 0; i < n; ++i) {
        while (h >= 2) {
            float ax = hull[2 * (h - 2)], ay = hull[2 * (h - 2) + 1];
            float bx = hull[2 * (h - 1)], by = hull[2 * (h - 1) + 1];
            if ((bx - ax) * (pts[2 * i + 1] - ay) - (by - ay) * (pts[2 * i] - ax) <= 0.0f) --h;
            else break;
        }
        hull[2 * h] = pts[2 * i]; hull[2 * h + 1] = pts[2 * i + 1]; ++h;
    }
    for (int i = n - 2, floor = h + 1; i >= 0; --i) {
        while (h >= floor) {
            float ax = hull[2 * (h - 2)], ay = hull[2 * (h - 2) + 1];
            float bx = hull[2 * (h - 1)], by = hull[2 * (h - 1) + 1];
            if ((bx - ax) * (pts[2 * i + 1] - ay) - (by - ay) * (pts[2 * i] - ax) <= 0.0f) --h;
            else break;
        }
        hull[2 * h] = pts[2 * i]; hull[2 * h + 1] = pts[2 * i + 1]; ++h;
    }
    if (h > 1) --h;                        /* last point repeats the first */
    if (h < 3) return;
    hull[2 * h] = hull[0]; hull[2 * h + 1] = hull[1];
    r_polyline(hull, h + 1, color, width);
}

/* Category glyphs. Vector outlines instead of bitmaps: they stay crisp at any
 * distance scale, need no texture atlas, and cost a handful of lines.
 * `vehicle` picks the hull shape; loot falls back to a box glyph.
 */
/* Glyph size follows distance: a car two metres away should read as a car, not
 * as a dot, and a car at 80 m must not cover the street. `dist` is metres.
 */
static void draw_vehicle_icon(float cx, float cy, int kind, RGBA color, float dist,
                              const char* name) {
    float s = 15.0f - dist * 0.09f;
    if (s > 16.0f) s = 16.0f;
    if (s < 5.0f) s = 5.0f;
    /* The silhouette comes from the model name, not the coarse is_vehicle
     * class: a helicopter used to be "kind 2" and everything else a car.
     */
    ICON_KIND k = (kind == 2) ? ICON_HELI : icon_vehicle(name);
    icon_draw(k, cx, cy, s, color, s > 9.0f ? 1.9f : 1.4f);
}

/* Rarity tint of a loot row, shared by the glyph and the text. */
/* Rarity ramp, shared by the glyph, the label and the radar blip.
 *
 * Every tier used to return the same two colours, so the tiers were invisible
 * on screen even though the filters worked. Exotic and legendary share the top
 * slot on purpose: the palette has one "best" accent.
 */
static RGBA loot_color(const RR_PLAYER* p) {
    switch (p->loot_rarity) {
        case 6: return slot_color(11);                  /* exotic    */
        case 5: return slot_color(11);                  /* legendary */
        case 4: return RRGB(255, 170, 60);              /* epic      */
        case 3: return RRGB(180, 120, 255);             /* rare      */
        case 2: return RRGB(90, 190, 255);              /* uncommon  */
        default: return slot_color(12);                 /* common    */
    }
}

/* Category colour for the classified world props (kind 20+), so a container is
 * not the same grey as a door.
 */
static RGBA world_kind_color(int kind) {
    switch (kind) {
        case 20: return RRGB(120, 200, 255);   /* camera    */
        case 21: return RRGB(255, 120, 120);   /* alarm     */
        case 22: return RRGB(200, 170, 255);   /* base      */
        case 23: return RRGB(120, 255, 200);   /* workbench */
        case 24: return RRGB(255, 210, 120);   /* ATM       */
        case 25: return RRGB(190, 190, 190);   /* bodybag   */
        case 26: return RRGB(255, 160, 90);    /* storage   */
        case 27: return RRGB(255, 140, 190);   /* defence   */
        case 28: return RRGB(160, 220, 255);   /* garage    */
        case 29: return RRGB(150, 255, 140);   /* grow      */
        case 30: return RRGB(255, 220, 80);    /* crypto    */
        case 31: return RRGB(255, 255, 180);   /* medkit    */
        case 32: return RRGB(180, 220, 255);   /* cop equip */
        case 33: return RRGB(255, 200, 255);   /* cop reward*/
        case 34: return RRGB(255, 240, 120);   /* node      */
        case 35: return RRGB(210, 255, 160);   /* loot obj  */
        case 36: return RRGB(190, 240, 255);   /* spawner   */
        case 37: return RRGB(255, 180, 120);   /* cargo     */
        case 38: return RRGB(255, 190, 120);   /* buyer     */
        case 39: return RRGB(170, 200, 255);   /* POI       */
        default: return slot_color(12);
    }
}

/* One compact pill per item: rarity-coloured name, then distance. The old form
 * printed name / rarity / distance as three fragments and doubled the string
 * length for nodes, which is what turned the screen into a wall of text.
 */
static void draw_loot(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh) {
    float x, y;
    if (!game_w2s(cam, &p->pos, vw, vh, &x, &y)) return;
    /* Rarity only escalates above Common; Common and Uncommon stay neutral so
     * the rare items are the ones that pull the eye.
     */
    /* Carryables use the rarity ramp; classified props use their category
     * colour so a container, a door and an ATM read differently at a glance.
     */
    RGBA color = (p->is_loot >= 20) ? world_kind_color(p->is_loot) : loot_color(p);
    BR_Config* cfg = br_get();
    int mode = cfg->loot_label;
    if (!cfg->loot_icons) mode = 0;

    if (mode != 0) {
        /* Fixtures and carried items get their own glyph; a container should
         * not read as a soldier's loot dot.
         */
        icon_draw(icon_loot(p->name, p->is_loot), x, y, 6.0f, color, 1.3f);
    }
    if (mode == 1) return;                /* icon only */

    /* Label only what a player can act on: drop the "Node:" prefix and the
     * rarity word once the colour already says it.
     */
    const char* name = p->name[0] ? p->name : "Loot";
    char label[RR_NAME_MAX + 32];
    char val[16] = "";
    if (cfg->show_loot_value && p->loot_value > 0)
        snprintf(val, sizeof val, "  $%d", p->loot_value);
    if (p->dist >= 1.0f) snprintf(label, sizeof label, "%s%s  %.0fm", name, val, p->dist);
    else snprintf(label, sizeof label, "%s%s", name, val);
    {
        BR_Config* cfg2 = br_get();
        gpu_font((float)(cfg2->esp_font > 0 ? cfg2->esp_font : 11));
    }
    float lw = r_text_width(label);
    float lx3 = x;
    float ly = label_place(x, y + (mode == 0 ? 5.0f : 7.0f), lw, 13.0f, &lx3);
    r_text(lx3, ly, label, slot_color(6), RT_CENTER | RT_OUTLINE);
}

/* Off-screen arrows. Contacts outside the view get a chevron pinned to a
 * screen edge, aimed along their true bearing, so a target behind the camera is
 * still findable. Only the nearest few are drawn: a full ring is noise.
 */
/* Label de-confliction. Two contacts side by side otherwise print on top of each
 * other and neither can be read. Each placed label claims its rect; a later one
 * is pushed up in 15 px steps until it fits. Bounded and reset per frame.
 */
#define RR_LABEL_SLOTS 64
typedef struct { float x, y, w, h; } LABEL_RECT;
static LABEL_RECT g_labels[RR_LABEL_SLOTS];
static int g_label_n;

static void labels_reset(void) { g_label_n = 0; }

static float label_place(float cx, float y, float w, float h, float* out_x) {
    /* First try straight up, then alternate left/right offsets so a cluster at
     * one depth fans out instead of climbing a single column off the screen. */
    static const float shift[] = { 0.0f, -0.55f, 0.55f, -1.0f, 1.0f, -1.55f, 1.55f };
    for (int guard = 0; guard < 28; ++guard) {
        int hit = 0;
        float x = cx + shift[guard % 7] * w;
        float yy = y - (guard / 7) * (h + 2.0f);
        /* Vertical bands of ~12 px: a free slot directly above must also be free
         * one line up, otherwise a later label lands under an earlier one after
         * the first is displaced. */
        for (int i = 0; i < g_label_n; ++i) {
            const LABEL_RECT* r = &g_labels[i];
            if (fabsf(r->x - x) < (r->w + w) * 0.5f + 2.0f &&
                yy < r->y + r->h + 11.0f && r->y - 11.0f < yy + h) { hit = 1; break; }
        }
        if (!hit) {
            if (g_label_n < RR_LABEL_SLOTS) g_labels[g_label_n++] = (LABEL_RECT){ x, yy, w, h };
            if (out_x) *out_x = x;
            return yy;
        }
    }
    if (out_x) *out_x = cx;
    return y;
}

static void draw_oof(const RR_PLAYER* arr, int n, const RR_CAMERA* cam,
                     int vw, int vh, const BR_Config* b) {
    if (!b->show_oof || !cam || !cam->valid) return;
    const float lim = b->oof_range > 0 ? (float)b->oof_range / 100.0f : 1e9f;
    const float half_w = (float)vw * 0.5f, half_h = (float)vh * 0.5f;
    const float inset = (float)(b->arrow_inset > 0 ? b->arrow_inset : 26);
    float cxs = half_w, cys = half_h;
    int drawn = 0;
    for (int i = 0; i < n && drawn < 8; ++i) {
        const RR_PLAYER* p = &arr[i];
        if (!p->valid || p->local || p->is_loot || p->is_vehicle) continue;
        if (p->dist > lim) continue;
        if (!role_allowed(p->role, b)) continue;
        if (!rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
        float sx, sy;
        int on = game_w2s(cam, &p->pos, vw, vh, &sx, &sy);
        if (on) continue;                        /* already visible */
        /* Bearing in camera space, then clip the ray onto the frame edge. */
        float dx = p->pos.x - cam->pos.x, dy = p->pos.y - cam->pos.y, dz = p->pos.z - cam->pos.z;
        float x = dx*cam->right.x + dy*cam->right.y + dz*cam->right.z;
        float y = dx*cam->up.x + dy*cam->up.y + dz*cam->up.z;
        float len = sqrtf(x*x + y*y);
        if (len < 1e-3f) continue;
        x /= len; y /= len;
        float scale = fminf((half_w - inset) / (fabsf(x) + 1e-3f),
                            (half_h - inset) / (fabsf(y) + 1e-3f));
        float ex = cxs + x * scale, ey = cys - y * scale;
        float ang = atan2f(y, x);
        float s = (float)(b->arrow_size > 0 ? b->arrow_size : b->oof_size) * 0.5f;
        /* Chevron: two strokes back from the tip along the bearing. */
        float c1x = ex - s * 1.15f * cosf(ang - 0.55f), c1y = ey + s * 1.15f * sinf(ang - 0.55f);
        float c2x = ex - s * 1.15f * cosf(ang + 0.55f), c2y = ey + s * 1.15f * sinf(ang + 0.55f);
        RGBA col = player_color(p);
        gpu_pen(col, 2.0f);
        r_line(c1x, c1y, ex, ey);
        r_line(c2x, c2y, ex, ey);
        char lab[40];
        snprintf(lab, sizeof lab, "%.0fm", p->dist);
        gpu_font((float)(b->esp_font - 2));
        r_text(ex, ey + (y > 0 ? 4.0f : -13.0f), lab, NX_RGBA(200, col), RT_CENTER | RT_OUTLINE);
        ++drawn;
    }
}

void draw_esp(const RR_PLAYER* arr, int n, const RR_CAMERA* cam, int vw, int vh) {
    BR_Config* b = br_get();
    b->telem_cham_n=0;
    if (!b->enabled) return;
    /* The screen-space FOV circle does not depend on a player or camera. */
    if (!arr || !cam || !cam->valid || n < 0) n = 0;

    float line_w = (float)(b->line_w < 1 ? 1 : (b->line_w > 4 ? 4 : b->line_w));
    if (vw < 16 || vh < 16) return;
    if (n > RR_MAX_PLAYERS) n = RR_MAX_PLAYERS;

    /* Fight mode is the same decision as switching world, radar and look off,
     * applied once so no render path has to know about it. */
    /* No licence, no features. Everything below is gated on one flag, so an
     * unsigned session draws an empty frame instead of a partially working ESP.
     */
    int licensed = rr_auth_live() ? 1 : 0;
    if (!licensed) return;

    int fight = b->fight_mode;
    int m_player = b->master_player ? 1 : 0;
    int m_loot = b->master_loot && !fight;
    int m_world = b->master_world && !fight;
    int m_radar = b->master_radar && !fight;
    int m_look = b->master_look;

    if (m_look && (b->cham_on || b->vehicle_chams) && n > 0) {
        if (b->vehicle_chams) for (int i = 0; i < n; ++i) {
            const RR_PLAYER* p = &arr[i];
            if (!p->valid || !p->is_vehicle || !p->vehicle_cham_valid || !m_world ||
                (b->max_distance > 0 && p->dist > (float)b->max_distance / 100.0f)) continue;
            draw_vehicle_cham(p, cam, vw, vh);
        }
        gpu_mesh_flush();
        for (int i = 0; i < n; ++i) {
            const RR_PLAYER* p = &arr[i];
            if (!p->valid || (p->local && !b->show_self) || p->is_loot ||
                (b->max_distance > 0 && p->dist > (float)b->max_distance / 100.0f)) continue;
            if (p->is_vehicle) continue;
            if (!b->cham_on || !p->cham_valid) continue;
            if (!rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
            float fx, fy, hx, hy;
            if (!game_w2s(cam, &p->pos, vw, vh, &fx, &fy) && !game_w2s(cam, &p->head, vw, vh, &hx, &hy)) continue;
            if (mesh_highlight(p, cam, vw, vh, player_color(p))) ++b->telem_cham_n;
        }
        gpu_mesh_flush();
    }

    int drawn = 0, plates_drawn = 0;
    labels_reset();
    for (int i = 0; i < n; i++) {
        /* Apply the player drawing budget while walking the mixed snapshot. */
        if (drawn >= RR_MAX_PLAYERS) continue;
        const RR_PLAYER* p = &arr[i];
        if (!p->valid || (p->local && !b->show_self)) continue;
        if (!rr_relationship_allowed3(p->relationships, b->show_clan, b->show_police, b->show_party)) continue;
        if (!p->is_loot && !p->is_vehicle && !role_allowed(p->role, b)) continue;
        /* Menu settings are stored in centimetres; positions use metres. */
        {
            /* Per-role cap: police, robbers and civilians can be limited
             * independently without touching the global distance.
             */
            int cap = p->is_loot || p->is_vehicle ? b->max_distance : role_distance_cap(p->role, b);
            if (cap > 0 && p->dist > (float)cap / 100.0f) continue;
        }

        if (p->is_loot) {
            /* Carryables belong to the loot master, props to the world master. */
            if (p->is_loot <= 6 && p->is_loot >= 1) { if (!m_loot) continue; }
            else if (!m_world) continue;
            if (!world_marker_visible(p, b)) continue;
            if (b->world_range > 0 && p->dist > (float)b->world_range / 100.0f) continue;
            if (p->is_loot >= 5 && p->loot_value < b->loot_min_value) continue;
            draw_loot(p, cam, vw, vh);
            continue;
        }
        if (p->is_vehicle) {
            if (b->hide_local_vehicle && p->id == local_vehicle_id(arr, n)) continue;
            if (m_world && b->show_vehicle_markers) {
                float x, y;
                if (game_w2s(cam, &p->pos, vw, vh, &x, &y)) {
                    /* The kind is the vehicle class index (+1), so the glyph can
                     * follow it; `name` still carries the resolved model name. */
                    RGBA color = slot_color(10);
                    int mode = b->vehicle_label;
                    /* Body outline hugs the real hull; the glyph stays for
                     * distance reading when both are on.
                     */
                    int shape = b->vehicle_shape;
                    if (shape) draw_vehicle_outline(p, cam, vw, vh, color, 1.6f);
                    if (mode != 0 && b->vehicle_icons && (shape == 0 || shape == 2))
                        draw_vehicle_icon(x, y, p->is_vehicle, color, p->dist, p->name);
                    if (mode != 1) {
                        gpu_font(11.0f);
                        char vdist[40];
                        snprintf(vdist, sizeof vdist, "%.0fm", p->dist);
                        float lw2 = r_text_width(vdist);
                        float lx2 = x;
                        float ly2 = label_place(x, y + (shape ? 24.0f : 9.0f), lw2, 13.0f, &lx2);
                        r_text(lx2, ly2, vdist, slot_color(6), RT_CENTER | RT_OUTLINE);
                    }
                    if ((mode == 0 && shape == 0) || (shape == 0 && !b->vehicle_icons))
                        r_fill_ellipse(x, y, 3.0f, 3.0f, color);
                    if (mode == 1) continue;
                    char label[RR_NAME_MAX + 24];
                    const char* name = p->name[0] ? p->name : (p->is_vehicle == 2 ? "Helicopter" : "Car");
                    {
                        /* Owner role and speed: both already read, so the label
                         * costs nothing extra.
                         */
                        char extra[96] = "";
                        int at = 0;
                        if (b->car_owner && p->role[0]) at += snprintf(extra + at, sizeof extra - (size_t)at,
                                                       "  %s", p->role);
                        if (p->vehicle_speed > 1.0f && at < (int)sizeof extra)
                            at += snprintf(extra + at, sizeof extra - (size_t)at,
                                           "  %.0fkm/h", p->vehicle_speed * 3.6f);
                        if (b->show_vehicle_occupants && p->occupants_known)
                            snprintf(label, sizeof label, "%s%s  %d", name, extra, p->occupants);
                        else snprintf(label, sizeof label, "%s%s", name, extra);
                    }
                    if (p->dist < 80.0f) {
                        char full[RR_NAME_MAX + 32];
                        snprintf(full, sizeof full, "%s  %.0fm", label, p->dist);
                        gpu_font(10.5f);
                        float vw2 = r_text_width(full);
                        float lx4 = x;
                        float ly = label_place(x, y + (mode == 0 ? 5.0f : 9.0f), vw2, 13.0f, &lx4);
                        r_text(lx4, ly, full, slot_color(6), RT_CENTER | RT_OUTLINE);
                    }
                }
            }
            continue;
        }

        RR_PLAYER visual;
        if (p->cham_valid && p->cham_rig && p->cham_sample_at && (!p->inveh || p->full_rig)) {
            const CHAM_VISUAL_POSE* pose = cham_visual_pose(p);
            visual = *p;
            visual.pos = pose->anchors[0];
            visual.head = pose->anchors[1];
            memcpy(visual.bone, &pose->anchors[2], sizeof(visual.bone));
            p = &visual;
        }

        float fx = NAN, fy = NAN, hx = NAN, hy = NAN;
        /* Without a usable rig, estimate a seated body at 1.45 m and widen the
         * box to match the vehicle marker.
         */
        RR_V3 top = p->head;
        /* Use the resolved head joint for seated players when available; the
         * fixed-height fallback can place the marker above the vehicle roof.
         */
        if (p->inveh && !p->mesh_bones) { top.x = p->pos.x; top.y = p->pos.y + 1.45f; top.z = p->pos.z; }
        int feet_ok = game_w2s(cam, &p->pos, vw, vh, &fx, &fy);
        int head_ok = game_w2s(cam, &top, vw, vh, &hx, &hy);
        if ((!feet_ok && !head_ok) || !isfinite(fx) || !isfinite(fy) || !isfinite(hx) || !isfinite(hy)) continue;

        float bh = fabsf(fy - hy);
        if (bh < 4.0f) bh = 4.0f;
        if (p->inveh && bh > 420.0f) bh = 420.0f;
        float bw = bh * (p->inveh ? 1.30f : 0.52f) + fabsf(hx - fx);
        float bx = (fx + hx) * 0.5f - bw * 0.5f;
        float by = fminf(hy, fy);
        if (bx < -200 || bx > vw + 200 || by < -200 || by > vh + 200) continue;

        RGBA col = player_color(p);
        /* Distance fade: full colour until fade_start, then down to 45 % alpha at
         * the far end of the ESP range.
         */
        if (b->box_fade) {
            float near_m = (float)b->fade_start / 100.0f;
            float far_m = b->max_distance > 0 ? (float)b->max_distance / 100.0f : near_m + 200.0f;
            if (far_m < near_m + 1.0f) far_m = near_m + 1.0f;
            if (p->dist > near_m) {
                float t = (p->dist - near_m) / (far_m - near_m);
                if (t > 1.0f) t = 1.0f;
                unsigned a = (unsigned)(255.0f - 140.0f * t);
                col = (col & 0x00FFFFFFu) | (a << 24);
            }
        }
        if (p->dead) {
            /* downed: dim, but still visible */
            int a = 255 * 60 / 100;
            col = (col & 0x00FFFFFFu) | ((uint32_t)a << 24);
            if (b->show_corpse_mark) {
                /* Corpse: a flat cross on the ground where the body lies, sized
                 * by distance so it reads as a position rather than a marker in
                 * the air.
                 */
                float cs = fmaxf(6.0f, 26.0f - p->dist * 0.05f);
                gpu_pen(NX_RGBA(190, col), 1.4f);
                r_line(bx + bw * 0.5f - cs, by + bh, bx + bw * 0.5f + cs, by + bh + cs * 2.0f);
                r_line(bx + bw * 0.5f + cs, by + bh, bx + bw * 0.5f - cs, by + bh + cs * 2.0f);
            }
        }


        if (b->show_snapline) {
            /* The line starts at the bottom edge, but is clamped into a circle
             * around the crosshair so a target dead ahead does not get a line
             * that crosses the whole screen.
             */
            float ox = (float)vw * 0.5f, oy = (float)vh;
            float dx = ox - (bx + bw * 0.5f), dy = oy - (by + bh);
            float dist = sqrtf(dx * dx + dy * dy);
            float limit = (float)(b->snapline_radius > 0 ? b->snapline_radius : 90);
            if (dist > limit && dist > 1.0f) {
                ox = bx + bw * 0.5f + dx / dist * limit;
                oy = by + bh + dy / dist * limit;
            }
            gpu_pen(NX_RGBA(120, col), line_w);
            r_line(ox, oy, bx + bw * 0.5f, by + bh);
        }
        if (b->show_box) {
            draw_box(bx, by, bw, bh, col, line_w, b->box_style, b->show_box_fill);
        }
        /* Health. Three readings of the same value:
         *   0 rail on the left edge, 1 bar under the box, 2 segmented pips.
         * The hue carries the state so the digits only confirm it.
         */
        if (b->show_health && p->health >= 0 && bh > 6.0f) {
            int hp = p->health;
            if (hp > 100) hp = 100;
            RGBA fill = hp > 60 ? slot_color(15)
                      : hp > 30 ? slot_color(16)
                                : slot_color(17);
            if (b->health_style == 1) {
                float hbw = bw, hbh = 3.0f, hby = by + bh + 2.0f;
                r_fill(bx, hby, hbw, hbh, NX_RGBA(120, NX_INK));
                r_fill(bx, hby, hbw * (float)hp / 100.0f, hbh, fill);
            } else if (b->health_style == 2) {
                /* Pips: ten fixed segments, so a glance reads the tier without
                 * comparing tick lengths. */
                const int pips = 10;
                float pw = bw / (float)pips;
                int lit = (hp * pips + 99) / 100;
                for (int k = 0; k < pips; ++k) {
                    float px = bx + (float)k * pw;
                    float wseg = pw > 2.0f ? pw - 1.4f : pw;
                    r_fill(px, by + bh + 2.0f, wseg, 2.5f,
                           k < lit ? fill : NX_RGBA(120, NX_INK));
                }
            } else {
                float bw3 = 3.0f;
                float bx3 = bx - bw3 - 3.0f;
                float filled = bh * (float)hp / 100.0f;
                r_fill(bx3, by, bw3, bh, NX_RGBA(120, NX_INK));
                r_fill(bx3, by + bh - filled, bw3, filled, fill);
                if (b->health_numbers && bw > 26.0f) {
                    char hbuf[8];
                    snprintf(hbuf, sizeof hbuf, "%d", hp);
                    gpu_font(9.0f);
                    r_text(bx3 - 2.0f, by + bh * 0.5f - 4.5f, hbuf, fill, RT_RIGHT | RT_OUTLINE);
                }
            }
        }
        if (b->show_head) {
            /* Clamp the head-dot radius so nearby players do not produce oversized
             * markers.
             */
            float r = bw * 0.11f;
            if (r < 2.0f) r = 2.0f;
            if (r > 9.0f) r = 9.0f;
            if (b->show_marker_dot) r_fill_ellipse(hx, hy, r, r, col);
        }
        if (m_look && b->show_skeleton && (!p->inveh || p->full_rig) && !p->hidden_in_object &&
            (b->skel_distance <= 0 || p->dist <= (float)b->skel_distance / 100.0f)) {
            /* Weight by distance: a fixed pen turns a close rig into a blob and
             * a far one into a dotted smear. */
            float pen = line_w + (b->skel_style ? 0.0f : 0.35f);
            gpu_pen(col, pen);
            if (p->full_rig && p->nbones == RR_CHAM_BONES) {
                draw_full_skeleton(p,cam,vw,vh);
                if (b->skel_joints) {
                    /* Joint dots: ring the bend points only, the spine chain is
                     * already legible. Small enough to read as articulation. */
                    for (int k = 0; k < p->nbones; ++k) {
                        float jx, jy;
                        if (!game_w2s(cam, (const RR_V3*)p->bone[k], vw, vh, &jx, &jy)) continue;
                        if (k % 2) r_fill_ellipse(jx, jy, 1.7f, 1.7f, col);
                    }
                }
            } else if (p->nbones > 1) {
                /* spine chain and head from the animated SkeletonModel rig */
                for (int k = 0; k + 1 < p->nbones; k++) {
                    float ax, ay, bx2, by2;
                    if (!game_w2s(cam, (const RR_V3*)p->bone[k], vw, vh, &ax, &ay)) continue;
                    if (!game_w2s(cam, (const RR_V3*)p->bone[k + 1], vw, vh, &bx2, &by2)) continue;
                    r_line(ax, ay, bx2, by2);
                }
                if (b->skel_joints) {
                    for (int k = 0; k < p->nbones; ++k) {
                        float jx, jy;
                        if (!game_w2s(cam, (const RR_V3*)p->bone[k], vw, vh, &jx, &jy)) continue;
                        r_fill_ellipse(jx, jy, 1.6f, 1.6f, col);
                    }
                }
                float hxx, hyy;
                if (game_w2s(cam, (const RR_V3*)p->bone[p->nbones - 1], vw, vh, &hxx, &hyy)) {
                    float r = fabsf(fy - hyy) * 0.075f;
                    if (r < 2.5f) r = 2.5f;
                    if (r > 11.0f) r = 11.0f;
                    r_fill_ellipse(hxx, hyy - r * 0.5f, r, r, col);
                }
            } else {
                /* no rig data yet: two-segment torso fallback */
                float mid = by + bh * 0.55f;
                r_line(fx, by + bh * 0.10f, fx, mid);
                r_line(fx, mid, fx, by + bh);
                r_line(fx - bw * 0.30f, mid, fx + bw * 0.30f, mid);
            }
        }
        /* Plate. Name on the card above the box; range and weapon hang off their
         * own edges so the name never competes with them for width. Text is
         * outline-only, which stays legible over sky, walls and shopfront neon
         * without the old solid black slab.
         */
        /* Plate budget: names are the widest element, so a crowd at one depth
         * turns into a wall of text. Nearest contacts keep their plate, the rest
         * fall back to the box alone; 14 plates fits a 1080p frame.
         */
        if (b->show_name && plates_drawn < 14 &&
            (b->name_distance <= 0 || p->dist <= (float)b->name_distance / 100.0f)) {
            const char* nm = p->local ? "YOU"
                           : p->name[0] ? p->name
                           : 0;
            char idbuf[16];
            if (!nm && p->id) {
                idbuf[0] = '#';
                fmt_num(idbuf + 1, sizeof(idbuf) - 1, (unsigned)p->id, 0);
                nm = idbuf;
            }
            if (nm) {
                const char* rt = 0;
                if (b->show_role_tag) {
                    if (p->relationships == (RR_REL_CLAN | RR_REL_POLICE)) rt = "CLAN+PD";
                    else if (p->relationships & RR_REL_CLAN) rt = "CLAN";
                    else if (p->relationships & RR_REL_POLICE) rt = "POLICE";
                    else if (strstr(p->role, "cop")) rt = "COP";
                    else if (strstr(p->role, "robber")) rt = "ROBBER";
                    else if (strstr(p->role, "hubber") || strstr(p->role, "citizen")) rt = "CIV";
                }
                char who[RR_NAME_MAX + 20];
                if (rt) snprintf(who, sizeof who, "%s  %s", rt, nm);
                else snprintf(who, sizeof who, "%s", nm);
                ++plates_drawn;

                /* Scale with distance, but start large: the name is the thing the
                 * eye needs first, so far contacts still read. */
                float sz = p->dist > 45.0f ? 12.0f : p->dist > 20.0f ? 13.5f : 15.0f;
                gpu_font(sz);
                float tw = r_text_width(who);
                float th = sz + 3.0f;
                /* Name sits one row higher so the weapon line above the head has
                 * room; the plate and weapon never overlap. */
                float lx = fx;
                float ty = label_place(fx, by - th - (b->show_weapon ? 17.0f : 4.0f), tw, th, &lx);
                /* Role bar only, no slab behind the text: an outline keeps the
                 * glyphs readable and the scene stays visible through them. */
                if (b->name_plate) r_fill(lx - tw * 0.5f - 4.0f, ty, 2.0f, th, col);
                r_text(lx - tw * 0.5f, ty, who, slot_color(6), RT_LEFT | RT_OUTLINE);
                /* If the plate was pushed sideways off the box centre, a short
                 * tick ties it back to the owner. */
                if (fabsf(lx - fx) > 6.0f) {
                    gpu_pen(NX_RGBA(150, col), 1.0f);
                    r_line(fx, ty + th, lx, ty + th);
                }
            }
        }
        /* Weapon above the head and range below the feet: both read as belonging
         * to this contact and neither pushes the name off its plate.
         */
        if (b->show_weapon && b->weapon_label >= 1 &&
            (b->detail_distance <= 0 || p->dist <= (float)b->detail_distance / 100.0f)) {
            char wbuf[24] = "";
            if (p->weapon[0]) {
                size_t at = 0;
                for (const char* w = p->weapon; *w && *w != '_' && at + 1 < sizeof wbuf; ++w)
                    wbuf[at++] = (char)toupper((unsigned char)*w);
            } else {
                snprintf(wbuf, sizeof wbuf, "FISTS");
            }
            gpu_font(11.0f);
            float ww = r_text_width(wbuf);
            if (b->weapon_icons) r_rect(hx - ww * 0.5f - 7.0f, hy - 8.0f, 5.0f, 5.0f, slot_color(7), 1.0f);
            float wx = fx;
            float wy = label_place(fx, by - 15.0f, ww, 11.0f, &wx);
            r_text(wx, wy, wbuf, slot_color(7), RT_CENTER | RT_OUTLINE);
        }
        if (b->show_distance && p->dist >= 1.0f) {
            char dbuf[12];
            snprintf(dbuf, sizeof dbuf, "%.0fm", p->dist);
            gpu_font(11.5f);
            float dw = r_text_width(dbuf);
            float dx2 = fx;
            float dy2 = label_place(fx, by + bh + 3.0f, dw, 12.0f, &dx2);
            r_text(dx2, dy2, dbuf, slot_color(8), RT_CENTER | RT_OUTLINE);
        }
        if (p->hidden_in_object) {
            gpu_font(11.0f);
            r_text(fx, by - 40.0f,
                   p->hidden_in_object == 2 ? "POSSIBLY HIDING" : "HIDING",
                   slot_color(12), RT_CENTER | RT_OUTLINE);
        }
        if (p->inveh) {
            char vbuf[32];
            if (p->veh[0]) fmt_copy(vbuf, sizeof(vbuf), "IN ", p->veh);
            else fmt_copy(vbuf, sizeof(vbuf), "IN VEHICLE", 0);
            gpu_font(11.0f);
            r_text(fx, by - 40.0f, vbuf, slot_color(10), RT_CENTER | RT_OUTLINE);
        }
        /* Crouch state rides with the weapon line; the weapon itself is drawn
         * above the head now, so only the state tag remains here. */
        if (b->show_crouch && p->crouch == 1 &&
            (b->detail_distance <= 0 || p->dist <= (float)b->detail_distance / 100.0f)) {
            gpu_font(9.5f);
            float cw2 = r_text_width("CRCH");
            float cx2 = fx;
            float cy2 = label_place(fx, by + bh + 15.0f, cw2, 11.0f, &cx2);
            r_text(cx2, cy2, "CRCH", slot_color(7), RT_CENTER | RT_OUTLINE);
        }
        if (b->show_armor && p->armor == 1) {
            gpu_font(9.0f);
            float aw = r_text_width("ARMOR");
            float ax = fx, ay = label_place(fx, by - 27.0f, aw, 10.0f, &ax);
            r_text(ax, ay, "ARMOR", slot_color(9), RT_CENTER | RT_OUTLINE);
        }
        if (p->dead) {
            gpu_font(10.0f);
            r_text(fx, by + bh * 0.5f, "DOWN", slot_color(5), RT_CENTER | RT_OUTLINE);
        }
        drawn++;
    }

    /* Aim target line: centre to the picked joint. Drawn from the same pick the
     * mouse step uses, so it never points at a candidate the aim ignores.
     */
    if (b->master_aim && b->aa_on && b->show_aim_line) {
        for (int i = 0; i < n; ++i) {
            const RR_PLAYER* t = &arr[i];
            if (!t->valid || t->local) continue;
            float sx, sy;
            if (!game_w2s(cam, &t->head, vw, vh, &sx, &sy)) continue;
            float dx = sx - (float)vw * 0.5f, dy = sy - (float)vh * 0.5f;
            if (dx*dx + dy*dy > (float)b->aa_fov_px * (float)b->aa_fov_px) continue;
            gpu_pen(NX_RGBA(120, slot_color(14)), 1.0f);
            r_line((float)vw * 0.5f, (float)vh * 0.5f, sx, sy);
            break;
        }
    }
    /* Aim-assist FOV circle: same circle that defines the capture zone. */
    if (b->master_aim && b->aa_on && b->aa_show_fov) {
        int r = b->aa_fov_px;
        if (r < 10) r = 10;
        if (r > 1200) r = 1200;
        r_ellipse((float)vw * 0.5f, (float)vh * 0.5f, (float)r, (float)r,
                  slot_color(14), 1.0f);
    }
    /* Target line: crosshair to the point the aim is currently driving at. */
    if (b->show_target_line && InterlockedCompareExchange(&g_aim_valid, 0, 0)) {
        LONG ax = InterlockedCompareExchange(&g_aim_cx, 0, 0);
        LONG ay = InterlockedCompareExchange(&g_aim_cy, 0, 0);
        if (ax > 0 && ay > 0) {
            gpu_pen(NX_RGBA(150, slot_color(7)), 1.2f);
            r_line((float)vw * 0.5f, (float)vh * 0.5f, (float)ax, (float)ay);
        }
    }
    if (m_player) draw_oof(arr, n, cam, vw, vh, b);
    if (m_radar && b->radar_on && n > 0) draw_radar(arr, n, cam, vw, vh, b);

    b->telem_targets = drawn;
}












