#include <string.h>
static char nx_buf[64];
static const char* nx_j(const char* a,const char* b){nx_buf[0]=0;strcat_s(nx_buf,sizeof nx_buf,a);strcat_s(nx_buf,sizeof nx_buf,b);return nx_buf;}
#include "gpu.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <vector>

#include <d3d11.h>
#include <dxgi1_3.h>
#include <d2d1_1.h>
#include <d2d1effects.h>
#include <wincodec.h>
#include <d2d1helper.h>
#include <dwrite_3.h>
#include <dcomp.h>
#include <d3dcompiler.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "d3dcompiler.lib")

/* State. */

static HWND                     g_hwnd;
static int                      g_w, g_h, g_ready;

static ID3D11Device*            g_dev;
static ID3D11DeviceContext*     g_ctx;
static IDXGISwapChain1*         g_swap;
static HANDLE                  g_frame_event;
static UINT                    g_swap_flags;
static volatile LONG           g_frame_granted;
static IDCompositionDevice*     g_dcomp;
static IDCompositionTarget*     g_dtarget;
static IDCompositionVisual*     g_dvisual;

static ID2D1Factory1*           g_d2df;
static ID2D1Device*             g_d2ddev;
static ID2D1DeviceContext*      g_d2dc;
static ID2D1Bitmap1*            g_target;

static IDWriteFactory5*         g_dwf;
static IDWriteFontCollection1*  g_fontcoll;
static IDWriteTextFormat*       g_fmt;          /* rebuilt when the size changes */
static float                    g_fmt_px = 13.0f;
static int                      g_fmt_weight = 1;
static IWICImagingFactory*      g_wic;
static ID2D1Effect*             g_tint_effect;
static int                      g_tint_tried;
static unsigned                 g_generation = 1;

static ID2D1SolidColorBrush*    g_brush;
static RGBA                     g_brush_col;
static int                      g_brush_valid;

static RGBA                     g_pen_col = 0xFFFFFFFFu;
static float                    g_pen_w   = 1.0f;
static int                      g_batch;        /* inside BeginDraw */

/* chams layer */
static ID3D11Texture2D*         g_chtex;
static ID3D11ShaderResourceView* g_chsrv;
static ID3D11SamplerState*      g_chsmp;
static ID3D11VertexShader*      g_vs;
static ID3D11PixelShader*       g_ps;
static ID3D11Buffer*            g_cb;
static ID3D11BlendState*        g_blend;
static ID3D11RasterizerState*   g_rast;
static ID3D11DepthStencilState* g_nodepth;
static int                      g_chw, g_chh;
static int                      g_ch_ok;
struct CHAM_VERTEX { float x,y,r,g,b,a; };
static std::vector<CHAM_VERTEX> g_mesh_vertices;
static ID3D11VertexShader* g_mesh_vs;
static ID3D11PixelShader* g_mesh_ps;
static ID3D11InputLayout* g_mesh_layout;
static ID3D11Buffer* g_mesh_buffer;
static unsigned g_mesh_buffer_bytes;

typedef struct { float texel[2]; float radius; float opacity; float col[4]; } CH_PARAMS;

/* Shaders. */

static const char* VS_SRC =
"struct VSOut { float4 pos : SV_POSITION; float2 uv : UV; };\n"
"VSOut main(uint id : SV_VertexID) {\n"
"    VSOut o;\n"
"    float2 p = float2((id == 2) ? 3.0 : -1.0, (id == 1) ? 3.0 : -1.0);\n"
"    o.pos = float4(p, 0.0, 1.0);\n"
"    o.uv  = float2((p.x + 1.0) * 0.5, 1.0 - (p.y + 1.0) * 0.5);\n"
"    return o;\n"
"}\n";

/* Draw the fill over an outline expanded by radius pixels. Twelve sample
 * directions approximate the border for small outline widths.
 */
static const char* PS_SRC =
"Texture2D tex : register(t0);\n"
"sampler smp : register(s0);\n"
"cbuffer P : register(b0) { float2 texel; float radius; float opacity; float4 col; };\n"
"float4 main(float4 pos : SV_POSITION, float2 uv : UV) : SV_TARGET {\n"
"    float4 s = tex.Sample(smp, uv);\n"
"    if (s.a > 0.004) return float4(s.rgb, s.a * opacity);\n"
"    if (radius <= 0.0) return float4(0,0,0,0);\n"
"    float m = 0.0;\n"
"    float2 d = float2(texel.x * radius, texel.y * radius);\n"
"    [unroll] for (int i = 0; i < 12; i++) {\n"
"        float a = (float)i * 0.5235988;\n"
"        float2 o = float2(cos(a), sin(a)) * d;\n"
"        m = max(m, tex.Sample(smp, uv + o).a);\n"
"        m = max(m, tex.Sample(smp, uv + o * 0.5).a);\n"
"    }\n"
"    if (m > 0.004) return float4(col.rgb * col.a, col.a);\n"
"    return float4(0,0,0,0);\n"
"}\n";

/* Helpers. */

static void release_target(void) {
    if (g_target) { g_target->Release(); g_target = NULL; }
}

static void ensure_batch(void) {
    if (g_batch || !g_d2dc) return;
    g_d2dc->BeginDraw();
    g_d2dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    g_d2dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    g_d2dc->SetTransform(D2D1::Matrix3x2F::Identity());
    g_batch = 1;
}

/* Palette cache.
 *
 * One cached brush meant every halo/label colour alternation recreated a brush
 * (CreateSolidColorBrush is a COM call). A frame with fifteen labels did
 * hundreds of them. A small set of slots keyed by colour removes that traffic
 * without changing a single pixel.
 */
#define BRUSH_SLOTS 32
static struct { RGBA col; ID2D1SolidColorBrush* brush; } g_pal[BRUSH_SLOTS];
static int g_pal_next;

static void palette_release(void) {
    for (int i = 0; i < BRUSH_SLOTS; ++i) {
        if (g_pal[i].brush) { g_pal[i].brush->Release(); g_pal[i].brush = NULL; }
        g_pal[i].col = 0;
    }
    g_pal_next = 0;
    g_brush = NULL;
    g_brush_valid = 0;
}

