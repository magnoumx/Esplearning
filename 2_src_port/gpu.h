/* gpu.h - Drawing interface for the ROB RUN overlay.
 *
 * Call gpu_init() once, then gpu_begin() and gpu_present() for each frame.
 * Direct2D draws screen-space shapes and text; the CPU-rasterized mesh is
 * uploaded separately and composited beneath them. Colors use straight alpha
 * at this interface and are converted as required by the backend.
 */
#ifndef WDE_GPU_H
#define WDE_GPU_H

#include <stdint.h>
#include <stddef.h>
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 0xAARRGGBB, straight (not premultiplied) - the backend premultiplies. */
typedef uint32_t RGBA;

#define RRGB(r,g,b)      (0xFF000000u | ((uint32_t)(r)<<16) | ((uint32_t)(g)<<8) | (uint32_t)(b))
#define RARGB(a,r,g,b)   (((uint32_t)(a)<<24) | ((uint32_t)(r)<<16) | ((uint32_t)(g)<<8) | (uint32_t)(b))
#define RCOLORREF(c)     (0xFF000000u | ((uint32_t)GetRValue(c)<<16) | ((uint32_t)GetGValue(c)<<8) | (uint32_t)GetBValue(c))
#define RA(c)            ((int)(((c)>>24)&0xFF))

/* Lifecycle. */
int  gpu_init(HWND hwnd, int w, int h);   /* 1 on success, 0 = caller falls back */
void gpu_shutdown(void);
int  gpu_ready(void);
void gpu_size(int w, int h);

/* Frame. */
void gpu_begin(void);        /* clear to transparent, bind D2D target */
int  gpu_present(void);      /* 1 when accepted, 0 when caller must retry */
int  gpu_frame_ready(void);  /* nonblocking compositor pacing */

/* State. */
/* Draw-command digest: a hash over every primitive issued, in order. Lets the
 * offline harness prove a renderer change altered no pixels. Off by default. */
void     gpu_text_cache_enable(int on);   /* measurement A/B, default 1 */
void     gpu_digest_reset(void);
void     gpu_digest_off(void);
uint64_t gpu_digest_value(void);
uint32_t gpu_digest_commands(void);
void     gpu_digest_tally(uint32_t* out, int n);
void     gpu_digest_dump(const char* path);
int      gpu_capture(const char* path);   /* PNG of the current back buffer */   /* command stream to a file, NULL stops */   /* per-kind counts, 12 slots */

void gpu_pen(RGBA c, float width);
void gpu_font(float px);     /* text size for the next r_text calls */
/* Size + DWrite weight. 0 = regular, 1 = semibold (the old default), 2 = bold. */
void gpu_font_ex(float px, int weight);
void gpu_set_text_outline(int ways);   /* halo directions: 2, 4 or 8 */
/* Device generation. A texture cache must drop its D2D bitmaps when this
 * changes; cached images belong to the device that decoded them. */
unsigned gpu_generation(void);

/* Primitives (screen space, pixels). */
void r_line(float x1, float y1, float x2, float y2);
void r_line_c(float x1, float y1, float x2, float y2, RGBA c, float w);
void r_rect(float x, float y, float w, float h, RGBA c, float stroke);
void r_fill(float x, float y, float w, float h, RGBA c);
void r_fill_round(float x, float y, float w, float h, float radius, RGBA c);
void r_round_rect(float x, float y, float w, float h, float radius, RGBA c, float stroke);
void r_ellipse(float cx, float cy, float rx, float ry, RGBA c, float stroke);
void r_fill_ellipse(float cx, float cy, float rx, float ry, RGBA c);
int  r_fill_triangles(const float* xy, int vertex_count, const unsigned short* indices, int triangle_count, RGBA color);

/* Bitmap icons: one decode per sprite, drawn as a quad. `r_image_load`
 * returns NULL when the file is missing or the surface is not up yet, and the
 * caller falls back to the vector glyph. */
void* r_image_load(const wchar_t* path);
/* Decode a PNG held in memory. `data` need not outlive the call. */
void* r_image_load_mem(const void* data, size_t len);
void  r_image_size(void* img, float* w, float* h);
void  r_image_draw(void* img, float x, float y, float w, float h, float alpha);
/* Tint is optional: 0 keeps the sprite's original colours. When set, the RGB
 * bytes multiply the sprite and `alpha` is the final opacity. */
void  r_image_draw_ex(void* img, float x, float y, float w, float h, float alpha,
                      RGBA tint, int filter);
void  r_image_release(void* img);
void gpu_mesh_flush(void);
void r_polyline(const float* xy, int n, RGBA c, float w);

/* Text is UTF-8. Coordinates identify the top-left of the line box unless
 * alignment changes the horizontal anchor. RT_OUTLINE adds a dark halo.
 */
#define RT_LEFT    0
#define RT_CENTER  1
#define RT_RIGHT   2
#define RT_OUTLINE 4
void r_text(float x, float y, const char* utf8, RGBA c, int flags);
void r_text_w(float x, float y, const wchar_t* s, int len, RGBA c, int flags);
float r_text_width(const char* utf8);
float r_text_height(void);

/* Character mesh layer.
 * The CPU rasterizer supplies pixels for the changed rectangle. The shader
 * expands the silhouette by outline_px pixels and draws it behind the fill.
 */
void gpu_chams_alloc(int w, int h);
void gpu_chams_upload(const uint32_t* px, int w, int h, int stride,
                      int x0, int y0, int x1, int y1);
void gpu_chams_draw(int outline_px, RGBA outline_col, float opacity);

#ifdef __cplusplus
}
#endif

#endif
