/* rr_world_card.h - one composition for vehicles, loot, weapons and props.
 *
 * The card owns spacing, typography, the optional rounded plate and the
 * accent rule. Feature modules only supply the sprite, title and value; that
 * keeps vehicles, loot and weapons on the same visual language instead of
 * three backplate implementations.
 */
#ifndef RR_WORLD_CARD_H
#define RR_WORLD_CARD_H

#include "gpu.h"
#include "rr_icons.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* Sprite. image may be NULL; vector_kind is then drawn in the same cell. */
    const void* image;
    float image_w, image_h;       /* native size */
    float image_height;           /* desired draw height */
    float image_opacity;          /* 0..1 */
    RGBA  image_tint;             /* 0 = original colours */
    int   image_filter;           /* 0 linear, 1 cubic */
    ICON_KIND vector_kind;
    RGBA  vector_color;

    const char* title;
    const char* value;
    RGBA title_color;
    RGBA value_color;
    RGBA accent_color;
    RGBA card_color;

    int title_size, title_weight;
    int value_size, value_weight;
    int card_mode;                /* 0 off, 1 tight text plate, 2 full plate */
    int card_alpha;               /* 0..100 */
    int card_radius;
    int card_pad;
    int gap;
    int accent_mode;              /* 0 off, 1 fixed rule, 2 distance meter */
    int accent_thickness;
    int accent_alpha;             /* 0..100 */
    float accent_fill;            /* 0..1, used by meter mode */
    int text_shadow;              /* 0 none, 1 soft 1 px, 2 outline */
} WORLD_CARD;

/* Draws the card centred at (cx, cy). Returns the outer rect so callers can
 * feed it to label_place() if they need collision handling. */
void world_card_draw(const WORLD_CARD* card, float cx, float cy,
                     float* out_x, float* out_y, float* out_w, float* out_h);

/* Measures the outer rect without drawing, for label_place(). */
void world_card_measure(const WORLD_CARD* card, float* out_w, float* out_h);

/* Fills the shared fields from the active BR_Config. Feature modules still
 * choose the sprite, title and value. */
struct BR_Config;
void world_card_from_config(WORLD_CARD* card, const struct BR_Config* cfg,
                            int text_size, int text_weight,
                            int title_size, int title_weight);

#ifdef __cplusplus
}
#endif

#endif /* RR_WORLD_CARD_H */