static ID2D1SolidColorBrush* brush_for(RGBA c) {
    for (int i = 0; i < BRUSH_SLOTS; ++i)
        if (g_pal[i].brush && g_pal[i].col == c) { g_brush = g_pal[i].brush; return g_pal[i].brush; }

    int slot = g_pal_next;
    g_pal_next = (g_pal_next + 1) % BRUSH_SLOTS;
    if (g_pal[slot].brush) { g_pal[slot].brush->Release(); g_pal[slot].brush = NULL; }

    float r = ((c >> 16) & 0xFF) / 255.0f;
    float g = ((c >> 8) & 0xFF) / 255.0f;
    float b = (c & 0xFF) / 255.0f;
    float a = ((c >> 24) & 0xFF) / 255.0f;
    if (FAILED(g_d2dc->CreateSolidColorBrush(D2D1::ColorF(r, g, b, a), &g_pal[slot].brush))) {
        g_pal[slot].brush = NULL;
        return NULL;
    }
    g_pal[slot].col = c;
    g_brush = g_pal[slot].brush;
    g_brush_valid = 1;
    return g_pal[slot].brush;
}

/* Text. */

static void font_from_file(void) {
    char exe[MAX_PATH] = {0}, path[MAX_PATH * 2];
    GetModuleFileNameA(NULL, exe, sizeof(exe) - 1);
    char* slash = strrchr(exe, '\\');
    if (slash) *(slash + 1) = 0;
    snprintf(path, sizeof(path), "%sTTNormsTrlCnd-Medium.otf", exe);

    wchar_t wpath[MAX_PATH * 2];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, MAX_PATH * 2);
    if (GetFileAttributesW(wpath) == INVALID_FILE_ATTRIBUTES) return;

    IDWriteFontFile* file = NULL;
    if (FAILED(g_dwf->CreateFontFileReference(wpath, NULL, &file))) return;

    IDWriteFontSetBuilder1* b = NULL;
    IDWriteFontSet* set = NULL;
    if (SUCCEEDED(g_dwf->CreateFontSetBuilder(&b)) && b) {
        if (SUCCEEDED(b->AddFontFile(file)) && SUCCEEDED(b->CreateFontSet(&set)) && set)
            g_dwf->CreateFontCollectionFromFontSet(set, &g_fontcoll);
    }
    if (set) set->Release();
    if (b) b->Release();
    file->Release();
}

static DWRITE_FONT_WEIGHT weight_of(int weight) {
    if (weight >= 2) return DWRITE_FONT_WEIGHT_BOLD;
    if (weight >= 1) return DWRITE_FONT_WEIGHT_SEMI_BOLD;
    return DWRITE_FONT_WEIGHT_NORMAL;
}

static int make_format(float px, int weight) {
    if (g_fmt) { g_fmt->Release(); g_fmt = NULL; }
    /* A condensed grotesque reads cleanly at 10-12 px over bright scenery. The
     * bundled face is tried first, then system families from most to least
     * suitable; the last one always exists on Windows.
     */
    static const wchar_t* const families[] = {
        L"TT Norms Std Trl Cnd", L"Bahnschrift", L"Segoe UI Variable Text",
        L"Segoe UI Semibold", L"Segoe UI"
    };
    HRESULT hr = E_FAIL;
    for (size_t i = 0; i < sizeof(families) / sizeof(families[0]); ++i) {
        IDWriteFontCollection* coll = (i == 0 && g_fontcoll) ? g_fontcoll : NULL;
        hr = g_dwf->CreateTextFormat(families[i], coll, weight_of(weight),
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     px, L"en-us", &g_fmt);
        if (SUCCEEDED(hr) && g_fmt) break;
        g_fmt = NULL;
    }
    if (FAILED(hr) || !g_fmt) return 0;
    g_fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    /* No letter tracking here: it lives on the layout, and the format API does
     * not expose it. The condensed family already reads tight. */
    g_fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    g_fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    g_fmt_px = px;
    g_fmt_weight = weight;
    return 1;
}

/* ---- draw-command digest ------------------------------------------------
 * A hash over every primitive the renderer issues, in order. Used by the
 * offline harness to prove a refactor changed no pixels: if the command stream
 * is identical, the image is identical. Off by default, so the shipping overlay
 * pays one predictable branch per primitive and nothing else.
 */
static uint64_t g_digest = 1469598103934665603ULL;
static uint32_t g_digest_cmds = 0;
static int      g_digest_on = 0;
static int      g_outline_ways = 8;   /* halo directions: 2, 4 or 8 */
static ID3D11Texture2D* g_back = NULL;   /* current frame back buffer */
static FILE*    g_dump = NULL;
static uint32_t g_digest_kinds[12];

void gpu_digest_reset(void) {
    g_digest = 1469598103934665603ULL;
    g_digest_cmds = 0;
    memset(g_digest_kinds, 0, sizeof g_digest_kinds);
    g_digest_on = 1;
}
void gpu_digest_off(void) { g_digest_on = 0; }
void gpu_digest_dump(const char* path) {
    if (g_dump) { fclose(g_dump); g_dump = NULL; }
    if (path) g_dump = fopen(path, "w");
}
static void dg_out(const char* kind, float a, float b, float c, float d, uint32_t col) {
    if (!g_dump) return;
    fprintf(g_dump, "%s %.3f %.3f %.3f %.3f %08x\n", kind, a, b, c, d, col);
}
uint64_t gpu_digest_value(void) { return g_digest; }
uint32_t gpu_digest_commands(void) { return g_digest_cmds; }
void gpu_digest_tally(uint32_t* out, int n) {
    if (!out) return;
    for (int i = 0; i < n && i < 12; ++i) out[i] = g_digest_kinds[i];
}

static inline void dg_u32(uint32_t v) {
    g_digest ^= v;
    g_digest *= 1099511628211ULL;
}

static void dg_begin(uint32_t kind) {
    if (!g_digest_on) return;
    ++g_digest_cmds;
    if (kind < 12) ++g_digest_kinds[kind];
    dg_u32(kind);
}

static void dg_f(float v) {
    uint32_t bits;
    memcpy(&bits, &v, 4);
    dg_u32(bits);
}

static void dg_f4(float a, float b, float c, float d) {
    if (!g_digest_on) return;
    dg_f(a); dg_f(b); dg_f(c); dg_f(d);
}

static void dg_text(const wchar_t* s, int n) {
    if (!g_digest_on) return;
    dg_u32((uint32_t)n);
    for (int i = 0; i < n; ++i) dg_u32((uint32_t)s[i]);
}

void gpu_font_ex(float px, int weight) {
    dg_begin(8); dg_f(px); dg_f((float)weight); dg_out("font", px, (float)weight, 0, 0, 0);
    if (px < 6.0f) px = 6.0f;
    if (px > 96.0f) px = 96.0f;
    if (weight < 0) weight = 0;
    if (weight > 2) weight = 2;
    if (g_fmt && fabsf(px - g_fmt_px) < 0.5f && g_fmt_weight == weight) return;
    make_format(px, weight);
}

