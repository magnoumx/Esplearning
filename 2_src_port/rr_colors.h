/* rr_colors.h - Professional ESP color scheme
 *
 * Phase 3 implementation:
 *   1. Pro gaming color palette
 *   2. Distance-based color transitions
 *   3. Health-based colors
 *   4. Team differentiation
 *   5. Visibility states (visible/hidden)
 *
 * Usage:
 *   RGBA box_color = rr_color_player(player, local_pos, is_visible);
 *   RGBA hp_color = rr_color_health(player.health, player.max_health);
 *   RGBA name_color = rr_color_name(is_teammate);
 */
#ifndef RR_COLORS_H
#define RR_COLORS_H

#include <stdint.h>
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Color format: 0xAARRGGBB (straight alpha) */
typedef uint32_t RGBA;

/* Helper macros */
#define RR_RGB(r,g,b)      (0xFF000000u | ((uint32_t)(r)<<16) | ((uint32_t)(g)<<8) | (uint32_t)(b))
#define RR_ARGB(a,r,g,b)   (((uint32_t)(a)<<24) | ((uint32_t)(r)<<16) | ((uint32_t)(g)<<8) | (uint32_t)(b))
#define RR_R(c) (((c)>>16)&0xFF)
#define RR_G(c) (((c)>>8)&0xFF)
#define RR_B(c) ((c)&0xFF)
#define RR_A(c) (((c)>>24)&0xFF)

/* ============================================================================
 * PRO GAMING COLOR PALETTE
 * ============================================================================
 * Clean, high-contrast colors that work in all lighting conditions.
 * Based on competitive FPS color standards.
 */

/* Primary colors - high visibility */
#define RR_COLOR_ENEMY_CLOSE    RR_RGB(255, 50, 50)    /* Bright red - danger */
#define RR_COLOR_ENEMY_MID      RR_RGB(255, 165, 0)    /* Orange - caution */
#define RR_COLOR_ENEMY_FAR      RR_RGB(255, 255, 50)   /* Yellow - info */
#define RR_COLOR_ENEMY_VISIBLE  RR_RGB(255, 50, 50)    /* Red - can see you */
#define RR_COLOR_ENEMY_HIDDEN   RR_RGB(255, 165, 0)    /* Orange - behind cover */

#define RR_COLOR_TEAMMATE       RR_RGB(50, 200, 50)    /* Green */
#define RR_COLOR_TEAMMATE_LOW   RR_RGB(255, 220, 50)   /* Yellow-gold when hurt */

#define RR_COLOR_SELF           RR_RGB(50, 150, 255)   /* Blue */

/* Health bar gradient */
#define RR_COLOR_HP_FULL        RR_RGB(50, 255, 50)    /* Bright green */
#define RR_COLOR_HP_HIGH        RR_RGB(150, 255, 50)   /* Yellow-green */
#define RR_COLOR_HP_MID         RR_RGB(255, 200, 50)   /* Gold */
#define RR_COLOR_HP_LOW         RR_RGB(255, 100, 50)   /* Orange */
#define RR_COLOR_HP_CRIT        RR_RGB(255, 50, 50)    /* Red */

/* UI elements */
#define RR_COLOR_BOX_OUTLINE    RR_RGB(0, 0, 0)        /* Black outline */
#define RR_COLOR_NAME_BG        RR_ARGB(180, 0, 0, 0)  /* Semi-transparent */
#define RR_COLOR_NAME_ENEMY     RR_RGB(255, 255, 255)  /* White */
#define RR_COLOR_NAME_TEAM      RR_RGB(50, 255, 50)    /* Green */
#define RR_COLOR_DISTANCE       RR_RGB(200, 200, 200)  /* Light gray */

/* Skeleton/bones */
#define RR_COLOR_BONE_ENEMY     RR_RGB(255, 255, 255)  /* White bones */
#define RR_COLOR_BONE_TEAM      RR_RGB(50, 200, 50)    /* Green bones */
#define RR_COLOR_HEAD           RR_RGB(255, 50, 50)    /* Red head dot */

/* Loot/items */
#define RR_COLOR_ITEM_COMMON    RR_RGB(180, 180, 180)  /* Gray */
#define RR_COLOR_ITEM_UNCOMMON  RR_RGB(50, 200, 50)    /* Green */
#define RR_COLOR_ITEM_RARE      RR_RGB(50, 150, 255)   /* Blue */
#define RR_COLOR_ITEM_EPIC      RR_RGB(180, 50, 255)   /* Purple */
#define RR_COLOR_ITEM_LEGENDARY RR_RGB(255, 165, 0)    /* Orange */

/* ============================================================================
 * COLOR CALCULATION FUNCTIONS
 * ============================================================================ */

/* Linear interpolate between two colors */
static __inline RGBA rr_color_lerp(RGBA c1, RGBA c2, float t) {
    if (t <= 0.0f) return c1;
    if (t >= 1.0f) return c2;
    
    int r = (int)(RR_R(c1) + (RR_R(c2) - RR_R(c1)) * t);
    int g = (int)(RR_G(c1) + (RR_G(c2) - RR_G(c1)) * t);
    int b = (int)(RR_B(c1) + (RR_B(c2) - RR_B(c1)) * t);
    int a = (int)(RR_A(c1) + (RR_A(c2) - RR_A(c1)) * t);
    
    return RR_ARGB(a, r, g, b);
}

