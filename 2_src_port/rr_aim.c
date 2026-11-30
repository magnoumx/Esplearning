/* rr_aim.c - Select target points and convert projected errors to mouse counts.
 * Selection uses snapshot data; the caller decides whether to send input.
 */
#include "rr_aim.h"
#include "rr_render.h"
#include "rr_friends.h"
#include "menu_bridge.h"
#include "rr_cham_anchors.h"
#include "rr_body_joints.h"
#include "menu_bridge.h"
#include <math.h>
#include <string.h>
#include <ctype.h>

/* Role gate mirroring the ESP filter, so aim and screen agree on candidates. */
static int aim_role_allowed(const char* role, const BR_Config* c) {
    if (strstr(role, "cop"))      return c->aa_target_cop;
    if (strstr(role, "robber"))   return c->aa_target_robber;
    if (strstr(role, "prisoner")) return c->aa_target_prisoner;
    if (strstr(role, "soldier"))  return c->aa_target_soldier;
    if (strstr(role, "citizen") || strstr(role, "civilian") || strstr(role, "hubber"))
        return c->aa_target_citizen;
    return 1;
}


/* Weapon class from the resolved item name.
 *
 * Bone priority and effective range follow the class, so the same slider set
 * behaves sensibly for a pistol and a sniper instead of averaging into
 * something wrong for both. Unknown names fall back to the rifle profile.
 */
enum { WC_UNKNOWN, WC_RIFLE, WC_SMG, WC_SNIPER, WC_SHOTGUN, WC_PISTOL, WC_MELEE };
static int weapon_class(const char* name) {
    if (!name || !name[0]) return WC_UNKNOWN;
    char k[24];
    size_t n = 0;
    for (const unsigned char* c = (const unsigned char*)name; *c && n < sizeof k - 1; ++c)
        if (isalnum(*c)) k[n++] = (char)tolower(*c);
    k[n] = 0;
    if (strstr(k, "sniper") || strstr(k, "awp") || strstr(k, "dmr") || strstr(k, "hunting")) return WC_SNIPER;
    if (strstr(k, "shotgun") || strstr(k, "pump") || strstr(k, "doublebarrel")) return WC_SHOTGUN;
    if (strstr(k, "smg") || strstr(k, "mp5") || strstr(k, "uzi") || strstr(k, "vector")) return WC_SMG;
    if (strstr(k, "pistol") || strstr(k, "revolver") || strstr(k, "deagle") || strstr(k, "glock")) return WC_PISTOL;
    if (strstr(k, "knife") || strstr(k, "bat") || strstr(k, "machete") || strstr(k, "axe")) return WC_MELEE;
    if (strstr(k, "rifle") || strstr(k, "ak") || strstr(k, "m4") || strstr(k, "scar") || strstr(k, "lmg"))
        return WC_RIFLE;
    return WC_UNKNOWN;
}

/* Range cap (metres) and bone group the class prefers. 0 = keep the caller's. */
static float weapon_range_cap(int wc) {
    switch (wc) {
        case WC_SHOTGUN: return 60.0f;
        case WC_SMG:     return 120.0f;
        case WC_PISTOL:  return 80.0f;
        case WC_MELEE:   return 12.0f;
        case WC_SNIPER:  return 0.0f;      /* no extra cap */
        default:         return 0.0f;
    }
}

/* Class of the local player's weapon, refreshed by rr_aim_set_weapon(). */
static int g_weapon_class = WC_UNKNOWN;

static int multipoint_point(const RR_PLAYER* p, int group, const RR_CAMERA* cam,
                            int width, int height, RR_V3* out, int (*clear)(RR_V3, RR_V3),
                            int scale_pct);

void rr_aim_set_weapon(const char* name) { g_weapon_class = weapon_class(name); }