void gpu_font(float px) {
    dg_begin(8); dg_f(px); dg_out("font", px, 0, 0, 0, 0);
    if (px < 6.0f) px = 6.0f;
    if (px > 96.0f) px = 96.0f;
    if (g_fmt && fabsf(px - g_fmt_px) < 0.5f && g_fmt_weight == 1) return;
    make_format(px, 1);
}

/* One switch for both text caches: they are measured as a unit. */
static int g_text_cache_on = 1;
void gpu_text_cache_enable(int on) { g_text_cache_on = on ? 1 : 0; }

/* Layout cache: measuring and then drawing the same string used to build two
 * IDWriteTextLayout objects. One layout per (font, string) per frame serves
 * both, which is where the label cost actually lives.
 */
struct TEXT_LAY { float px; int n; wchar_t key[40]; IDWriteTextLayout* lay; };
static TEXT_LAY g_lay[128];
static int      g_lay_n = 0;

static void layout_cache_reset(void) {
    for (int i = 0; i < g_lay_n; ++i) if (g_lay[i].lay) g_lay[i].lay->Release();
    g_lay_n = 0;
}

static IDWriteTextLayout* layout_for(const wchar_t* s, int n) {
    if (!g_dwf || !g_fmt || n <= 0) return NULL;
    if (g_text_cache_on) {
        for (int i = 0; i < g_lay_n; ++i) {
            if (g_lay[i].px == g_fmt_px && g_lay[i].n == n &&
                memcmp(g_lay[i].key, s, (size_t)n * sizeof(wchar_t)) == 0) {
                g_lay[i].lay->AddRef();
                return g_lay[i].lay;
            }
        }
    }
    IDWriteTextLayout* lay = NULL;
    if (FAILED(g_dwf->CreateTextLayout(s, (UINT32)n, g_fmt, 4096.0f, 4096.0f, &lay)) || !lay)
        return NULL;
    if (g_text_cache_on && g_lay_n < (int)(sizeof g_lay / sizeof g_lay[0]) && n < 40) {
        TEXT_LAY* e = &g_lay[g_lay_n++];
        e->px = g_fmt_px;
        e->n = n;
        memcpy(e->key, s, (size_t)n * sizeof(wchar_t));
        e->lay = lay;
        lay->AddRef();          /* the cache owns one reference */
    }
    return lay;
}

static void text_run(float x, float y, const wchar_t* s, int n, RGBA c, int flags) {
    if (!g_d2dc || !g_fmt || n <= 0) return;
    ensure_batch();

    float w = 0.0f;
    IDWriteTextLayout* lay = layout_for(s, n);
    if (lay) {
        DWRITE_TEXT_METRICS m;
        if (SUCCEEDED(lay->GetMetrics(&m))) w = m.width;
    }
    float dx = 0.0f;
    if (flags & RT_CENTER) dx = -w * 0.5f;
    else if (flags & RT_RIGHT) dx = -w;

    D2D1_RECT_F rc = D2D1::RectF(x + dx, y, x + dx + 4096.0f, y + g_fmt_px * 3.0f);
    if (flags & RT_OUTLINE) {
        /* Four halo passes are the expensive half of every label. Two diagonal
         * offsets read the same at ESP sizes for half the draw calls; the halo
         * is still 1 px in each direction because the offsets are diagonal.
         */
        RGBA halo = 0xC0000000u;
        ID2D1SolidColorBrush* hb = brush_for(halo);
        if (hb) {
            /* Halo directions: 8 gives a full ring, 4 a cross, 2 diagonals.
             * The count is a settings switch because the halo is the expensive
             * half of every label (see Phase 7 measurements).
             */
            static const float dirs8[8][2] = {
                { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 },
                { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 }
            };
            static const float dirs4[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
            static const float dirs2[2][2] = { { -1, -1 }, { 1, 1 } };
            const float (*dirs)[2] = g_outline_ways >= 8 ? dirs8 :
                                     g_outline_ways >= 4 ? dirs4 : dirs2;
            int n = g_outline_ways >= 8 ? 8 : g_outline_ways >= 4 ? 4 : 2;
            for (int i = 0; i < n; i++) {
                g_d2dc->DrawTextLayout(D2D1::Point2F(rc.left + dirs[i][0], rc.top + dirs[i][1]),
                                       lay, hb, D2D1_DRAW_TEXT_OPTIONS_NONE);
            }
        }
    }
    ID2D1SolidColorBrush* fb = brush_for(c);
    if (fb) g_d2dc->DrawTextLayout(D2D1_POINT_2F{rc.left, rc.top}, lay, fb,
                                   D2D1_DRAW_TEXT_OPTIONS_NONE);
    if (lay) lay->Release();
}

void r_text_w(float x, float y, const wchar_t* s, int len, RGBA c, int flags) {
    dg_begin(9); dg_f4(x, y, (float)len, 0.0f); dg_u32(c); dg_u32((uint32_t)flags);
    dg_text(s, len);
    text_run(x, y, s, len, c, flags);
}

void r_text(float x, float y, const char* utf8, RGBA c, int flags) {
    if (!utf8 || !*utf8) return;
    wchar_t buf[512];
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, buf, 512);
    if (n <= 0) return;
    dg_begin(9); dg_f4(x, y, (float)(n - 1), 0.0f); dg_u32(c); dg_u32((uint32_t)flags);
    dg_text(buf, n - 1);
    if (g_dump) fprintf(g_dump, "text %.3f %.3f %08x %d %ls\n", x, y, c, flags, buf);
    text_run(x, y, buf, n - 1, c, flags);
}

float r_text_height(void) { return g_fmt_px * 1.30f; }

/* ---- text measurement cache ---------------------------------------------
 * r_text_width() builds an IDWriteTextLayout to measure a string, which costs
 * far more than drawing it. The renderer measures the same few strings every
 * frame (name, distance, weapon, tags), so results are cached per frame, keyed
 * by font size and string bytes. Cleared by gpu_begin().
 */
struct TEXT_W { float px; uint32_t len; char key[48]; float w; };
static TEXT_W g_text_cache[96];
static int     g_text_n = 0;

static void text_cache_reset(void) { g_text_n = 0; }

static int text_cache_lookup(float px, const char* s, uint32_t len, float* out) {
    for (int i = 0; i < g_text_n; ++i) {
        if (g_text_cache[i].px == px && g_text_cache[i].len == len &&
            memcmp(g_text_cache[i].key, s, len) == 0) {
            *out = g_text_cache[i].w;
            return 1;
        }
    }
    return 0;
}