/* Get color based on distance (meters) */
static __inline RGBA rr_color_by_distance(float distance) {
    /* Close: 0-20m = red, Mid: 20-50m = orange, Far: 50m+ = yellow */
    if (distance < 20.0f) {
        return RR_COLOR_ENEMY_CLOSE;
    } else if (distance < 50.0f) {
        float t = (distance - 20.0f) / 30.0f;
        return rr_color_lerp(RR_COLOR_ENEMY_CLOSE, RR_COLOR_ENEMY_MID, t);
    } else if (distance < 100.0f) {
        float t = (distance - 50.0f) / 50.0f;
        return rr_color_lerp(RR_COLOR_ENEMY_MID, RR_COLOR_ENEMY_FAR, t);
    } else {
        return RR_COLOR_ENEMY_FAR;
    }
}

/* Get health bar color based on HP percentage (0.0 - 1.0) */
static __inline RGBA rr_color_health(float hp_percent) {
    if (hp_percent > 0.75f) {
        return RR_COLOR_HP_FULL;
    } else if (hp_percent > 0.50f) {
        float t = (0.75f - hp_percent) / 0.25f;
        return rr_color_lerp(RR_COLOR_HP_FULL, RR_COLOR_HP_HIGH, t);
    } else if (hp_percent > 0.25f) {
        float t = (0.50f - hp_percent) / 0.25f;
        return rr_color_lerp(RR_COLOR_HP_HIGH, RR_COLOR_HP_LOW, t);
    } else {
        float t = (0.25f - hp_percent) / 0.25f;
        return rr_color_lerp(RR_COLOR_HP_LOW, RR_COLOR_HP_CRIT, t);
    }
}

/* Get player box color based on visibility and distance */
static __inline RGBA rr_color_player_box(int is_visible, float distance, int is_teammate) {
    if (is_teammate) {
        return RR_COLOR_TEAMMATE;
    }
    
    if (is_visible) {
        /* Visible enemy - use distance-based color */
        return rr_color_by_distance(distance);
    } else {
        /* Hidden enemy - orange tint */
        RGBA base = rr_color_by_distance(distance);
        /* Desaturate slightly for hidden */
        int r = RR_R(base);
        int g = RR_G(base);
        int b = RR_B(base);
        int avg = (r + g + b) / 3;
        r = (r + avg) / 2;
        g = (g + avg) / 2;
        b = (b + avg) / 2;
        return RR_ARGB(200, r, g, b);  /* Slightly transparent */
    }
}

/* Get name text color */
static __inline RGBA rr_color_name(int is_teammate) {
    return is_teammate ? RR_COLOR_NAME_TEAM : RR_COLOR_NAME_ENEMY;
}

/* Get bone/skeleton color */
static __inline RGBA rr_color_bone(int is_teammate, int is_head) {
    if (is_head) return RR_COLOR_HEAD;
    return is_teammate ? RR_COLOR_BONE_TEAM : RR_COLOR_BONE_ENEMY;
}

/* Get item rarity color */
static __inline RGBA rr_color_item_rarity(int rarity) {
    switch (rarity) {
        case 0: return RR_COLOR_ITEM_COMMON;
        case 1: return RR_COLOR_ITEM_UNCOMMON;
        case 2: return RR_COLOR_ITEM_RARE;
        case 3: return RR_COLOR_ITEM_EPIC;
        case 4: return RR_COLOR_ITEM_LEGENDARY;
        default: return RR_COLOR_ITEM_COMMON;
    }
}

/* Alpha fade based on distance (fade out far objects) */
static __inline RGBA rr_color_distance_fade(RGBA base, float distance, float max_dist) {
    if (distance >= max_dist) {
        return RR_ARGB(0, RR_R(base), RR_G(base), RR_B(base));
    }
    if (distance < max_dist * 0.7f) {
        return base;  /* Full opacity for close/mid range */
    }
    
    /* Fade from 70% to 100% of max distance */
    float t = (distance - max_dist * 0.7f) / (max_dist * 0.3f);
    int alpha = (int)(RR_A(base) * (1.0f - t));
    if (alpha < 20) alpha = 20;  /* Minimum visibility */
    
    return RR_ARGB(alpha, RR_R(base), RR_G(base), RR_B(base));
}

/* Pulsing effect for important markers (e.g., low HP enemies) */
static __inline RGBA rr_color_pulse(RGBA base, float time_sec, float speed) {
    float pulse = (sinf(time_sec * speed * 6.28318f) + 1.0f) * 0.5f;  /* 0-1 */
    int alpha = (int)(RR_A(base) * (0.5f + pulse * 0.5f));  /* 50-100% alpha */
    return RR_ARGB(alpha, RR_R(base), RR_G(base), RR_B(base));
}

/* Rainbow cycle for special effects (optional/debug) */
static __inline RGBA rr_color_rainbow(float time_sec, float speed) {
    float hue = fmodf(time_sec * speed, 1.0f) * 6.0f;
    int hi = (int)hue;
    float f = hue - hi;
    int v = 255;
    int p = 0;
    int q = (int)(255 * (1.0f - f));
    int t = (int)(255 * f);
    
    switch (hi % 6) {
        case 0: return RR_RGB(v, t, p);
        case 1: return RR_RGB(q, v, p);
        case 2: return RR_RGB(p, v, t);
        case 3: return RR_RGB(p, q, v);
        case 4: return RR_RGB(t, p, v);
        case 5: return RR_RGB(v, p, q);
    }
    return RR_RGB(255, 255, 255);
}

#ifdef __cplusplus
}
#endif
#endif /* RR_COLORS_H */