RR_AIM_PICK rr_aim_pick(const RR_PLAYER* players, int count, const RR_CAMERA* camera,
                       int width, int height, const BR_Config* config,
                       uint64_t locked_addr, int32_t locked_id, int (*clear)(RR_V3, RR_V3)) {
    RR_AIM_PICK best = {0};
    float best_priority = INFINITY, best_d2 = INFINITY;
    float cx = width * 0.5f, cy = height * 0.5f;
    float radius = (float)(config->aa_fov_px > 0 ? config->aa_fov_px : 150);
    /* A lock is sticky within a wider cone, not forever: with an infinite limit
     * the aim never let go of the first target, so it dragged the view across the
     * map at a far-away player. 2.2x the acquisition FOV keeps the lock through
     * small swings and releases it once the target genuinely leaves.
     */
    float limit = radius * radius * (locked_addr ? 4.84f : 1.0f);
    int group = config->aa_bone;
    for (int i = 0; i < count; ++i) {
        const RR_PLAYER* p = &players[i];
        if (locked_addr && (p->addr != locked_addr || p->id != locked_id)) continue;
        if (!p->addr || !p->valid || p->dead || p->is_vehicle || p->is_loot || p->local || p->hidden_in_object) continue;
        if (config->hide_local_vehicle && p->inveh && p->vehicle_id >= 0) {
            int lid = rr_local_vehicle_id(players, count);
            if (lid >= 0 && p->vehicle_id == lid) continue;
        }
        if (config->friends_on && rr_friend_matches(p->name)) continue;
        if (!rr_relationship_allowed3(p->relationships, config->aa_target_clan, config->aa_target_police, config->aa_target_party)) continue;
        if (!aim_role_allowed(p->role, config)) continue;
        /* Deadzone: the picker still returns a target inside it, so the crosshair
         * does not flicker at the boundary; the caller skips the mouse move. */

        /* Effective range: the caller's configured cap, tightened by what the
         * equipped weapon can actually reach.
         */
        float cap = (config->aa_dist > 0) ? (float)config->aa_dist : 0.0f;
        float wcap = weapon_range_cap(g_weapon_class);
        if (wcap > 0.0f && (cap <= 0.0f || wcap < cap)) cap = wcap;
        if (!isfinite(p->dist) || (cap > 0.0f && p->dist > cap)) continue;

        float sx, sy;
        /* Shotgun and pistol spread make a head pick a coin flip; the chest is
         * the honest target there. Melee goes for the body centre.
         */
        int bone_group = group;
        if (g_weapon_class == WC_SHOTGUN || g_weapon_class == WC_PISTOL) {
            if (group == RR_AIM_HEAD) bone_group = RR_AIM_CHEST;
        } else if (g_weapon_class == WC_MELEE) {
            bone_group = RR_AIM_FEET;
        }
        RR_V3 point;
        int have_point = 0;
        if (config->aa_multipoint)
            have_point = multipoint_point(p, bone_group, camera, width, height, &point, clear,
                                          config->aa_multipoint_scale);
        if (!have_point) have_point = rr_aim_point(p, bone_group, camera, width, height, &point);
        if (!have_point ||
            !game_w2s(camera, &point, width, height, &sx, &sy)) continue;
        float dx = sx - cx, dy = sy - cy;
        float d2 = dx*dx + dy*dy;
        if (!isfinite(d2) || d2 > limit) continue;
        /* Keep acquisition outside the FOV cheap. If the nearest member is
         * blocked, search the same area for another visible joint. */
        if (clear && !clear(camera->pos,point)) {
            if (!rr_aim_visible_point(p,bone_group,camera,width,height,&point,clear) ||
                !game_w2s(camera,&point,width,height,&sx,&sy)) continue;
            dx=sx-cx; dy=sy-cy; d2=dx*dx+dy*dy;
            if (!isfinite(d2) || d2>limit) continue;
        }
        float priority = config->aa_closest_first ? p->dist : d2;
        if (priority < best_priority || (priority == best_priority && d2 < best_d2)) {
            best = (RR_AIM_PICK){p, point, dx, dy};
            best_priority = priority;
            best_d2 = d2;
        }
        if (locked_addr) break;
    }
    return best;
}

static float aim_response_ms(int smooth) {
    return 12.0f + 8.0f * fmaxf(1.0f, fminf(10.0f, (float)smooth));
}

int rr_aim_motion_point(RR_V3 point, RR_V3 position, RR_V3 previous,
                        unsigned sample_ms, unsigned age_ms, int smooth, RR_V3* out) {
    if (sample_ms < 8 || sample_ms > 120 || age_ms > 80) return 0;
    float vx = (position.x - previous.x) * 1000.0f / sample_ms;
    float vz = (position.z - previous.z) * 1000.0f / sample_ms;
    float speed = hypotf(vx, vz);
    if (!(speed >= 0.2f && speed <= 20.0f)) return 0;

    /* Lead through the whole smoothing delay, not just part of it, plus the
     * age of the snapshot the point came from. At equilibrium that cancels the
     * lag of an exponential follow, so a constant-velocity target settles on
     * the crosshair instead of trailing behind it. The cap bounds the
     * extrapolation error when a target changes direction mid-lead. */
    float seconds = (aim_response_ms(smooth) + (float)age_ms) * 0.001f;
    seconds = fminf(seconds, 0.20f);
    *out = (RR_V3){ point.x + vx * seconds, point.y, point.z + vz * seconds };
    return 1;
}