static void text_cache_store(float px, const char* s, uint32_t len, float w) {
    if (g_text_n >= (int)(sizeof g_text_cache / sizeof g_text_cache[0])) return;
    if (len >= sizeof g_text_cache[0].key) return;   /* too long to cache */
    TEXT_W* e = &g_text_cache[g_text_n++];
    e->px = px;
    e->len = len;
    memcpy(e->key, s, len);
    e->key[len] = 0;
    e->w = w;
}

float r_text_width(const char* utf8) {
    if (!utf8 || !*utf8 || !g_dwf || !g_fmt) return 0.0f;
    size_t slen = strlen(utf8);
    float cached = 0.0f;
    if (g_text_cache_on && text_cache_lookup(g_fmt_px, utf8, (uint32_t)slen, &cached)) return cached;
    wchar_t buf[512];
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, buf, 512);
    if (n <= 0) return 0.0f;
    float w = 0.0f;
    IDWriteTextLayout* lay = layout_for(buf, n - 1);
    if (lay) {
        DWRITE_TEXT_METRICS m;
        if (SUCCEEDED(lay->GetMetrics(&m))) w = m.width;
        lay->Release();
    }
    if (g_text_cache_on) text_cache_store(g_fmt_px, utf8, (uint32_t)slen, w);
    return w;
}

/* Primitives. */

void gpu_set_text_outline(int ways) { g_outline_ways = (ways >= 8) ? 8 : (ways >= 4 ? 4 : 2); }

void gpu_pen(RGBA c, float width) {
    g_pen_col = c;
    g_pen_w = width < 1.0f ? 1.0f : width;
    dg_begin(1); dg_u32(c); dg_f(g_pen_w); dg_out("pen", g_pen_w, 0, 0, 0, c);
}

void r_line(float x1, float y1, float x2, float y2) {
    dg_begin(2); dg_f4(x1, y1, x2, y2); dg_out("line", x1, y1, x2, y2, 0);
    if (!g_d2dc) return;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(g_pen_col);
    if (b) g_d2dc->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), b, g_pen_w);
}

void r_line_c(float x1, float y1, float x2, float y2, RGBA c, float w) {
    dg_begin(3); dg_f4(x1, y1, x2, y2); dg_u32(c); dg_f(w); dg_out("linec", x1, y1, x2, y2, c);
    if (!g_d2dc) return;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(c);
    if (b) g_d2dc->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), b, w < 1.0f ? 1.0f : w);
}

void r_rect(float x, float y, float w, float h, RGBA c, float stroke) {
    dg_begin(4); dg_f4(x, y, w, h); dg_u32(c); dg_f(stroke); dg_out("rect", x, y, w, h, c);
    if (!g_d2dc || w <= 0.0f || h <= 0.0f) return;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(c);
    if (b) g_d2dc->DrawRectangle(D2D1::RectF(x, y, x + w, y + h), b,
                                 stroke < 1.0f ? 1.0f : stroke);
}

void r_fill(float x, float y, float w, float h, RGBA c) {
    dg_begin(5); dg_f4(x, y, w, h); dg_u32(c); dg_out("fill", x, y, w, h, c);
    if (!g_d2dc || w <= 0.0f || h <= 0.0f) return;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(c);
    if (b) g_d2dc->FillRectangle(D2D1::RectF(x, y, x + w, y + h), b);
}

void r_fill_round(float x, float y, float w, float h, float radius, RGBA c) {
    dg_begin(11); dg_f4(x, y, w, h); dg_f(radius); dg_u32(c);
    dg_out("fillr", x, y, w, h, c);
    if (!g_d2dc || w <= 0.0f || h <= 0.0f) return;
    float r = radius;
    if (r < 0.0f) r = 0.0f;
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(c);
    if (b) g_d2dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r), b);
}

void r_round_rect(float x, float y, float w, float h, float radius, RGBA c, float stroke) {
    dg_begin(12); dg_f4(x, y, w, h); dg_f(radius); dg_u32(c); dg_f(stroke);
    dg_out("rectr", x, y, w, h, c);
    if (!g_d2dc || w <= 0.0f || h <= 0.0f) return;
    float r = radius;
    if (r < 0.0f) r = 0.0f;
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(c);
    if (b) g_d2dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r),
                                        b, stroke < 1.0f ? 1.0f : stroke);
}

void r_ellipse(float cx, float cy, float rx, float ry, RGBA c, float stroke) {
    dg_begin(6); dg_f4(cx, cy, rx, ry); dg_u32(c); dg_f(stroke); dg_out("ell", cx, cy, rx, ry, c);
    if (!g_d2dc || rx <= 0.0f) return;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(c);
    if (b) g_d2dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), b,
                               stroke < 1.0f ? 1.0f : stroke);
}

void r_fill_ellipse(float cx, float cy, float rx, float ry, RGBA c) {
    dg_begin(7); dg_f4(cx, cy, rx, ry); dg_u32(c); dg_out("fell", cx, cy, rx, ry, c);
    if (!g_d2dc || rx <= 0.0f) return;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(c);
    if (b) g_d2dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), b);
}

