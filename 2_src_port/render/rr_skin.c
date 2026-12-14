/* rr_skin.c - skeletal overlay, chams and rig diagnostics.
 * Extracted from rr_draw.c; see rr_render_internal.h for the seams.
 */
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

#include "nexus_theme.h"
#include "rr_render.h"
#include "rr_render_internal.h"


static int g_cham_diag_enabled;
static RR_CHAM_DIAG g_cham_diag;
void cham_diag_enable(void) { memset(&g_cham_diag,0,sizeof(g_cham_diag)); g_cham_diag_enabled=1; }
RR_CHAM_DIAG cham_diag_results(void) { return g_cham_diag; }

const CHAM_VISUAL_POSE* cham_visual_pose(const RR_PLAYER* p) {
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
int mesh_highlight(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh, RGBA color) {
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
void draw_full_skeleton(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh) {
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

/* Skeleton overlay for one resolved contact. Kept here rather than in the
 * orchestrator so the whole skeletal layer - chams, bones, joints - has one
 * owner. `look_on` is the master gate, passed in so the module does not need
 * the whole config decision tree.
 */
static const int k_major_joints[] = {
    RR_RIG_M_SPINE_1_JNT, RR_RIG_M_SPINE_2_JNT, RR_RIG_M_SPINE_3_JNT,
    RR_RIG_M_NECK_JNT, RR_RIG_M_HEAD_1_JNT,
    RR_RIG_L_ARM_0_JNT, RR_RIG_L_ARM_1_JNT, RR_RIG_L_ARM_2_JNT, RR_RIG_L_ARM_3_JNT,
    RR_RIG_R_ARM_0_JNT, RR_RIG_R_ARM_1_JNT, RR_RIG_R_ARM_2_JNT, RR_RIG_R_ARM_3_JNT,
    RR_RIG_L_LEG_1_JNT, RR_RIG_L_LEG_2_JNT, RR_RIG_L_LEG_3_JNT,
    RR_RIG_R_LEG_1_JNT, RR_RIG_R_LEG_2_JNT, RR_RIG_R_LEG_3_JNT,
};

static void draw_major_joints(const RR_PLAYER* p, const RR_CAMERA* cam, int vw, int vh, RGBA col) {
    for (size_t j = 0; j < sizeof(k_major_joints) / sizeof(k_major_joints[0]); ++j) {
        int k = k_major_joints[j];
        if (k >= p->nbones) continue;
        float jx, jy;
        if (!game_w2s(cam, (const RR_V3*)p->bone[k], vw, vh, &jx, &jy)) continue;
        r_fill_ellipse(jx, jy, 2.0f, 2.0f, col);
    }
}

void skin_draw_skeleton(const CONTACT* c, const RR_CAMERA* cam, int vw, int vh, int look_on) {
    const RR_PLAYER* p = c->p;
    const BR_Config* b = c->b;
    RGBA col = c->col;
    float line_w = c->line_w;
    float fx = c->fx, fy = c->fy;
    float bx = c->bx, by = c->by, bw = c->bw, bh = c->bh;

    if (look_on && b->show_skeleton && !p->hidden_in_object && !p->inveh &&
        (b->max_distance <= 0 || p->dist <= (float)b->max_distance / 100.0f)) {
        /* Seated characters use the vehicle transform; a standing rig projected
         * inside the cabin read as the "demo skeleton". The vehicle card/hull
         * owns that state instead. */
        /* Weight by distance: a fixed pen turns a close rig into a blob and
         * a far one into a dotted smear. */
        /* Spec: 2 px stroke, 6 px joint nodes. Weighted by nothing - the
         * reference sheet wants one consistent weight, not distance blobs. */
        float pen = line_w < 2.0f ? 2.0f : line_w;
        gpu_pen(col, pen);
        if (p->full_rig && p->nbones == RR_CHAM_BONES) {
            draw_full_skeleton(p,cam,vw,vh);
            if (b->skel_joints) draw_major_joints(p, cam, vw, vh, col);
        } else if (p->nbones > 1 && (p->mesh_bones || p->inveh)) {
            /* Spine chain from the animated SkeletonModel rig. Standing rows
             * wait for mesh_bones: the replica palette is often still the
             * default pose for the first samples, which read as a broken
             * skeleton that later "fixed itself" when the live mesh arrived. */
            for (int k = 0; k + 1 < p->nbones; k++) {
                float ax, ay, bx2, by2;
                if (!game_w2s(cam, (const RR_V3*)p->bone[k], vw, vh, &ax, &ay)) continue;
                if (!game_w2s(cam, (const RR_V3*)p->bone[k + 1], vw, vh, &bx2, &by2)) continue;
                r_line(ax, ay, bx2, by2);
            }
            if (b->skel_joints) draw_major_joints(p, cam, vw, vh, col);
            float hxx, hyy;
            if (game_w2s(cam, (const RR_V3*)p->bone[p->nbones - 1], vw, vh, &hxx, &hyy)) {
                float r = fabsf(fy - hyy) * 0.075f;
                if (r < 2.5f) r = 2.5f;
                if (r > 11.0f) r = 11.0f;
                r_fill_ellipse(hxx, hyy - r * 0.5f, r, r, col);
            }
        }
        /* Box-derived fallback: when the native rig is not available (remote
         * SkeletonModel empty on this build), draw an estimated head/spine/limb
         * skeleton inside the projected box. It is deliberately a light
         * estimate, not a fake joint palette; it keeps the layer useful while
         * the native updater is unresolved. Standing players wait for the
         * native chain instead of showing the rough estimate, which read as a
         * broken skeleton for the first pose reads; seated players keep it. */
        else if (p->inveh) {
            float sx = bx, sw = bw;
            if (p->inveh) {
                sw = bh * 0.34f;
                sx = bx + bw * 0.5f - sw * 0.5f;
            }
            float cx = sx + sw * 0.5f;
            float head_y = by + bh * 0.10f;
            float neck_y = by + bh * 0.20f;
            float hip_y = by + bh * 0.58f;
            float knee_y = by + bh * 0.78f;
            float foot_y = by + bh * 0.98f;
            float shoulder = sw * 0.28f;
            float hip_w = sw * 0.18f;
            gpu_pen(col, pen);
            if (p->inveh) {
                float knee_fwd = sw * 0.42f;
                float wheel_y = neck_y + bh * 0.22f;
                RGBA body = (RGBA)((col & 0x00FFFFFFu) | 0x56000000u);
                r_fill_ellipse(cx, (neck_y + hip_y) * 0.5f, sw * 0.34f,
                               (hip_y - neck_y) * 0.58f, body);
                r_fill_ellipse(cx, head_y, 5.0f, 5.0f, body);
                gpu_pen(body, pen + 2.0f);
                r_line(cx, neck_y, cx, hip_y);
                r_line(cx, neck_y, cx - shoulder, neck_y + bh * 0.08f);
                r_line(cx, neck_y, cx + shoulder, neck_y + bh * 0.08f);
                r_line(cx - shoulder, neck_y + bh * 0.08f, cx - shoulder * 1.55f, wheel_y);
                r_line(cx + shoulder, neck_y + bh * 0.08f, cx + shoulder * 1.55f, wheel_y);
                r_line(cx, hip_y, cx - knee_fwd, knee_y);
                r_line(cx, hip_y, cx + knee_fwd, knee_y);
                r_line(cx - knee_fwd, knee_y, cx - knee_fwd * 1.15f, foot_y);
                r_line(cx + knee_fwd, knee_y, cx + knee_fwd * 1.15f, foot_y);
                r_fill_ellipse(cx, head_y, 4.0f, 4.0f, col);
                if (b->skel_joints) {
                    r_fill_ellipse(cx, neck_y, 2.5f, 2.5f, col);
                    r_fill_ellipse(cx, hip_y, 2.5f, 2.5f, col);
                    r_fill_ellipse(cx - knee_fwd, knee_y, 2.5f, 2.5f, col);
                    r_fill_ellipse(cx + knee_fwd, knee_y, 2.5f, 2.5f, col);
                }
            } else {
                r_line(cx, neck_y, cx, hip_y);
                r_line(cx, neck_y, cx - shoulder, neck_y + bh * 0.10f);
                r_line(cx, neck_y, cx + shoulder, neck_y + bh * 0.10f);
                r_line(cx - shoulder, neck_y + bh * 0.10f, cx - shoulder * 1.25f, hip_y);
                r_line(cx + shoulder, neck_y + bh * 0.10f, cx + shoulder * 1.25f, hip_y);
                r_line(cx, hip_y, cx - hip_w, knee_y);
                r_line(cx, hip_y, cx + hip_w, knee_y);
                r_line(cx - hip_w, knee_y, cx - hip_w, foot_y);
                r_line(cx + hip_w, knee_y, cx + hip_w, foot_y);
                r_fill_ellipse(cx, head_y, 4.0f, 4.0f, col);
                if (b->skel_joints) {
                    r_fill_ellipse(cx, neck_y, 2.5f, 2.5f, col);
                    r_fill_ellipse(cx, hip_y, 2.5f, 2.5f, col);
                    r_fill_ellipse(cx - hip_w, knee_y, 2.5f, 2.5f, col);
                    r_fill_ellipse(cx + hip_w, knee_y, 2.5f, 2.5f, col);
                }
            }
        }
    }
}

/* ---- 3D hitbox visualisation (WP-05) -----------------------------------
 * The aim math already uses spheres and capsules; this draws them so the user
 * can see exactly what the picker samples. Radii are metres, projected to
 * pixels per frame, so the shape scales with distance like the body does.
 */
static float hitbox_screen_radius(const RR_CAMERA* cam, RR_V3 centre, float radius_m,
                                  int vw, int vh) {
    if (!cam || !cam->valid || radius_m <= 0.0f) return 0.0f;
    RR_V3 edge = { centre.x + cam->right.x * radius_m,
                   centre.y + cam->right.y * radius_m,
                   centre.z + cam->right.z * radius_m };
    float ax, ay, bx, by;
    if (!game_w2s(cam, &centre, vw, vh, &ax, &ay)) return 0.0f;
    if (!game_w2s(cam, &edge, vw, vh, &bx, &by)) return 0.0f;
    float r = fabsf(bx - ax);
    return isfinite(r) ? r : 0.0f;
}

void hitboxes_draw(const CONTACT* c, const RR_CAMERA* cam, int vw, int vh) {
    if (!c || !c->p || !cam) return;
    const RR_PLAYER* p = c->p;
    const BR_Config* b = c->b;
    if (!b->show_hitbox || p->nbones < 1) return;

    /* Joint -> radius. The aim picker uses the same head/chest/pelvis ring. */
    static const struct { int joint; float radius; } shapes[] = {
        { RR_RIG_M_HEAD_1_JNT, 0.11f },
        { RR_RIG_M_NECK_JNT,   0.07f },
        { RR_RIG_M_SPINE_3_JNT, 0.16f },
        { RR_RIG_M_SPINE_1_JNT, 0.15f },
    };
    RGBA col = style_slot(7);
    int capsule = b->hitbox_style != 0;

    for (int i = 0; i < (int)(sizeof shapes / sizeof shapes[0]); ++i) {
        int j = shapes[i].joint;
        if (j < 0 || j >= RR_CHAM_BONES || j >= p->nbones) continue;
        RR_V3 centre = *(const RR_V3*)p->bone[j];
        float r = hitbox_screen_radius(cam, centre, shapes[i].radius, vw, vh);
        if (r < 1.2f || r > 220.0f) continue;
        float sx, sy;
        if (!game_w2s(cam, &centre, vw, vh, &sx, &sy)) continue;
        if (capsule) {
            /* Capsule = the joint sphere plus the segment to the next ring,
             * drawn as a thick stroke so it reads as volume at a distance.
             */
            int next = shapes[i].joint;
            (void)next;
            float pen = r * 0.55f;
            if (pen < 1.0f) pen = 1.0f;
            if (pen > 18.0f) pen = 18.0f;
            gpu_pen(col, pen);
            if (i + 1 < (int)(sizeof shapes / sizeof shapes[0])) {
                int jn = shapes[i + 1].joint;
                if (jn >= 0 && jn < RR_CHAM_BONES && jn < p->nbones) {
                    float nx, ny;
                    RR_V3 nc = *(const RR_V3*)p->bone[jn];
                    if (game_w2s(cam, &nc, vw, vh, &nx, &ny))
                        r_line(sx, sy, nx, ny);
                }
            }
        } else {
            r_ellipse(sx, sy, r, r, col, 1.1f);
        }
    }
}
