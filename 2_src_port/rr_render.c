/* rr_render.c - projection, geometry, label placement and styles.
 *
 * Extracted from rr_draw.c without changing behaviour. Each function here has a
 * contract that does not depend on a game, so the offline harness tests the same
 * code the overlay runs.
 */
#include <math.h>
#include <string.h>
#include "rr_render.h"
#include "menu_bridge.h"

/* ---- projection -------------------------------------------------------- */

void projection_init(PROJECTION* p, const RR_CAMERA* cam, int width, int height) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->width = width;
    p->height = height;
    if (!cam || !cam->valid || width < 1 || height < 1) return;

    float fov = cam->fov;
    if (!(fov > 5.0f && fov < 175.0f)) fov = 70.0f;
    p->fov_deg = fov;
    p->fov_rad = fov * 3.14159265f / 180.0f;
    p->focal = (float)height * 0.5f / tanf(p->fov_rad * 0.5f);
    p->half_w = (float)width * 0.5f;
    p->half_h = (float)height * 0.5f;
    p->eye = cam->pos;
    p->right = cam->right;
    p->up = cam->up;
    p->fwd = cam->fwd;
    p->valid = 1;
}

int projection_point(const PROJECTION* p, RR_V3 world, float* sx, float* sy) {
    /* One projection, not two: the cached-constants path rebuilds the camera and
     * calls the shipped function, so a change to rr_project cannot leave this
     * wrapper measuring the old maths.
     */
    if (!p || !p->valid) return 0;
    RR_CAMERA c;
    memset(&c, 0, sizeof c);
    c.valid = 1;
    c.pos = p->eye; c.right = p->right; c.up = p->up; c.fwd = p->fwd;
    c.fov = p->fov_deg;
    return rr_project(&c, &world, p->width, p->height, sx, sy);
}

void projection_many(const PROJECTION* p, const RR_V3* world, int n, float* xy) {
    if (!p || !world || !xy) return;
    for (int i = 0; i < n; ++i) {
        float x = 0.0f, y = 0.0f;
        if (projection_point(p, world[i], &x, &y)) { xy[2 * i] = x; xy[2 * i + 1] = y; }
        else { xy[2 * i] = -1e9f; xy[2 * i + 1] = -1e9f; }
    }
}

/* The one world-to-screen projection. It used to exist twice - once here and
 * once in the offline harness - with a different arithmetic order and no cull,
 * so the harness measured an image the overlay never drew. Both binaries call
 * this now; the harness's digest therefore describes the shipped pixels.
 */