static int mesh_resources(void) {
    if (g_mesh_vs && g_mesh_ps && g_mesh_layout) return 1;
    if (!g_dev) return 0;
    static const char* vs="struct I{float2 p:POSITION;float4 c:TINT;};struct O{float4 p:SV_POSITION;float4 c:TINT;};O main(I i){O o;o.p=float4(i.p,0,1);o.c=i.c;return o;}";
    static const char* ps="float4 main(float4 p:SV_POSITION,float4 c:TINT):SV_TARGET{return c;}";
    ID3DBlob *vb=NULL,*pb=NULL,*error=NULL;
    if (FAILED(D3DCompile(vs,strlen(vs),NULL,NULL,NULL,"main",nx_j("vs_","5_0"),0,0,&vb,&error))) { if(error)error->Release(); return 0; }
    if (FAILED(D3DCompile(ps,strlen(ps),NULL,NULL,NULL,"main",nx_j("ps_","5_0"),0,0,&pb,&error))) { if(error)error->Release(); vb->Release(); return 0; }
    D3D11_INPUT_ELEMENT_DESC layout[2]={{"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
                                        {"TINT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,8,D3D11_INPUT_PER_VERTEX_DATA,0}};
    HRESULT a=g_dev->CreateVertexShader(vb->GetBufferPointer(),vb->GetBufferSize(),NULL,&g_mesh_vs);
    HRESULT b=g_dev->CreatePixelShader(pb->GetBufferPointer(),pb->GetBufferSize(),NULL,&g_mesh_ps);
    HRESULT c=g_dev->CreateInputLayout(layout,2,vb->GetBufferPointer(),vb->GetBufferSize(),&g_mesh_layout);
    vb->Release(); pb->Release();
    if (SUCCEEDED(a)&&SUCCEEDED(b)&&SUCCEEDED(c)) return 1;
    if(g_mesh_vs){g_mesh_vs->Release();g_mesh_vs=NULL;}
    if(g_mesh_ps){g_mesh_ps->Release();g_mesh_ps=NULL;}
    if(g_mesh_layout){g_mesh_layout->Release();g_mesh_layout=NULL;}
    return 0;
}

int r_fill_triangles(const float* xy, int vertex_count, const unsigned short* indices, int triangle_count, RGBA color) {
    if (!xy || !indices || vertex_count<=0 || triangle_count<=0 || g_w<=0 || g_h<=0 || !mesh_resources()) return 0;
    float alpha=((color>>24)&255)/255.0f;
    float r=((color>>16)&255)/255.0f*alpha, g=((color>>8)&255)/255.0f*alpha, b=(color&255)/255.0f*alpha;
    int drawn=0;
    for (int i=0;i<triangle_count;++i) {
        int ia=indices[i*3],ib=indices[i*3+1],ic=indices[i*3+2];
        if (ia>=vertex_count || ib>=vertex_count || ic>=vertex_count) continue;
        float ax=xy[ia*2],ay=xy[ia*2+1], bx=xy[ib*2],by=xy[ib*2+1], cx=xy[ic*2],cy=xy[ic*2+1];
        if (!isfinite(ax)||!isfinite(ay)||!isfinite(bx)||!isfinite(by)||!isfinite(cx)||!isfinite(cy)) continue;
        if (fabsf(ax)>g_w*4.0f || fabsf(bx)>g_w*4.0f || fabsf(cx)>g_w*4.0f ||
            fabsf(ay)>g_h*4.0f || fabsf(by)>g_h*4.0f || fabsf(cy)>g_h*4.0f) continue;
        if (g_mesh_vertices.size()+3>400000) break;
        g_mesh_vertices.push_back({ax*2/g_w-1,1-ay*2/g_h,r,g,b,alpha});
        g_mesh_vertices.push_back({bx*2/g_w-1,1-by*2/g_h,r,g,b,alpha});
        g_mesh_vertices.push_back({cx*2/g_w-1,1-cy*2/g_h,r,g,b,alpha}); ++drawn;
    }
    return drawn;
}

void gpu_mesh_flush(void) {
    if (g_mesh_vertices.empty() || !g_ctx || !g_dev || g_batch || !g_rast || !g_nodepth || !g_blend) return;
    unsigned bytes=(unsigned)(g_mesh_vertices.size()*sizeof(CHAM_VERTEX));
    if (!g_mesh_buffer || bytes>g_mesh_buffer_bytes) {
        if (g_mesh_buffer) { g_mesh_buffer->Release(); g_mesh_buffer=NULL; }
        g_mesh_buffer_bytes=(bytes+65535u)&~65535u;
        D3D11_BUFFER_DESC desc={}; desc.ByteWidth=g_mesh_buffer_bytes; desc.Usage=D3D11_USAGE_DYNAMIC;
        desc.BindFlags=D3D11_BIND_VERTEX_BUFFER; desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if (FAILED(g_dev->CreateBuffer(&desc,NULL,&g_mesh_buffer))) { g_mesh_buffer_bytes=0; return; }
    }
    D3D11_MAPPED_SUBRESOURCE mapped={};
    if (FAILED(g_ctx->Map(g_mesh_buffer,0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) return;
    memcpy(mapped.pData,g_mesh_vertices.data(),bytes); g_ctx->Unmap(g_mesh_buffer,0);
    UINT stride=sizeof(CHAM_VERTEX),offset=0; float factor[4]={0,0,0,0};
    g_ctx->IASetInputLayout(g_mesh_layout); g_ctx->IASetVertexBuffers(0,1,&g_mesh_buffer,&stride,&offset);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_mesh_vs,NULL,0); g_ctx->PSSetShader(g_mesh_ps,NULL,0);
    /* Write premultiplied pixels once: overlapping front/back triangles must
       not repeatedly increase opacity on a translucent silhouette. */
    g_ctx->RSSetState(g_rast); g_ctx->OMSetBlendState(NULL,factor,0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(g_nodepth,0); g_ctx->Draw((UINT)g_mesh_vertices.size(),0);
    g_mesh_vertices.clear();
}

/* ---- bitmap icons ------------------------------------------------------
 * Sprite PNGs decoded with WIC and drawn as a premultiplied D2D bitmap. The
 * decode happens once per icon; the caller owns the pointer and frees it by
 * process exit (icons live for the whole run).
 */
static ID2D1Bitmap1* bitmap_from_source(IWICBitmapSource* src) {
    if (!g_d2dc || !g_wic || !src) return NULL;
    IWICFormatConverter* conv = NULL;
    ID2D1Bitmap1* bmp = NULL;
    if (SUCCEEDED(g_wic->CreateFormatConverter(&conv)) && conv &&
        SUCCEEDED(conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                   NULL, 0.0, WICBitmapPaletteTypeCustom))) {
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        g_d2dc->CreateBitmapFromWicBitmap(conv, &bp, &bmp);
    }
    if (conv) conv->Release();
    return bmp;
}

void* r_image_load(const wchar_t* path) {
    if (!g_d2dc || !g_wic || !path || !*path) return NULL;
    IWICBitmapDecoder* dec = NULL;
    IWICBitmapFrameDecode* frame = NULL;
    ID2D1Bitmap1* bmp = NULL;
    if (SUCCEEDED(g_wic->CreateDecoderFromFilename(path, NULL, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnLoad, &dec)) &&
        dec && SUCCEEDED(dec->GetFrame(0, &frame)) && frame)
        bmp = bitmap_from_source(frame);
    if (frame) frame->Release();
    if (dec) dec->Release();
    return bmp;
}

void* r_image_load_mem(const void* data, size_t len) {
    if (!g_d2dc || !g_wic || !data || !len || len > 0xFFFFFFFFu) return NULL;
    IWICStream* stream = NULL;
    IWICBitmapDecoder* dec = NULL;
    IWICBitmapFrameDecode* frame = NULL;
    ID2D1Bitmap1* bmp = NULL;
    if (SUCCEEDED(g_wic->CreateStream(&stream)) && stream &&
        SUCCEEDED(stream->InitializeFromMemory((BYTE*)data, (DWORD)len)) &&
        SUCCEEDED(g_wic->CreateDecoderFromStream(stream, NULL, WICDecodeMetadataCacheOnLoad, &dec)) &&
        dec && SUCCEEDED(dec->GetFrame(0, &frame)) && frame)
        bmp = bitmap_from_source(frame);
    if (frame) frame->Release();
    if (dec) dec->Release();
    if (stream) stream->Release();
    return bmp;
}

void r_image_size(void* img, float* w, float* h) {
    if (w) *w = 0.0f;
    if (h) *h = 0.0f;
    ID2D1Bitmap* b = (ID2D1Bitmap*)img;
    if (!b) return;
    D2D1_SIZE_F s = b->GetSize();
    if (w) *w = s.width;
    if (h) *h = s.height;
}

void r_image_draw(void* img, float x, float y, float w, float h, float alpha) {
    r_image_draw_ex(img, x, y, w, h, alpha, 0, 0);
}

void r_image_draw_ex(void* img, float x, float y, float w, float h, float alpha,
                     RGBA tint, int filter) {
    dg_begin(10); dg_f4(x, y, w, h); dg_u32((uint32_t)(alpha * 255.0f)); dg_u32(tint);
    dg_f((float)filter); dg_out("image", x, y, w, h, 0);
    if (!g_d2dc || !img || w <= 0.0f || h <= 0.0f || alpha <= 0.0f) return;
    ensure_batch();
    ID2D1Bitmap* bmp = (ID2D1Bitmap*)img;
    if (!tint) {
        g_d2dc->DrawBitmap(bmp, D2D1::RectF(x, y, x + w, y + h), alpha,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, NULL);
        return;
    }
    if (!g_tint_effect && !g_tint_tried) {
        g_tint_tried = 1;
        g_d2dc->CreateEffect(CLSID_D2D1ColorMatrix, &g_tint_effect);
    }
    if (!g_tint_effect) {
        g_d2dc->DrawBitmap(bmp, D2D1::RectF(x, y, x + w, y + h), alpha,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, NULL);
        return;
    }
    D2D1_SIZE_F sz = bmp->GetSize();
    if (sz.width <= 0.0f || sz.height <= 0.0f) return;
    float r = ((tint >> 16) & 0xFF) / 255.0f * alpha;
    float g = ((tint >> 8) & 0xFF) / 255.0f * alpha;
    float b = (tint & 0xFF) / 255.0f * alpha;
    D2D1_MATRIX_5X4_F m = {};
    m._11 = r; m._22 = g; m._33 = b; m._44 = alpha;
    g_tint_effect->SetInput(0, bmp);
    g_tint_effect->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, m);
    D2D1_MATRIX_3X2_F old = D2D1::Matrix3x2F::Identity();
    g_d2dc->GetTransform(&old);
    g_d2dc->SetTransform(D2D1::Matrix3x2F::Scale(w / sz.width, h / sz.height) *
                         D2D1::Matrix3x2F::Translation(x, y));
    g_d2dc->DrawImage(g_tint_effect, D2D1::Point2F(0.0f, 0.0f), D2D1::RectF(0, 0, sz.width, sz.height),
                      filter ? D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC
                             : D2D1_INTERPOLATION_MODE_LINEAR,
                      D2D1_COMPOSITE_MODE_SOURCE_OVER);
    g_d2dc->SetTransform(old);
}

void r_image_release(void* img) {
    if (img) ((ID2D1Bitmap*)img)->Release();
}

void r_polyline(const float* xy, int n, RGBA c, float w) {
    if (!g_d2dc || !xy || n < 2) return;
    ensure_batch();
    ID2D1SolidColorBrush* b = brush_for(c);
    if (!b) return;
    /* Direct2D draws the polyline as consecutive line segments with round caps. */
    for (int i = 0; i + 1 < n; i++)
        g_d2dc->DrawLine(D2D1::Point2F(xy[i * 2], xy[i * 2 + 1]),
                         D2D1::Point2F(xy[i * 2 + 2], xy[i * 2 + 3]), b, w < 1.0f ? 1.0f : w);
}

/* Chams. */

static int chams_resources(void) {
    ID3DBlob* vsb = NULL, *psb = NULL, *err = NULL;
    if (FAILED(D3DCompile(VS_SRC, strlen(VS_SRC), NULL, NULL, NULL, "main", nx_j("vs_","5_0"), 0, 0, &vsb, &err))) {
        if (err) err->Release();
        return 0;
    }
    if (FAILED(D3DCompile(PS_SRC, strlen(PS_SRC), NULL, NULL, NULL, "main", nx_j("ps_","5_0"), 0, 0, &psb, &err))) {
        if (err) err->Release();
        vsb->Release();
        return 0;
    }
    g_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), NULL, &g_vs);
    g_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), NULL, &g_ps);
    vsb->Release(); psb->Release();

    D3D11_BUFFER_DESC cbd = {0};
    cbd.ByteWidth = sizeof(CH_PARAMS);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_dev->CreateBuffer(&cbd, NULL, &g_cb);

    D3D11_SAMPLER_DESC sd = {0};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_dev->CreateSamplerState(&sd, &g_chsmp);

    D3D11_BLEND_DESC bd = {0};
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;             /* premultiplied */
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g_dev->CreateBlendState(&bd, &g_blend);

    D3D11_RASTERIZER_DESC rd = {0};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.ScissorEnable = FALSE;
    rd.DepthClipEnable = TRUE;
    g_dev->CreateRasterizerState(&rd, &g_rast);

    D3D11_DEPTH_STENCIL_DESC dd = {0};
    dd.DepthEnable = FALSE;
    g_dev->CreateDepthStencilState(&dd, &g_nodepth);

    return g_vs && g_ps && g_cb && g_chsmp && g_blend && g_rast && g_nodepth;
}