static int aim_axis(float error, float gain, float limit, float* carry) {
    if (fabsf(error) < 0.35f) {
        *carry = 0.0f;
        return 0;
    }
    if (error * *carry < 0.0f) *carry = 0.0f;
    /* A large correction must not be rate-limited by the smoothing limit, or
     * the first frames after a flick stay behind a fast target. */
    float need = fabsf(error) * 0.5f;
    if (need > limit) limit = need < 160.0f ? need : 160.0f;
    float step = fmaxf(-limit, fminf(limit, error * gain + *carry));
    int counts = (int)step;
    *carry = step - counts;
    return counts;
}

void rr_aim_step(RR_AIM_STEER* state, float dx, float dy, float fov, int height,
                 int smooth, int cal, unsigned elapsed_ms, int firing, int* mx, int* my) {
    *mx = *my = 0;
    if (!isfinite(dx) || !isfinite(dy) || !(fov > 10.0f && fov < 170.0f) || height < 16) {
        *state = (RR_AIM_STEER){0};
        return;
    }
    /* Project to the equivalent error at 1080p / 60 degrees. The same
     * angular error should produce the same correction at a different zoom. */
    float scale = (1080.0f / height) * (tanf(fov * 3.14159265f / 360.0f) / 0.57735027f);
    /* Convert the normalized pixel error to mouse counts using cal. This
     * ratio depends on the game sensitivity; --aimtest measures it for the current
     * setup. A value of 100 assumes one count per reference pixel.
     */
    if (!(cal > 0)) cal = 100;
    float calib = (float)cal / 100.0f;
    scale *= calib;
    /* Scale the per-step limit with calibration so it represents a similar
     * angular correction at different sensitivities.
     */
    float limit = fmaxf(8.0f, 32.0f * calib);
    float dt = (float)(elapsed_ms > 24 ? 24 : elapsed_ms);
    float response = aim_response_ms(smooth);
    float gain = 1.0f - expf(-dt / response);
    float vertical_gain = firing ? 1.0f - expf(-dt / (response * 0.8f)) : gain;
    *mx = aim_axis(dx * scale, gain, limit, &state->carry_x);
    *my = aim_axis(dy * scale, vertical_gain, limit, &state->carry_y);
}

int rr_aim_bone_in_group(int group, int bone) {
    if (bone<0 || bone>=RR_CHAM_BONES) return 0;
    switch (group) {
    case RR_AIM_HEAD: return bone>=RR_RIG_M_HEAD_1_JNT && bone<=RR_RIG_M_TONGUE_3_JNT;
    case RR_AIM_NECK: return bone==RR_RIG_M_NECK_JNT || bone==RR_RIG_L_ARM_0_JNT || bone==RR_RIG_R_ARM_0_JNT;
    case RR_AIM_CHEST: return bone==RR_RIG_M_SPINE_2_JNT || bone==RR_RIG_M_SPINE_3_JNT;
    case RR_AIM_PELVIS: return bone==RR_RIG_M_SPINE_1_JNT || bone==RR_RIG_L_LEG_1_JNT || bone==RR_RIG_R_LEG_1_JNT;
    case RR_AIM_ARMS: return (bone>=RR_RIG_L_ARM_0_JNT && bone<=RR_RIG_L_ARM_3_JNT) ||
                            (bone>=RR_RIG_R_ARM_0_JNT && bone<=RR_RIG_R_ARM_3_JNT) ||
                            bone==RR_RIG_L_ARMTWIST_JNT || bone==RR_RIG_R_ARMTWIST_JNT;
    case RR_AIM_LEGS: return (bone>=RR_RIG_L_LEG_1_JNT && bone<=RR_RIG_L_LEG_3_JNT) ||
                            (bone>=RR_RIG_R_LEG_1_JNT && bone<=RR_RIG_R_LEG_3_JNT);
    case RR_AIM_FACE: return bone>=RR_RIG_L_EYELIDUP_JNT && bone<=RR_RIG_M_TONGUE_3_JNT;
    case RR_AIM_HANDS: return (bone>=RR_RIG_L_ARM_3_JNT && bone<=RR_RIG_L_THUMB_3_JNT) ||
                             (bone>=RR_RIG_R_ARM_3_JNT && bone<=RR_RIG_R_THUMB_3_JNT);
    case RR_AIM_FEET: return (bone>=RR_RIG_L_LEG_3_JNT && bone<=RR_RIG_L_FOOT_2_JNT) ||
                            (bone>=RR_RIG_R_LEG_3_JNT && bone<=RR_RIG_R_FOOT_2_JNT);
    case RR_AIM_CLOSEST: return rr_rig_is_body_joint(bone);
    default: return 0;
    }
}

