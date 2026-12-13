/* rr_render.h - renderer component boundaries.
 *
 * Phase 3 of the audit split: the renderer had grown into one 1300-line file
 * where projection, label placement, styling and per-feature drawing were
 * interleaved. This header names the pieces so each can be tested and changed
 * alone. Nothing here changes what is drawn - it makes the seams explicit.
 *
 * Coordinate system, stated once so it stops being re-invented:
 *   screen space: pixels, origin top-left, +x right, +y down
 *   world space:  right-handed, +y up
 *   projection:   game_w2s() returns screen pixels or 0 when behind the camera
 */
#ifndef RR_RENDER_H
#define RR_RENDER_H

#include "gpu.h"
#include "rr_game.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- projection -------------------------------------------------------- */

typedef struct {
    int   width, height;
    float fov_deg;
    float fov_rad;
    float focal;          /* height / (2 * tan(fov/2)), cached per frame     */
    float half_w, half_h;
    RR_V3 eye;
    RR_V3 right, up, fwd;
    int   valid;
} PROJECTION;

/* Precomputes the per-frame projection constants. The renderer rebuilt these
 * inside every draw call; a frame that draws 30 labels computed the same focal
 * length 30 times.
 */
void projection_init(PROJECTION* p, const RR_CAMERA* cam, int width, int height);

/* The single world-to-screen projection, shared with the reader. */
int rr_project(const RR_CAMERA* cam, const RR_V3* world, int w, int h,
               float* sx, float* sy);

/* Projects one point. Returns 1 when in front of the camera. */
int projection_point(const PROJECTION* p, RR_V3 world, float* sx, float* sy);

/* Projects `n` points into `xy` (2n floats); behind-camera points get -1e9. */
void projection_many(const PROJECTION* p, const RR_V3* world, int n, float* xy);

/* ---- coordinate helpers ------------------------------------------------ */

/* Screen-space rectangle of a projected bounding box, clipped to the surface. */
typedef struct { float left, top, right, bottom; int visible; } SCREEN_RECT;

void screen_rect_from_points(const float* xy, int n, int vw, int vh, SCREEN_RECT* out);

/* Distance in screen pixels between two points. */
float screen_dist(float ax, float ay, float bx, float by);

/* ---- label placement --------------------------------------------------- */

#define RR_LABEL_SLOTS 64
typedef struct { float x, y, w, h; } LABEL_RECT;

void labels_reset(void);
/* Places a label of size (w,h) near (cx,y), avoiding the labels already placed
 * this frame. Returns the top-left y; writes the chosen left into *out_x.
 */
float label_place(float cx, float y, float w, float h, float* out_x);

/* ---- styles ------------------------------------------------------------ */

/* Local vehicle: the car the local player is seated in. */
int rr_local_vehicle_id(const RR_PLAYER* arr, int n);
int rr_is_local_vehicle(const RR_PLAYER* arr, int n, const RR_PLAYER* p);

/* Palette accessors. Extracted from rr_draw.c unchanged: one owner for slot
 * colours, the rarity ramp and the world-kind ramp.
 */
RGBA style_slot(int index);
/* Readability lift for text drawn over a bright scene. */
RGBA style_contrast(RGBA c);
RGBA style_role(const char* role);
RGBA style_player(const RR_PLAYER* p);
RGBA style_loot(const RR_PLAYER* p);
RGBA style_world_kind(int kind);

/* ---- line width -------------------------------------------------------- */

/* The config stores 1..4; the renderer uses it as a multiplier on a 1 px base,
 * so a "1" is a hairline and a "4" is a heavy marker.
 */
float style_line_width(int line_w);

#ifdef __cplusplus
}
#endif

#endif /* RR_RENDER_H */