void gpu_chams_alloc(int w, int h) {
    if (!g_dev) return;
    if (g_chtex && g_chw == w && g_chh == h) return;
    if (g_chsrv) { g_chsrv->Release(); g_chsrv = NULL; }
    if (g_chtex) { g_chtex->Release(); g_chtex = NULL; }
    if (w <= 0 || h <= 0) return;

    D3D11_TEXTURE2D_DESC td = {0};
    td.Width = w; td.Height = h;
    td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g_dev->CreateTexture2D(&td, NULL, &g_chtex))) { g_chtex = NULL; return; }
    g_dev->CreateShaderResourceView(g_chtex, NULL, &g_chsrv);
    g_chw = w; g_chh = h;

    if (!g_ch_ok) g_ch_ok = chams_resources();
}

void gpu_chams_upload(const uint32_t* px, int w, int h, int stride,
                      int x0, int y0, int x1, int y1) {
    if (!g_chtex || !px || !g_ctx) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    if (x1 <= x0 || y1 <= y0) return;
    if (x1 > g_chw) x1 = g_chw;
    if (y1 > g_chh) y1 = g_chh;

    D3D11_BOX box = { (UINT)x0, (UINT)y0, 0, (UINT)x1, (UINT)y1, 1 };
    const uint8_t* src = (const uint8_t*)px + (size_t)y0 * stride + (size_t)x0 * 4;
    g_ctx->UpdateSubresource(g_chtex, 0, &box, src, (UINT)stride, 0);
}