/* Last bone chosen per group. Re-picking "the nearest bone" every tick hops
 * between joints a few pixels apart, and the crosshair follows the hops instead
 * of the body. Holding the previous bone while it stays valid makes the aim
 * smooth and the flick land where the first pick did.
 */
static int g_sticky_bone = -1;
static int g_sticky_group = -1;

void rr_aim_reset_sticky(void) { g_sticky_bone = -1; g_sticky_group = -1; }

static int full_rig_point(const RR_PLAYER* p, int group, const RR_CAMERA* cam,
                          int width, int height, RR_V3* out, int (*clear)(RR_V3, RR_V3)) {
    if (!cam || !cam->valid || width<1 || height<1 || p->nbones!=RR_CHAM_BONES) return 0;
    /* Sticky pass: one bone, revalidated. */
    if (g_sticky_group == group && g_sticky_bone >= 0 && g_sticky_bone < RR_CHAM_BONES &&
        rr_aim_bone_in_group(group, g_sticky_bone)) {
        RR_V3 point={p->bone[g_sticky_bone][0],p->bone[g_sticky_bone][1],p->bone[g_sticky_bone][2]};
        float dx=point.x-p->pos.x,dy=point.y-p->pos.y,dz=point.z-p->pos.z,x,y;
        if (isfinite(dx) && isfinite(dy) && isfinite(dz) && dx*dx+dy*dy+dz*dz<=36.0f &&
            game_w2s(cam,&point,width,height,&x,&y) && isfinite(x) && isfinite(y) &&
            (!clear || clear(cam->pos,point))) {
            *out=point; return 1;
        }
    }
    int found=0; float best=INFINITY; int best_bone=-1;
    for (int bone=0;bone<RR_CHAM_BONES;++bone) {
        if (!rr_aim_bone_in_group(group,bone)) continue;
        RR_V3 point={p->bone[bone][0],p->bone[bone][1],p->bone[bone][2]};
        float dx=point.x-p->pos.x,dy=point.y-p->pos.y,dz=point.z-p->pos.z,x,y;
        if (!isfinite(dx) || !isfinite(dy) || !isfinite(dz) || dx*dx+dy*dy+dz*dz>36.0f ||
            !game_w2s(cam,&point,width,height,&x,&y) || !isfinite(x) || !isfinite(y)) continue;
        float sx=x-width*.5f,sy=y-height*.5f,score=sx*sx+sy*sy;
        if (score>=best || !isfinite(score) || (clear && !clear(cam->pos,point))) continue;
        *out=point; best=score; best_bone=bone; found=1;
    }
    if (found) { g_sticky_bone = best_bone; g_sticky_group = group; }
    return found;
}

static int mesh_anchor(const RR_PLAYER* p, int index, RR_V3* out) {
    if (!p->cham_valid || index<0 || index>=12) return 0;
    const RR_CHAM_ANCHOR* a=&rr_cham_anchors[index];
    const float* m=p->cham_skin[a->bone];
    out->x=m[0]*a->p[0]+m[1]*a->p[1]+m[2]*a->p[2]+m[3];
    out->y=m[4]*a->p[0]+m[5]*a->p[1]+m[6]*a->p[2]+m[7];
    out->z=m[8]*a->p[0]+m[9]*a->p[1]+m[10]*a->p[2]+m[11];
    float dx=out->x-p->pos.x,dy=out->y-p->pos.y,dz=out->z-p->pos.z;
    return isfinite(dx) && isfinite(dy) && isfinite(dz) && dx*dx+dy*dy+dz*dz<36.0f;
}