int rr_project(const RR_CAMERA* cam, const RR_V3* world, int w, int h,
               float* sx, float* sy) {
    if (!cam || !cam->valid || !world) return 0;

    float fx = cam->fwd.x, fy = cam->fwd.y, fz = cam->fwd.z;
    float fl = sqrtf(fx * fx + fy * fy + fz * fz);
    if (fl < 1e-6f) return 0;
    fx /= fl; fy /= fl; fz /= fl;

    /* Prefer the camera's own basis (+0x48 right, +0x54 up): deriving it from
     * world up ignores camera roll and skews markers when the view tilts. */
    float rx = cam->right.x, ry = cam->right.y, rz = cam->right.z;
    float rl = sqrtf(rx * rx + ry * ry + rz * rz);
    float vx = cam->up.x, vy = cam->up.y, vz = cam->up.z;
    float vl = sqrtf(vx * vx + vy * vy + vz * vz);
    if (rl < 0.5f || rl > 1.5f || vl < 0.5f || vl > 1.5f) {
        const float ux = 0.0f, uy = 1.0f, uz = 0.0f;
        rx = uy * fz - uz * fy;
        ry = uz * fx - ux * fz;
        rz = ux * fy - uy * fx;
        rl = sqrtf(rx * rx + ry * ry + rz * rz);
        if (rl < 1e-4f) { rx = 1.0f; ry = 0.0f; rz = 0.0f; rl = 1.0f; }
        vx = fy * rz - fz * ry;
        vy = fz * rx - fx * rz;
        vz = fx * ry - fy * rx;
        vl = sqrtf(vx * vx + vy * vy + vz * vz);
        if (vl < 1e-4f) vl = 1.0f;
    }
    rx /= rl; ry /= rl; rz /= rl;
    vx /= vl; vy /= vl; vz /= vl;

    float dx = world->x - cam->pos.x;
    float dy = world->y - cam->pos.y;
    float dz = world->z - cam->pos.z;
    float cx = dx * rx + dy * ry + dz * rz;
    float cy = dx * vx + dy * vy + dz * vz;
    float cz = dx * fx + dy * fy + dz * fz;

    if (cz <= 0.05f) return 0;

    float aspect = (h > 0) ? (float)w / (float)h : 1.7778f;
    float tan_half = tanf(cam->fov * 3.14159265f / 360.0f);
    float ndc_x = (cx / cz) / (tan_half * aspect);
    float ndc_y = (cy / cz) / tan_half;

    if (sx) *sx = (ndc_x * 0.5f + 0.5f) * (float)w;
    if (sy) *sy = (0.5f - ndc_y * 0.5f) * (float)h;
    return (ndc_x > -1.2f && ndc_x < 1.2f && ndc_y > -1.2f && ndc_y < 1.2f) ? 1 : 0;
}

/* ---- geometry ---------------------------------------------------------- */

void screen_rect_from_points(const float* xy, int n, int vw, int vh, SCREEN_RECT* out) {
    if (!out) return;
    out->left = out->top = 1e9f;
    out->right = out->bottom = -1e9f;
    out->visible = 0;
    if (!xy || n <= 0) return;
    for (int i = 0; i < n; ++i) {
        float x = xy[2 * i], y = xy[2 * i + 1];
        if (!isfinite(x) || !isfinite(y) || x < -1e8f) continue;
        if (x < out->left) out->left = x;
        if (y < out->top) out->top = y;
        if (x > out->right) out->right = x;
        if (y > out->bottom) out->bottom = y;
        out->visible = 1;
    }
    if (!out->visible) return;
    out->visible = out->right >= 0 && out->bottom >= 0 &&
                   out->left < (float)vw && out->top < (float)vh;
}

float screen_dist(float ax, float ay, float bx, float by) {
    float dx = ax - bx, dy = ay - by;
    return sqrtf(dx * dx + dy * dy);
}

/* ---- label placement --------------------------------------------------- */

static LABEL_RECT g_labels[RR_LABEL_SLOTS];
static int g_label_n;

void labels_reset(void) { g_label_n = 0; }