void gpu_chams_draw(int outline_px, RGBA outline_col, float opacity) {
    if (!g_chtex || !g_chsrv || !g_ch_ok || g_batch) return;
    if (opacity <= 0.0f) return;

    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        CH_PARAMS* p = (CH_PARAMS*)m.pData;
        p->texel[0] = 1.0f / (float)g_chw;
        p->texel[1] = 1.0f / (float)g_chh;
        p->radius = (float)(outline_px < 0 ? 0 : outline_px);
        p->opacity = opacity;
        p->col[0] = ((outline_col >> 16) & 0xFF) / 255.0f;
        p->col[1] = ((outline_col >> 8) & 0xFF) / 255.0f;
        p->col[2] = (outline_col & 0xFF) / 255.0f;
        p->col[3] = ((outline_col >> 24) & 0xFF) / 255.0f;
        g_ctx->Unmap(g_cb, 0);
    }

    ID3D11ShaderResourceView* srv = g_chsrv;
    ID3D11Buffer* cb = g_cb;
    ID3D11SamplerState* smp = g_chsmp;
    ID3D11BlendState* bl = g_blend;
    ID3D11RasterizerState* rs = g_rast;
    ID3D11DepthStencilState* ds = g_nodepth;

    g_ctx->IASetInputLayout(NULL);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_vs, NULL, 0);
    g_ctx->PSSetShader(g_ps, NULL, 0);
    g_ctx->PSSetShaderResources(0, 1, &srv);
    g_ctx->PSSetSamplers(0, 1, &smp);
    g_ctx->PSSetConstantBuffers(0, 1, &cb);
    g_ctx->OMSetBlendState(bl, NULL, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(ds, 0);
    g_ctx->RSSetState(rs);
    g_ctx->Draw(3, 0);

    g_ctx->OMSetBlendState(NULL, NULL, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(NULL, 0);
    g_ctx->RSSetState(NULL);
}

/* Init. */

static int create_swap(void) {
    IDXGIDevice* dxdev = NULL;
    if (FAILED(g_dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxdev))) return 0;
    IDXGIAdapter* adapter = NULL;
    dxdev->GetAdapter(&adapter);
    IDXGIFactory2* fac = NULL;
    adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&fac);

    DXGI_SWAP_CHAIN_DESC1 sd = {0};
    sd.Width = g_w;
    sd.Height = g_h;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    HRESULT hr = fac->CreateSwapChainForComposition(g_dev, &sd, NULL, &g_swap);
    if (FAILED(hr)) {
        sd.Flags = 0;
        hr = fac->CreateSwapChainForComposition(g_dev, &sd, NULL, &g_swap);
    }
    g_swap_flags = sd.Flags;
    if (SUCCEEDED(hr) && g_swap && sd.Flags) {
        IDXGISwapChain2* paced = NULL;
        if (SUCCEEDED(g_swap->QueryInterface(__uuidof(IDXGISwapChain2), (void**)&paced))) {
            if (SUCCEEDED(paced->SetMaximumFrameLatency(1)))
                g_frame_event = paced->GetFrameLatencyWaitableObject();
            paced->Release();
        }
    }
    fac->Release();
    adapter->Release();
    dxdev->Release();
    return SUCCEEDED(hr) && g_swap;
}

int gpu_init(HWND hwnd, int w, int h) {
    g_hwnd = hwnd; g_w = w; g_h = h;
    ++g_generation;
    /* WIC (PNG capture) needs COM on this thread; WebView2 does it in the
     * overlay, but the offline harness has no WebView2.
     */
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (!g_wic) CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                 IID_PPV_ARGS(&g_wic));

    D3D_FEATURE_LEVEL lv[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                               D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, flags,
                                   lv, ARRAYSIZE(lv), D3D11_SDK_VERSION,
                                   &g_dev, NULL, &g_ctx);
    if (FAILED(hr)) return 0;

    if (!create_swap()) return 0;

    IDXGIDevice* dxdev = NULL;
    g_dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxdev);

    D2D1_FACTORY_OPTIONS fo = { D2D1_DEBUG_LEVEL_NONE };
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                 __uuidof(ID2D1Factory1), &fo, (void**)&g_d2df))) return 0;
    if (FAILED(g_d2df->CreateDevice(dxdev, &g_d2ddev))) return 0;
    if (FAILED(g_d2ddev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &g_d2dc))) return 0;
    g_d2dc->SetDpi(96.0f, 96.0f);

    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                                   (IUnknown**)&g_dwf))) return 0;
    font_from_file();
    make_format(13.0f, 1);

    if (FAILED(DCompositionCreateDevice(dxdev, __uuidof(IDCompositionDevice), (void**)&g_dcomp)))
        return 0;
    if (FAILED(g_dcomp->CreateTargetForHwnd(hwnd, TRUE, &g_dtarget))) return 0;
    if (FAILED(g_dcomp->CreateVisual(&g_dvisual))) return 0;
    g_dvisual->SetContent(g_swap);
    g_dtarget->SetRoot(g_dvisual);
    g_dcomp->Commit();

    if (dxdev) dxdev->Release();

    gpu_chams_alloc(w, h);
    g_ready = 1;
    return 1;
}

int gpu_ready(void) { return g_ready; }
unsigned gpu_generation(void) { return g_generation; }


/* ---- PNG capture --------------------------------------------------------
 * Copies the current back buffer to a staging texture and encodes it as PNG.
 * Used by the visual golden tests: the digest proves the command stream, this
 * proves what it rasterised. Call between draw and present.
 */