static RR_V3 group_point(const RR_PLAYER* p, int group) {
    RR_V3 joint;
    if (mesh_anchor(p,group,&joint)) return joint;
    int idx = p->bone_group[group];
    if (p->nbones > 0 && p->nbones <= RR_MAX_BONES && idx >= 0 && idx < p->nbones) {
        RR_V3 v = { p->bone[idx][0], p->bone[idx][1], p->bone[idx][2] };
        return v;
    }
    /* When the game has not created the skeleton, estimate from the character
     * origin. These are position estimates, not measured bone transforms. */
    static const float standing[4] = { 1.65f, 1.48f, 1.20f, 0.88f };
    static const float crouched[4] = { 1.00f, 0.90f, 0.72f, 0.48f };
    RR_V3 v = p->pos;
    v.y += p->crouch == 1 ? crouched[group] : standing[group];
    return v;
}

static int limb_point(const RR_PLAYER* p, int group, const RR_CAMERA* cam, int width, int height,
                      RR_V3* out, int (*clear)(RR_V3, RR_V3)) {
    int start=group==5?4:8,found=0; float best=0;
    for (int side=0;side<2;++side) {
        RR_V3 a,b; float x,y;
        if (!mesh_anchor(p,start+side*2,&a) || !mesh_anchor(p,start+side*2+1,&b)) continue;
        RR_V3 mid={(a.x+b.x)*0.5f,(a.y+b.y)*0.5f,(a.z+b.z)*0.5f};
        if (!game_w2s(cam,&mid,width,height,&x,&y)) continue;
        float dx=x-width*0.5f,dy=y-height*0.5f,dist=dx*dx+dy*dy;
        if ((!found || dist<best) && (!clear || clear(cam->pos,mid))) {
            *out=mid;best=dist;found=1;
        }
    }
    return found;
}


/* Multipoint sampling.
 *
 * One bone is a coin flip when most of the body is behind cover. This walks a
 * small lattice around the selected bone on the bone plane, scaled by the
 * config, and keeps the visible sample closest to the crosshair. Cost is a
 * handful of projections per candidate and only runs when enabled.
 */
static int multipoint_point(const RR_PLAYER* p, int group, const RR_CAMERA* cam,
                            int width, int height, RR_V3* out, int (*clear)(RR_V3, RR_V3),
                            int scale_pct) {
    if (!p || !out || !cam) return 0;
    if (group >= RR_AIM_GROUP_COUNT) group = RR_AIM_HEAD;
    RR_V3 base = group_point(p, group);
    /* The body plane right/up at the bone: reuse the camera basis, it is close
     * enough at gameplay distances and needs no per-bone solve.
     */
    float s = (float)(scale_pct > 0 ? scale_pct : 100) / 100.0f;
    RR_V3 right = { cam->right.x * 0.09f * s, cam->right.y * 0.09f * s, cam->right.z * 0.09f * s };
    RR_V3 up    = { cam->up.x * 0.11f * s,    cam->up.y * 0.11f * s,    cam->up.z * 0.11f * s };
    static const float gx[5] = { 0.0f, -1.0f, 1.0f, 0.0f, 0.0f };
    static const float gy[5] = { 0.0f, 0.0f, 0.0f, -1.0f, 1.0f };
    int found = 0;
    float best = 0.0f;
    for (int i = 0; i < 5; ++i) {
        RR_V3 pt = {
            base.x + right.x * gx[i] + up.x * gy[i],
            base.y + right.y * gx[i] + up.y * gy[i],
            base.z + right.z * gx[i] + up.z * gy[i]
        };
        if (clear && !clear(cam->pos, pt)) continue;
        float x, y;
        if (!game_w2s(cam, &pt, width, height, &x, &y)) continue;
        float dx = x - width * 0.5f, dy = y - height * 0.5f;
        float d = dx * dx + dy * dy;
        if (!found || d < best) { *out = pt; best = d; found = 1; }
    }
    /* Nothing visible: fall back to the plain bone so the aim still goes
     * somewhere instead of stalling.
     */
    if (!found && !clear) { *out = base; return 1; }
    return found;
}

