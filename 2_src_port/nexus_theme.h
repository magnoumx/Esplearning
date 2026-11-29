/* nexus_theme.h - Nexus Overlay design system palette (synced with Nexus Overlay tokens.json).
 *
 * Greens are sampled from the Nexus logo (brightest facet #00B501, deepest shadow #002500);
 * silver neutrals come from the logo's slash highlights; dark obsidian surfaces carry a
 * subtle green tint so every overlay element reads as one coherent system.
 */
#pragma once

/* Ink / dark surface ramp */
#define NX_BG      0x050906u /* page / ink-950 */
#define NX_SURFACE 0x0C150Eu /* sheet / panel surface */
#define NX_RAISED  0x162319u /* ink-700 raised surface */
#define NX_LINE    0x213226u /* ink-600 hairline border */
#define NX_WELL    0x08100Au /* ink-900 recessed well */

/* Brand green ramp */
#define NX_ACCENT      0x00B501u /* green-500 primary fill */
#define NX_ACCENT_HOV  0x1FCC2Cu /* green-400 hover fill */
#define NX_ACCENT_HI   0x5CE86Au /* green-300 accent text */
#define NX_ACCENT_DEEP 0x006300u /* green-700 deep accent */
#define NX_INK         0x021503u /* on-accent text */

/* Text ramp */
#define NX_TEXT      0xEEF5EFu /* primary text */
#define NX_TEXT_DIM  0xA9B8ACu /* secondary text */
#define NX_TEXT_MUTE 0x7F9084u /* muted / tertiary text */

/* Signal hues */
#define NX_DANGER 0xFF5A52u /* signal danger */
#define NX_WARN   0xFFB224u /* signal warn */
#define NX_INFO   0x5CE86Au /* status / info */

/* rgb helper on the 0xRRGGBB literals above */
#define NX_RGB(rgb) RRGB(((rgb) >> 16) & 0xFF, ((rgb) >> 8) & 0xFF, (rgb) & 0xFF)
#define NX_RGBA(a, rgb) RARGB((a), ((rgb) >> 16) & 0xFF, ((rgb) >> 8) & 0xFF, (rgb) & 0xFF)