int gpu_capture(const char* path) {
    if (!g_dev || !g_ctx || !g_back || !path) return 0;
    /* Flush the D2D batch first: until EndDraw the commands are still queued
     * and the back buffer holds only the clear colour. This was the first
     * capture bug - every image hashed the same empty surface.
     */
    if (g_batch) {
        g_d2dc->SetTarget(NULL);
        g_d2dc->EndDraw();
        g_batch = 0;
    }
    D3D11_TEXTURE2D_DESC d;
    g_back->GetDesc(&d);
    D3D11_TEXTURE2D_DESC sd = d;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    ID3D11Texture2D* staging = NULL;
    if (FAILED(g_dev->CreateTexture2D(&sd, NULL, &staging)) || !staging) return 0;
    g_ctx->CopyResource(staging, g_back);
    D3D11_MAPPED_SUBRESOURCE m = {};
    if (FAILED(g_ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m))) { staging->Release(); return 0; }

    IWICImagingFactory* wic = NULL;
    IWICStream* stream = NULL;
    IWICBitmapEncoder* enc = NULL;
    IWICBitmapFrameEncode* frame = NULL;
    int ok = 0;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&wic)))) {
        wchar_t wpath[MAX_PATH];
        MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, MAX_PATH);
        if (SUCCEEDED(wic->CreateStream(&stream)) &&
            SUCCEEDED(stream->InitializeFromFilename(wpath, GENERIC_WRITE)) &&
            SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, NULL, &enc)) &&
            SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(&frame, NULL)) &&
            SUCCEEDED(frame->Initialize(NULL)) &&
            SUCCEEDED(frame->SetSize(d.Width, d.Height))) {
            WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
            if (SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
                SUCCEEDED(frame->WritePixels(d.Height, m.RowPitch,
                                             m.RowPitch * d.Height,
                                             (BYTE*)m.pData)) &&
                SUCCEEDED(frame->Commit()) &&
                SUCCEEDED(enc->Commit())) ok = 1;
        }
    }
    if (frame) frame->Release();
    if (enc) enc->Release();
    if (stream) stream->Release();
    if (wic) wic->Release();
    g_ctx->Unmap(staging, 0);
    staging->Release();
    return ok;
}

void gpu_shutdown(void) {
    ++g_generation;
    if (g_tint_effect) { g_tint_effect->Release(); g_tint_effect = NULL; }
    g_tint_tried = 0;
    if (g_wic) { g_wic->Release(); g_wic = NULL; }
    if (g_frame_event) { CloseHandle(g_frame_event); g_frame_event = NULL; }
    InterlockedExchange(&g_frame_granted, 0);
    release_target();
    if (g_mesh_buffer) { g_mesh_buffer->Release(); g_mesh_buffer=NULL; g_mesh_buffer_bytes=0; }
    if (g_mesh_layout) { g_mesh_layout->Release(); g_mesh_layout=NULL; }
    if (g_mesh_vs) { g_mesh_vs->Release(); g_mesh_vs=NULL; }
    if (g_mesh_ps) { g_mesh_ps->Release(); g_mesh_ps=NULL; }
    g_mesh_vertices.clear();
    palette_release();          /* owns g_brush */
    if (g_fmt) { g_fmt->Release(); g_fmt = NULL; }
    if (g_fontcoll) { g_fontcoll->Release(); g_fontcoll = NULL; }
    if (g_dwf) { g_dwf->Release(); g_dwf = NULL; }
    if (g_dvisual) { g_dvisual->Release(); g_dvisual = NULL; }
    if (g_dtarget) { g_dtarget->Release(); g_dtarget = NULL; }
    if (g_dcomp) { g_dcomp->Release(); g_dcomp = NULL; }
    if (g_d2dc) { g_d2dc->Release(); g_d2dc = NULL; }
    if (g_d2ddev) { g_d2ddev->Release(); g_d2ddev = NULL; }
    if (g_d2df) { g_d2df->Release(); g_d2df = NULL; }
    if (g_swap) { g_swap->Release(); g_swap = NULL; }
    if (g_ctx) { g_ctx->Release(); g_ctx = NULL; }
    if (g_dev) { g_dev->Release(); g_dev = NULL; }
    g_ready = 0;
}

void gpu_size(int w, int h) {
    if (!g_swap || w <= 0 || h <= 0) return;
    if (w == g_w && h == g_h) return;
    release_target();
    g_batch = 0;
    g_ctx->OMSetRenderTargets(0, NULL, NULL);
    if (FAILED(g_swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, g_swap_flags))) return;
    g_w = w; g_h = h;
    gpu_chams_alloc(w, h);
}

/* Frame. */

void gpu_begin(void) {
    text_cache_reset();
    layout_cache_reset();
    if (!g_ready || !g_swap) return;
    if (g_batch) return;   /* a frame was never presented; do not nest */
    g_mesh_vertices.clear();

    ID3D11Texture2D* back = NULL;
    if (FAILED(g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) || !back) return;
    if (g_back) { g_back->Release(); g_back = NULL; }
    g_back = back;
    back->AddRef();

    /* Clear the composition surface to transparent so uncovered pixels show
     * the windows beneath the overlay.
     */
    ID3D11RenderTargetView* rtv = NULL;
    if (SUCCEEDED(g_dev->CreateRenderTargetView(back, NULL, &rtv)) && rtv) {
        const float clear[4] = { 0, 0, 0, 0 };
        g_ctx->ClearRenderTargetView(rtv, clear);
        g_ctx->OMSetRenderTargets(1, &rtv, NULL);
        D3D11_VIEWPORT vp = { 0, 0, (float)g_w, (float)g_h, 0, 1 };
        g_ctx->RSSetViewports(1, &vp);
        rtv->Release();
    }

    release_target();
    IDXGISurface* surf = NULL;
    if (SUCCEEDED(back->QueryInterface(__uuidof(IDXGISurface), (void**)&surf)) && surf) {
        D2D1_BITMAP_PROPERTIES1 bp = {};
        bp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        bp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
        bp.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
        g_d2dc->CreateBitmapFromDxgiSurface(surf, &bp, &g_target);
        surf->Release();
    }
    back->Release();
    if (g_target) g_d2dc->SetTarget(g_target);
}

int gpu_frame_ready(void) {
    if (!g_frame_event) return 1;
    if (InterlockedCompareExchange(&g_frame_granted, 0, 0)) return 1;
    if (WaitForSingleObject(g_frame_event, 0) != WAIT_OBJECT_0) return 0;
    InterlockedExchange(&g_frame_granted, 1);
    return 1;
}

int gpu_present(void) {
    if (!g_ready || !g_swap) return 0;
    if (g_batch) {
        g_d2dc->SetTarget(NULL);
        g_d2dc->EndDraw();
        g_batch = 0;
    }
    g_brush_valid = 0;
    /* Present without waiting for vertical sync. If the compositor queue is
     * full, skip this present so the window thread can continue processing input.
     */
    HRESULT hr = g_swap->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
    if (FAILED(hr)) return 0;
    /* A composition swap chain does not reach the screen through Present()
     * alone: the DComp visual only publishes new content when the device
     * commits. gpu_init committed exactly once, so the flip queue never
     * drained - every later Present failed (DO_NOT_WAIT), the retry storm
     * pinned a core, and the user saw a frozen or empty overlay. */
    if (g_dcomp) g_dcomp->Commit();
    InterlockedExchange(&g_frame_granted, 0);
    return 1;
}