int rr_aim_visible_point(const RR_PLAYER* p, int group, const RR_CAMERA* cam,
                         int width, int height, RR_V3* out, int (*clear)(RR_V3, RR_V3)) {
    if (!p || !out || (clear && !cam)) return 0;
    if (group < 0 || group >= RR_AIM_GROUP_COUNT) group = RR_AIM_HEAD;
    if (p->full_rig) return full_rig_point(p,group,cam,width,height,out,clear);
    if (group>=RR_AIM_FACE) return 0;
    if (group>=5) return limb_point(p,group,cam,width,height,out,clear);
    if (group != 4) {
        *out = group_point(p, group);
        return !clear || clear(cam->pos,*out);
    }
    int found = 0; float best = 0;
    for (int i = 0; i < 6; ++i) {
        RR_V3 point; float x, y;
        if (i<4) point=group_point(p,i);
        else if (!limb_point(p,i+1,cam,width,height,&point,clear)) continue;
        if (!game_w2s(cam, &point, width, height, &x, &y)) continue;
        float dx = x - width * 0.5f, dy = y - height * 0.5f;
        float d = dx*dx + dy*dy;
        if ((!found || d < best) && (i >= 4 || !clear || clear(cam->pos,point))) {
            *out = point; best = d; found = 1;
        }
    }
    return found;
}

int rr_aim_point(const RR_PLAYER* p, int group, const RR_CAMERA* cam,
                 int width, int height, RR_V3* out) {
    return rr_aim_visible_point(p,group,cam,width,height,out,0);
}

/* ---- lead prediction (WP-03) -------------------------------------------
 * A small per-target velocity table. The picker projects the point the target
 * occupies *now*; the shot lands later, so the caller adds vel * lead_s. The
 * table is updated once per snapshot for every visible player and vehicle.
 */
typedef struct {
    uint64_t addr;
    RR_V3    pos;
    unsigned long t;
    RR_V3    vel;
    int      have;
} LEAD_SLOT;

#define LEAD_SLOTS 96
static LEAD_SLOT g_lead[LEAD_SLOTS];

static LEAD_SLOT* lead_slot(uint64_t addr) {
    if (!addr) return NULL;
    for (int i = 0; i < LEAD_SLOTS; ++i) if (g_lead[i].have && g_lead[i].addr == addr) return &g_lead[i];
    for (int i = 0; i < LEAD_SLOTS; ++i) if (!g_lead[i].have) { g_lead[i].have = 1; g_lead[i].addr = addr; return &g_lead[i]; }
    /* Full table: reuse the slot with the oldest timestamp. */
    int oldest = 0;
    for (int i = 1; i < LEAD_SLOTS; ++i) if (g_lead[i].t < g_lead[oldest].t) oldest = i;
    memset(&g_lead[oldest], 0, sizeof g_lead[oldest]);
    g_lead[oldest].have = 1; g_lead[oldest].addr = addr;
    return &g_lead[oldest];
}

void rr_aim_lead_update(const RR_PLAYER* p, unsigned long now_ms) {
    if (!p || !p->addr || !p->valid) return;
    LEAD_SLOT* s = lead_slot(p->addr);
    if (!s) return;
    if (s->t && now_ms > s->t) {
        float dt = (float)(now_ms - s->t) / 1000.0f;
        if (dt > 0.001f && dt < 0.5f) {
            float vx = (p->pos.x - s->pos.x) / dt;
            float vy = (p->pos.y - s->pos.y) / dt;
            float vz = (p->pos.z - s->pos.z) / dt;
            /* Teleports are not velocity: clamp to 30 m/s. */
            float sp = sqrtf(vx*vx + vy*vy + vz*vz);
            if (sp > 30.0f) { float k = 30.0f / sp; vx *= k; vy *= k; vz *= k; }
            s->vel.x += (vx - s->vel.x) * 0.35f;
            s->vel.y += (vy - s->vel.y) * 0.35f;
            s->vel.z += (vz - s->vel.z) * 0.35f;
        }
    }
    s->pos = p->pos;
    s->t = now_ms ? now_ms : 1;
}

int rr_aim_lead_point(const RR_PLAYER* p, RR_V3 point, float lead_s, RR_V3* out) {
    if (!p || !out || !p->addr || lead_s <= 0.0f || lead_s > 1.0f) return 0;
    for (int i = 0; i < LEAD_SLOTS; ++i) {
        if (!g_lead[i].have || g_lead[i].addr != p->addr) continue;
        out->x = point.x + g_lead[i].vel.x * lead_s;
        out->y = point.y + g_lead[i].vel.y * lead_s;
        out->z = point.z + g_lead[i].vel.z * lead_s;
        return isfinite(out->x) && isfinite(out->y) && isfinite(out->z);
    }
    return 0;
}

void rr_aim_lead_reset(void) { memset(g_lead, 0, sizeof g_lead); }