float label_place(float cx, float y, float w, float h, float* out_x) {
    /* Try straight up, then alternate left/right so a cluster at one depth fans
     * out instead of climbing a single column off the screen.
     */
    static const float shift[] = { 0.0f, -0.55f, 0.55f, -1.0f, 1.0f, -1.55f, 1.55f };
    for (int guard = 0; guard < 28; ++guard) {
        int hit = 0;
        float x = cx + shift[guard % 7] * w;
        float yy = y - (guard / 7) * (h + 2.0f);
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

/* ---- styles ------------------------------------------------------------ */

/* Extracted verbatim from rr_draw.c so the palette has exactly one owner.
 * Nothing here invents a second convention: the slot colours, the rarity ramp
 * and the world-kind ramp are the shipped ones.
 */
#include "nexus_theme.h"

/* Any label colour that is too dark to read on ground/sky gets lifted to a
 * light tone. A saved profile can set a slot to near-black; text drawn in it
 * was invisible against roads, asphalt and shadow, which read as "ESP is not
 * drawing" even though the label was there. Shapes keep their exact colour;
 * only text goes through this. */
RGBA style_contrast(RGBA c) {
    unsigned r = (c >> 16) & 255u, g = (c >> 8) & 255u, b = c & 255u;
    unsigned lum = (r * 30u + g * 59u + b * 11u) / 100u;
    if (lum >= 120u) return c;
    unsigned k = 210u - lum;
    r = r + k > 255u ? 255u : r + k;
    g = g + k > 255u ? 255u : g + k;
    b = b + k > 255u ? 255u : b + k;
    return RARGB(255u, r, g, b);
}

RGBA style_slot(int i) {
    BR_Config* b = br_get();
    if (!b || i < 0 || i >= BR_COLOR_COUNT) return NX_RGB(NX_TEXT);
    const unsigned char* c = b->color[i].rgb;
    return RARGB(255, c[0], c[1], c[2]);
}

/* Everything on screen is drawn from the Nexus ramp: one green signal for a
 * neutral contact, red for a hostile role, blue for police, mute for the rest.
 * Slot colours still win where the user picked one explicitly.
 */
/* Role strings from the game are upper-case ("CIVILIAN", "POLICE",
 * "ROBBER"). The old strstr checks were case-sensitive, so every role fell
 * through, style_player() returned 0, and boxes/skeletons were drawn with a
 * zero alpha colour (invisible/black) while the colour pickers looked broken. */
static int role_has(const char* role, const char* fragment) {
    if (!role || !fragment) return 0;
    size_t n = strlen(fragment);
    for (const char* p = role; *p; ++p)
        if (_strnicmp(p, fragment, n) == 0) return 1;
    return 0;
}

RGBA style_role(const char* role) {
    if (!role) return 0;
    if (role_has(role, "cop") || role_has(role, "police")) return RRGB(80, 150, 255);
    if (role_has(role, "robber")) return RRGB(255, 85, 85);
    if (role_has(role, "hubber") || role_has(role, "civilian")) return RRGB(110, 225, 175);
    if (role_has(role, "citizen")) return RRGB(110, 225, 175);
    return 0;
}

RGBA style_player(const RR_PLAYER* p) {
    if (!p) return 0;
    if (p->relationships & RR_REL_CLAN) return style_slot(4);
    if (p->relationships & RR_REL_POLICE) return style_slot(2);
    if (p->dead) return style_slot(5);
    if (p->local) return style_slot(4);
    {
        RGBA c = style_role(p->role);
        return c ? c : style_slot(0);
    }
}

RGBA style_loot(const RR_PLAYER* p) {
    if (!p) return 0;
    switch (p->loot_rarity) {
        case 6: return style_slot(11);                  /* exotic    */
        case 5: return style_slot(11);                  /* legendary */
        case 4: return RRGB(255, 170, 60);              /* epic      */
        case 3: return RRGB(180, 120, 255);             /* rare      */
        case 2: return RRGB(90, 190, 255);              /* uncommon  */
        default: return style_slot(12);                 /* common    */
    }
}

/* Category colour for the classified world props (kind 20+), so a container is
 * not the same grey as a door.
 */
RGBA style_world_kind(int kind) {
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
        default: return style_slot(12);
    }
}

float style_line_width(int line_w) {
    if (line_w < 1) line_w = 1;
    if (line_w > 4) line_w = 4;
    return (float)line_w;
}

/* ---- local vehicle (WP-07) ---------------------------------------------
 * One answer for "is this the car I am sitting in", used by boxes, chams,
 * radar and the aim filters, so hiding it cannot drift between layers.
 */
int rr_local_vehicle_id(const RR_PLAYER* arr, int n) {
    for (int i = 0; i < n; ++i)
        if (arr[i].local && arr[i].inveh) return arr[i].vehicle_id;
    return -1;
}

int rr_is_local_vehicle(const RR_PLAYER* arr, int n, const RR_PLAYER* p) {
    if (!p || !p->is_vehicle) return 0;
    int id = rr_local_vehicle_id(arr, n);
    return id >= 0 && p->id == id;
}
