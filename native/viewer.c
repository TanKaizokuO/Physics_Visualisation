/* viewer.c: a raylib 6.2 window that runs and draws any demo through
 * shared/demo.h (SPEC 4.1, SKL-4). Linked with one demo per program, so
 * build/native/<build> is that demo's native viewer.
 *
 * Drawing follows the layer list exactly as the page does: points (discs, with
 * a radius line for DEMO_FLAG_RING), lines (width, dashed), triangles (colour
 * per corner), fields (a texture recoloured on the CPU every changed frame),
 * the seven palettes, the five styles and additive blending. Water is drawn as
 * dots; the page's smooth surface is a web-only extra. As on the page, SOLID
 * layers (blobs that only feed the surface shader) are not drawn, and with
 * the water demo's "Water" look, whose points are packed at the blob radius,
 * water points are shrunk to the native dot radius (DOT_PER_BLOB).
 *
 * Charts (interface version 2) are small inset plots stacked in the lower
 * right corner: title, axis labels and series names from the info's "charts",
 * series 0 solid, series 1 dashed, axes fitted to the data unless the frame
 * gives a range.
 *
 * Keys: Space pause, R reset, 1-9 scenes, Tab / Shift+Tab tools, F1-F8
 * actions, "." one step while paused, Up/Down pick a parameter, Left/Right
 * change it by its step (Shift: 10 steps), H hides the text and the charts.
 *
 * Usage: <build> [--scene INDEX] [--seed N] [--paused] [--shot FILE FRAMES [--drag]]
 *
 * --shot draws FRAMES frames with a fixed step of 1/60 s and no time budget
 * (so the picture does not depend on the machine's speed) into an offscreen
 * 1280 x 800 image (so a tiling window manager cannot change its size), saves
 * the last one as a PNG and exits; --drag adds a mouse drag across the middle
 * of the view during the second quarter of the frames.
 *
 * Text is drawn with a TrueType font found at run time (the VIEWER_FONT
 * environment variable, then common system paths, then fontconfig), loaded at
 * each size the viewer uses with every code point of the demo's info text plus
 * Greek, sub- and superscripts and maths signs, so labels such as "tan θ" and
 * "θ₁" read as on the page. raylib's own font has ASCII only; it is kept when
 * no such font is found. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* popen and pclose, to ask fontconfig for a font */
#endif
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "raylib.h"
#include "rlgl.h"

#include "demo.h"
#include "info_reader.h"
#include "json_mini.h"

#ifndef DEMO_RESULT_NAME
#define DEMO_RESULT_NAME "demo"
#endif

#define FRAME_BUDGET_MS 12.0f
#define SHOT_W          1280
#define SHOT_H          800
#define FONT            18
#define LINE            22

/* ---- State ------------------------------------------------------------------- */

static DemoInfo g_info;
static uint32_t g_seed = 1;
static int      g_scene;     /* index into g_info.scenes */
static int      g_paused;
static int      g_selected;  /* index into g_info.params */
static int      g_hide_text;
/* The water demo's "Look" choice, found by name as the page does: its id and
 * the index of its "Dots" option, or -1. */
static int g_look_id = -1, g_look_dots = -1;

/* Native dot radius over blob radius (0.62 / 2 particle spacings), as
 * DOT_PER_BLOB in web/js/render/water.js. */
#define DOT_PER_BLOB (0.62f / 2.0f)

static double g_speed_sim, g_speed_real; /* accumulated over about one second */
static float  g_speed = 1.0f;

/* One texture per layer slot, for field layers. */
typedef struct FieldTex {
    Texture2D tex;
    int       w, h;
    int       smooth;
    Color    *pixels;
} FieldTex;
static FieldTex g_fields[DEMO_MAX_LAYERS];

/* World (y up) to screen (y down), letterboxed into the window. */
typedef struct ViewXf {
    float s;      /* pixels per world unit */
    float ox, oy; /* screen position of the view's top-left corner */
    float x0, y1; /* the view's left and top edges in world units   */
    float w, h;   /* the view's size on screen                      */
} ViewXf;

/* ---- Small helpers ----------------------------------------------------------- */

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

static unsigned char to_byte(float v) { return (unsigned char)(clamp01(v) * 255.0f + 0.5f); }

static Color rgbf(float r, float g, float b, float a) { return (Color){ to_byte(r), to_byte(g), to_byte(b), to_byte(a) }; }

static Color scale_rgb(Color c, float k)
{
    return (Color){ to_byte(c.r / 255.0f * k), to_byte(c.g / 255.0f * k), to_byte(c.b / 255.0f * k), c.a };
}

static ViewXf make_view(const float view[4], int sw, int sh)
{
    ViewXf t;
    float vw = view[2] - view[0], vh = view[3] - view[1];
    if (!(vw > 0.0f) || !(vh > 0.0f) || !isfinite(vw) || !isfinite(vh)) {
        vw = 1.0f;
        vh = 1.0f;
    }
    float sx = (float)sw / vw, sy = (float)sh / vh;
    t.s = sx < sy ? sx : sy;
    t.w = vw * t.s;
    t.h = vh * t.s;
    t.ox = ((float)sw - t.w) * 0.5f;
    t.oy = ((float)sh - t.h) * 0.5f;
    t.x0 = view[0];
    t.y1 = view[3];
    return t;
}

static Vector2 to_screen(const ViewXf *t, float x, float y)
{
    return (Vector2){ t->ox + (x - t->x0) * t->s, t->oy + (t->y1 - y) * t->s };
}

static void to_world(const ViewXf *t, Vector2 p, float *x, float *y)
{
    *x = t->x0 + (p.x - t->ox) / t->s;
    *y = t->y1 - (p.y - t->oy) / t->s;
}

/* ---- Text ---------------------------------------------------------------------- */

/* Every size the viewer draws text at gets its own atlas, rendered at that
 * pixel height, so small chart labels stay sharp. */
static const int TEXT_SIZES[] = { 11, 12, 16, 18, 20 };
#define TEXT_SIZE_COUNT ((int)(sizeof TEXT_SIZES / sizeof TEXT_SIZES[0]))
static Font g_font[TEXT_SIZE_COUNT];
static int  g_have_font; /* 0: raylib's ASCII font, through DrawText and MeasureText */

/* Code points to load: ranges always loaded, then those of the info text. */
static const int TEXT_RANGES[][2] = {
    { 0x0020, 0x007E }, /* ASCII                                                */
    { 0x00A0, 0x00FF }, /* Latin-1: ° ± ² ³ · ¹ ½ × ÷ and accented letters      */
    { 0x0127, 0x0127 }, /* ħ                                                    */
    { 0x0391, 0x03A1 }, /* Greek capitals (U+03A2 is unassigned)                */
    { 0x03A3, 0x03A9 },
    { 0x03B1, 0x03C9 }, /* Greek small letters                                  */
    { 0x03D1, 0x03D1 }, /* ϑ                                                    */
    { 0x03D5, 0x03D5 }, /* ϕ                                                    */
    { 0x03F5, 0x03F5 }, /* ϵ                                                    */
    { 0x1D62, 0x1D65 }, /* subscripts i r u v                                   */
    { 0x2013, 0x2014 }, /* – —                                                  */
    { 0x2018, 0x201D }, /* quotation marks                                      */
    { 0x2022, 0x2022 }, /* •                                                    */
    { 0x2026, 0x2026 }, /* …                                                    */
    { 0x2032, 0x2033 }, /* ′ ″                                                  */
    { 0x2070, 0x2071 }, /* superscripts ⁰ ⁱ (¹ ² ³ are Latin-1)                 */
    { 0x2074, 0x208E }, /* superscripts ⁴..⁹ ⁿ and subscripts ₀..₉, with signs  */
    { 0x2090, 0x209C }, /* subscripts ₐ..ₜ                                      */
    { 0x2190, 0x2195 }, /* arrows                                               */
    { 0x21D2, 0x21D2 }, /* ⇒                                                    */
    { 0x2202, 0x2202 }, /* ∂                                                    */
    { 0x2206, 0x2207 }, /* ∆ ∇                                                  */
    { 0x2211, 0x2213 }, /* ∑ − ∓                                                */
    { 0x221A, 0x221A }, /* √                                                    */
    { 0x221D, 0x221E }, /* ∝ ∞                                                  */
    { 0x222B, 0x222B }, /* ∫                                                    */
    { 0x2248, 0x2248 }, /* ≈                                                    */
    { 0x2260, 0x2261 }, /* ≠ ≡                                                  */
    { 0x2264, 0x2265 }, /* ≤ ≥                                                  */
    { 0x22C5, 0x22C5 }, /* ⋅                                                    */
    { 0x2C7C, 0x2C7C }, /* subscript j                                          */
};

/* A font is taken at once if it has all of these and every code point of the
 * info text; otherwise the one that misses fewest. */
static const int TEXT_NEED[] = { 0x03B8, 0x2081, 0x2082, 0x00B7, 0x00B2, 0x00B3, 0x221A, 0x2207, 0x2202,
                                 0x0127, 0x03C8, 0x03A3, 0x03BC, 0x03BB, 0x03B5, 0x00D7, 0x2212, 0x2248,
                                 0x2264, 0x2265, 0x00B0 };

#define MAX_CODEPOINTS 768
static int g_cps[MAX_CODEPOINTS];
static int g_cp_count;
static int g_need[MAX_CODEPOINTS]; /* the non-ASCII ones a font should have */
static int g_need_count;

static int cp_find(const int *list, int n, int cp)
{
    for (int i = 0; i < n; i++)
        if (list[i] == cp) return 1;
    return 0;
}

static void cp_add(int cp, int need)
{
    if (cp < 0x20 || cp == 0x7F) return;
    if (!cp_find(g_cps, g_cp_count, cp) && g_cp_count < MAX_CODEPOINTS) g_cps[g_cp_count++] = cp;
    if (need && cp > 0x7E && !cp_find(g_need, g_need_count, cp) && g_need_count < MAX_CODEPOINTS)
        g_need[g_need_count++] = cp;
}

static void cp_add_text(const char *s)
{
    while (s && *s) {
        int n = 0;
        int cp = GetCodepointNext(s, &n);
        cp_add(cp, 1);
        s += n > 0 ? n : 1;
    }
}

/* Every string of the info the viewer can draw, and the equations (not drawn
 * yet, but cheap to have). */
static void collect_codepoints(void)
{
    g_cp_count = g_need_count = 0;
    for (size_t r = 0; r < sizeof TEXT_RANGES / sizeof TEXT_RANGES[0]; r++)
        for (int cp = TEXT_RANGES[r][0]; cp <= TEXT_RANGES[r][1]; cp++) cp_add(cp, 0);
    for (size_t i = 0; i < sizeof TEXT_NEED / sizeof TEXT_NEED[0]; i++) cp_add(TEXT_NEED[i], 1);
    cp_add_text(g_info.name);
    for (int i = 0; i < g_info.scene_count; i++) cp_add_text(g_info.scenes[i].name);
    for (int i = 0; i < g_info.param_count; i++) {
        const InfoParam *p = &g_info.params[i];
        cp_add_text(p->name);
        cp_add_text(p->unit);
        for (int k = 0; k < p->option_count; k++) cp_add_text(p->options[k]);
    }
    for (int i = 0; i < g_info.action_count; i++) cp_add_text(g_info.actions[i].name);
    for (int i = 0; i < g_info.metric_count; i++) {
        cp_add_text(g_info.metrics[i].name);
        cp_add_text(g_info.metrics[i].unit);
    }
    for (int i = 0; i < g_info.chart_count; i++) {
        const InfoChart *c = &g_info.charts[i];
        cp_add_text(c->title);
        cp_add_text(c->x);
        cp_add_text(c->y);
        for (int k = 0; k < c->series_count && k < DEMO_MAX_SERIES; k++) cp_add_text(c->series[k]);
    }
    for (int i = 0; i < g_info.equation_count; i++) cp_add_text(g_info.equations[i].text);
}

static int font_has(const Font *f, int cp)
{
    for (int i = 0; i < f->glyphCount; i++)
        if (f->glyphs[i].value == cp) return 1;
    return 0;
}

/* How many needed glyphs the font file misses, loaded at one size; -1 if it
 * is not a usable font (raylib then falls back to its own) or lacks part of
 * ASCII. */
static int font_missing(const char *path)
{
    const char *ext = strrchr(path, '.');
    if (!ext || !FileExists(path)) return -1;
    int size = 0;
    unsigned char *data = LoadFileData(path, &size);
    if (!data) return -1;
    Font f = LoadFontFromMemory(ext, data, size, TEXT_SIZES[TEXT_SIZE_COUNT - 2], g_cps, g_cp_count);
    UnloadFileData(data);
    if (f.texture.id == 0 || f.texture.id == GetFontDefault().texture.id || !IsFontValid(f)) return -1;
    int missing = 0;
    for (int cp = 0x21; cp <= 0x7E && missing >= 0; cp++)
        if (!font_has(&f, cp)) missing = -1;
    for (int i = 0; i < g_need_count && missing >= 0; i++) missing += !font_has(&f, g_need[i]);
    UnloadFont(f);
    return missing;
}

/* Where fonts with Greek and maths signs usually are: DejaVu Sans and
 * FreeSans have every glyph the demos use; Noto Sans and Liberation Sans lack
 * some maths signs or subscripts. */
static const char *const FONT_PATHS[] = {
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",          /* Debian, Ubuntu  */
    "/usr/share/fonts/TTF/DejaVuSans.ttf",                      /* Arch            */
    "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",        /* Fedora          */
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",                   /* older Fedora, Alpine */
    "/usr/local/share/fonts/dejavu/DejaVuSans.ttf",             /* FreeBSD         */
    "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
    "/usr/share/fonts/gnu-free/FreeSans.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf",
    "/Library/Fonts/Arial Unicode.ttf",                         /* macOS           */
    "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    "C:/Windows/Fonts/segoeui.ttf",                             /* Windows         */
    "C:/Windows/Fonts/arial.ttf",
};

/* fontconfig's best sans-serif font with θ, ₁ and ∇, if fc-match is there. */
static int fontconfig_path(char *buf, size_t n)
{
    buf[0] = '\0';
#if !defined(_WIN32)
    FILE *p = popen("fc-match --format='%{file}' 'sans-serif:charset=3b8 2081 2207' 2>/dev/null", "r");
    if (!p) return 0;
    if (!fgets(buf, (int)n, p)) buf[0] = '\0';
    pclose(p);
    buf[strcspn(buf, "\r\n")] = '\0';
#else
    (void)n;
#endif
    return buf[0] != '\0';
}

/* Picks a font (the first with every needed glyph, else the one missing
 * fewest) and loads it at every size. Needs the window (textures). */
static void load_text_font(void)
{
    collect_codepoints();
    static char best[512], fc[512];
    int best_missing = -1;
    const char *env = getenv("VIEWER_FONT");
    const int listed = (int)(sizeof FONT_PATHS / sizeof FONT_PATHS[0]);
    /* VIEWER_FONT wins if it is a usable font at all; then the list, and last
     * fontconfig (asked only if no listed font is complete). */
    for (int i = -1; i <= listed && best_missing != 0; i++) {
        const char *path = i < 0 ? env : i < listed ? FONT_PATHS[i] : fontconfig_path(fc, sizeof fc) ? fc : NULL;
        if (!path || !path[0]) continue;
        int missing = font_missing(path);
        if (missing >= 0 && (best_missing < 0 || missing < best_missing)) {
            snprintf(best, sizeof best, "%s", path);
            best_missing = missing;
        }
        if (i < 0 && missing >= 0) break;
    }
    if (best_missing < 0) {
        fprintf(stderr, "viewer: no TrueType font found; text uses raylib's ASCII font, so Greek letters and "
                        "maths signs show as '?' (set VIEWER_FONT to a .ttf file)\n");
        return;
    }
    int size = 0, loaded = 0;
    unsigned char *data = LoadFileData(best, &size);
    for (int s = 0; data && s < TEXT_SIZE_COUNT; s++) {
        g_font[s] = LoadFontFromMemory(strrchr(best, '.'), data, size, TEXT_SIZES[s], g_cps, g_cp_count);
        if (g_font[s].texture.id == 0 || g_font[s].texture.id == GetFontDefault().texture.id) break;
        loaded++;
    }
    if (data) UnloadFileData(data);
    if (loaded < TEXT_SIZE_COUNT) {
        for (int s = 0; s < loaded; s++) UnloadFont(g_font[s]);
        fprintf(stderr, "viewer: could not load %s at every size; text uses raylib's ASCII font\n", best);
        return;
    }
    g_have_font = 1;
    if (best_missing > 0)
        fprintf(stderr, "viewer: %s lacks %d of the glyphs the labels use; those show as '?'\n", best, best_missing);
}

static void unload_text_font(void)
{
    if (!g_have_font) return;
    for (int s = 0; s < TEXT_SIZE_COUNT; s++) UnloadFont(g_font[s]);
    g_have_font = 0;
}

static const Font *font_for(int size)
{
    int k = 0;
    for (int s = 1; s < TEXT_SIZE_COUNT; s++)
        if (abs(TEXT_SIZES[s] - size) < abs(TEXT_SIZES[k] - size)) k = s;
    return &g_font[k];
}

/* Combining marks (U+0300..U+036F, such as the hat in p̂) have no advance in
 * the font and are drawn over the letter before them; raylib's DrawTextEx
 * would move on by their width. */
static int is_combining(int cp) { return cp >= 0x0300 && cp <= 0x036F; }

/* Walks the text glyph by glyph; draws it if `draw`, and returns its width. */
static int text_run(const char *text, int x, int y, int size, Color c, int draw)
{
    const Font *f = font_for(size);
    float k = (float)size / (float)f->baseSize, pen = (float)x;
    for (const char *s = text; s && *s;) {
        int n = 0;
        int cp = GetCodepointNext(s, &n);
        s += n > 0 ? n : 1;
        int gi = GetGlyphIndex(*f, cp);
        float adv = f->glyphs[gi].advanceX > 0 ? (float)f->glyphs[gi].advanceX : f->recs[gi].width;
        if (is_combining(cp) && f->glyphs[gi].value == cp) adv = 0.0f;
        if (draw && cp != ' ') DrawTextCodepoint(*f, cp, (Vector2){ pen, (float)y }, (float)size, c);
        pen += adv * k;
    }
    return (int)ceilf(pen - (float)x);
}

static void draw_text(const char *text, int x, int y, int size, Color c)
{
    if (g_have_font) text_run(text, x, y, size, c, 1);
    else DrawText(text, x, y, size, c);
}

static int measure_text(const char *text, int size)
{
    return g_have_font ? text_run(text, 0, 0, size, BLANK, 0) : MeasureText(text, size);
}

/* ---- Palettes: the same colours as the page (web/js/render/shaders.js) -------- */

typedef struct Rgb {
    float r, g, b;
} Rgb;

static Rgb rgb_mix(Rgb a, Rgb b, float t)
{
    return (Rgb){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

static Rgb ramp4(Rgb a, Rgb b, Rgb c, Rgb d, float t)
{
    t = clamp01(t) * 3.0f;
    if (t < 1.0f) return rgb_mix(a, b, t);
    if (t < 2.0f) return rgb_mix(b, c, t - 1.0f);
    return rgb_mix(c, d, t - 2.0f);
}

static Rgb pal_speed(float t)
{
    return ramp4((Rgb){ 28 / 255.0f, 86 / 255.0f, 168 / 255.0f }, (Rgb){ 40 / 255.0f, 144 / 255.0f, 214 / 255.0f },
                 (Rgb){ 120 / 255.0f, 205 / 255.0f, 236 / 255.0f }, (Rgb){ 245 / 255.0f, 252 / 255.0f, 1.0f }, t);
}

static Rgb pal_heat(float t)
{
    const Rgb c0 = { 0, 0, 0 }, c1 = { 0.70f, 0.06f, 0.03f }, c2 = { 1.0f, 0.45f, 0.02f }, c3 = { 1.0f, 0.86f, 0.25f },
              c4 = { 1, 1, 1 };
    t = clamp01(t);
    if (t < 0.30f) return rgb_mix(c0, c1, t / 0.30f);
    if (t < 0.55f) return rgb_mix(c1, c2, (t - 0.30f) / 0.25f);
    if (t < 0.80f) return rgb_mix(c2, c3, (t - 0.55f) / 0.25f);
    return rgb_mix(c3, c4, (t - 0.80f) / 0.20f);
}

/* A square root keeps small signed values visible near the dark middle. */
static Rgb pal_diverge(float t)
{
    const Rgb lo = { 0.25f, 0.60f, 1.00f }, mid = { 0.045f, 0.055f, 0.075f }, hi = { 1.00f, 0.60f, 0.20f };
    t = clamp01(t);
    if (t < 0.5f) return rgb_mix(mid, lo, sqrtf((0.5f - t) * 2.0f));
    return rgb_mix(mid, hi, sqrtf((t - 0.5f) * 2.0f));
}

static float lobe(float x, float mu, float s1, float s2)
{
    float d = (x - mu) / (x < mu ? s1 : s2);
    return expf(-0.5f * d * d);
}

/* CIE 1931 matching functions (Wyman, Sloan and Shirley 2013 fit) to linear
 * sRGB, clipped, weighted so many wavelengths add to white, then gamma 2.2. */
static Rgb pal_spectrum(float t)
{
    float l = 380.0f + 400.0f * clamp01(t);
    float X = 1.056f * lobe(l, 599.8f, 37.9f, 31.0f) + 0.362f * lobe(l, 442.0f, 16.0f, 26.7f) -
              0.065f * lobe(l, 501.1f, 20.4f, 26.2f);
    float Y = 0.821f * lobe(l, 568.8f, 46.9f, 40.5f) + 0.286f * lobe(l, 530.9f, 16.3f, 31.1f);
    float Z = 1.217f * lobe(l, 437.0f, 11.8f, 36.0f) + 0.681f * lobe(l, 459.0f, 26.0f, 13.8f);
    float r = 3.2406f * X - 1.5372f * Y - 0.4986f * Z;
    float g = -0.9689f * X + 1.8758f * Y + 0.0415f * Z;
    float b = 0.0557f * X - 0.2040f * Y + 1.0570f * Z;
    r = fmaxf(r, 0.0f) * 0.618f / 1.86f;
    g = fmaxf(g, 0.0f) * 0.943f / 1.86f;
    b = fmaxf(b, 0.0f) * 1.000f / 1.86f;
    return (Rgb){ powf(clamp01(r), 1.0f / 2.2f), powf(clamp01(g), 1.0f / 2.2f), powf(clamp01(b), 1.0f / 2.2f) };
}

static Rgb pal_stress(float t)
{
    const Rgb g = { 0.30f, 0.80f, 0.38f }, y = { 0.98f, 0.84f, 0.26f }, r = { 0.93f, 0.26f, 0.21f };
    t = clamp01(t);
    return t < 0.5f ? rgb_mix(g, y, t * 2.0f) : rgb_mix(y, r, (t - 0.5f) * 2.0f);
}

static const Rgb MATERIAL[16] = {
    { 0.541f, 0.608f, 0.690f }, /* steel                  */
    { 0.910f, 0.690f, 0.290f }, /* amber                  */
    { 0.361f, 0.812f, 0.902f }, /* cyan                   */
    { 0.898f, 0.451f, 0.373f }, /* coral                  */
    { 0.561f, 0.820f, 0.416f }, /* green                  */
    { 0.640f, 0.870f, 0.930f }, /* glass: pale cyan       */
    { 0.949f, 0.820f, 0.420f }, /* yellow                 */
    { 0.373f, 0.553f, 0.898f }, /* blue                   */
    { 0.898f, 0.561f, 0.722f }, /* pink                   */
    { 0.435f, 0.847f, 0.698f }, /* mint                   */
    { 0.851f, 0.573f, 0.357f }, /* copper                 */
    { 0.659f, 0.722f, 0.784f }, /* silver                 */
    { 0.780f, 0.361f, 0.361f }, /* brick                  */
    { 0.310f, 0.639f, 0.647f }, /* teal                   */
    { 0.847f, 0.816f, 0.722f }, /* sand                   */
    { 0.424f, 0.435f, 0.478f }, /* slate                  */
};

static Rgb palette_rgb(int pal, float v)
{
    if (!isfinite(v)) v = 0.0f;
    switch (pal) {
    case DEMO_PAL_SPEED:    return pal_speed(v);
    case DEMO_PAL_HEAT:     return pal_heat(v);
    case DEMO_PAL_DIVERGE:  return pal_diverge(v);
    case DEMO_PAL_SPECTRUM: return pal_spectrum(v);
    case DEMO_PAL_MATERIAL: {
        float k = floorf(v * 15.0f + 0.5f);
        return MATERIAL[(int)(k < 0.0f ? 0.0f : k > 15.0f ? 15.0f : k)];
    }
    case DEMO_PAL_STRESS:   return pal_stress(v);
    case DEMO_PAL_MONO:     return (Rgb){ clamp01(v), clamp01(v), clamp01(v) };
    default:                return (Rgb){ 1.0f, 0.0f, 1.0f }; /* unknown palette: loud magenta */
    }
}

static Color palette(int pal, float v)
{
    Rgb c = palette_rgb(pal, v);
    return rgbf(c.r, c.g, c.b, 1.0f);
}

/* Style changes how an item is filled; SELECTED also gets an outline later. */
static Color styled(Color c, int style)
{
    if (style == DEMO_STYLE_STATIC) return scale_rgb(c, 0.55f);
    if (style == DEMO_STYLE_GHOST) c.a = (unsigned char)(c.a * 0.4f);
    return c;
}

static int style_of(float s)
{
    int v = (int)s;
    return v < 0 || v > DEMO_STYLE_DASHED ? DEMO_STYLE_NORMAL : v;
}

/* ---- Layers ------------------------------------------------------------------ */

static void draw_points(const DemoLayer *l, const ViewXf *t)
{
    int ring = (l->flags & DEMO_FLAG_RING) != 0;
    int water = (l->flags & DEMO_FLAG_WATER) != 0;
    /* Blob-sized water points (the "Water" look) are drawn at the dot radius. */
    float rscale = 1.0f;
    if (water && g_look_id >= 0 && (int)lroundf(demo_get_param(g_look_id)) != g_look_dots) rscale = DOT_PER_BLOB;
    for (int i = 0; i < l->count; i++) {
        const float *d = l->data + (size_t)i * DEMO_POINT_FLOATS;
        Vector2 p = to_screen(t, d[0], d[1]);
        float r = d[2] * t->s * rscale;
        int style = style_of(d[5]);
        Color c = styled(palette(l->palette, d[4]), style);
        if (r < 1.0f) {
            DrawRectangleV((Vector2){ p.x - 0.5f, p.y - 0.5f }, (Vector2){ 1.0f, 1.0f }, c);
            continue;
        }
        DrawCircleV(p, r, c);
        if (ring && r >= 2.0f) {
            Color dark = scale_rgb(c, 0.35f);
            Vector2 e = { p.x + cosf(d[3]) * r, p.y - sinf(d[3]) * r };
            DrawLineEx(p, e, r > 12.0f ? 2.0f : 1.0f, dark);
            DrawCircleLinesV(p, r, dark);
        }
        if (style == DEMO_STYLE_SELECTED) {
            DrawCircleLinesV(p, r + 1.5f, RAYWHITE);
            DrawCircleLinesV(p, r + 2.5f, RAYWHITE);
        }
    }
}

static void dashed_line(Vector2 a, Vector2 b, float width, Color c)
{
    float dx = b.x - a.x, dy = b.y - a.y;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) return;
    const float on = 9.0f, off = 6.0f;
    for (float s = 0.0f; s < len; s += on + off) {
        float e = s + on < len ? s + on : len;
        Vector2 p0 = { a.x + dx * s / len, a.y + dy * s / len };
        Vector2 p1 = { a.x + dx * e / len, a.y + dy * e / len };
        DrawLineEx(p0, p1, width, c);
    }
}

static void draw_lines(const DemoLayer *l, const ViewXf *t)
{
    for (int i = 0; i < l->count; i++) {
        const float *d = l->data + (size_t)i * DEMO_LINE_FLOATS;
        Vector2 a = to_screen(t, d[0], d[1]), b = to_screen(t, d[2], d[3]);
        float w = d[4] * t->s;
        if (w < 1.0f) w = 1.0f;
        int style = style_of(d[6]);
        Color c = styled(palette(l->palette, d[5]), style);
        if (style == DEMO_STYLE_SELECTED) DrawLineEx(a, b, w + 3.0f, RAYWHITE);
        if (style == DEMO_STYLE_DASHED) dashed_line(a, b, w, c);
        else DrawLineEx(a, b, w, c);
    }
}

static void draw_triangles(const DemoLayer *l, const ViewXf *t)
{
    rlBegin(RL_TRIANGLES);
    for (int i = 0; i < l->count; i++) {
        const float *d = l->data + (size_t)i * DEMO_TRI_FLOATS;
        Vector2 v[3];
        Color c[3];
        for (int k = 0; k < 3; k++) {
            v[k] = to_screen(t, d[k * 4 + 0], d[k * 4 + 1]);
            c[k] = styled(palette(l->palette, d[k * 4 + 2]), style_of(d[k * 4 + 3]));
        }
        /* raylib culls back faces: give it counter-clockwise order on screen. */
        float cross = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[1].y - v[0].y) * (v[2].x - v[0].x);
        int order[3] = { 0, 1, 2 };
        if (cross > 0.0f) {
            order[1] = 2;
            order[2] = 1;
        }
        for (int k = 0; k < 3; k++) {
            int j = order[k];
            rlColor4ub(c[j].r, c[j].g, c[j].b, c[j].a);
            rlVertex2f(v[j].x, v[j].y);
        }
    }
    rlEnd();
    /* Outlines for selected corners. */
    for (int i = 0; i < l->count; i++) {
        const float *d = l->data + (size_t)i * DEMO_TRI_FLOATS;
        int selected = 0;
        for (int k = 0; k < 3; k++) selected |= style_of(d[k * 4 + 3]) == DEMO_STYLE_SELECTED;
        if (!selected) continue;
        for (int k = 0; k < 3; k++) {
            int n = (k + 1) % 3;
            DrawLineEx(to_screen(t, d[k * 4], d[k * 4 + 1]), to_screen(t, d[n * 4], d[n * 4 + 1]), 2.0f, RAYWHITE);
        }
    }
}

static void recolor_field(FieldTex *ft, const DemoLayer *l)
{
    int w = l->width, h = l->height;
    float range = l->vmax - l->vmin;
    int flat = !(fabsf(range) > 1e-30f) || !isfinite(range); /* the page then draws palette 0.5 */
    if (flat) range = 1.0f;
    int mask = (l->flags & DEMO_FLAG_MASK) != 0;
    int shaded = (l->flags & DEMO_FLAG_SHADED) != 0;
    Color on = palette(l->palette, 1.0f);
    /* The page's lighting: slope in palette units per cell, lit from the upper
     * left; a flat surface keeps exactly its palette colour. */
    const float lx = -0.45f, ly = 0.55f, lz = 0.70f;
    const float ln = 1.0f / sqrtf(lx * lx + ly * ly + lz * lz);
    float k = 2.5f / fmaxf(fabsf(range), 1e-30f);
    for (int j = 0; j < h; j++) {
        const float *row = l->data + (size_t)j * (size_t)w;
        Color *out = ft->pixels + (size_t)(h - 1 - j) * (size_t)w; /* row 0 is at the bottom */
        for (int i = 0; i < w; i++) {
            float v = row[i];
            if (mask) {
                out[i] = v > 0.5f ? on : (Color){ 0, 0, 0, 0 };
                continue;
            }
            Rgb c = palette_rgb(l->palette, flat ? 0.5f : (v - l->vmin) / range);
            if (shaded) {
                float left = row[i > 0 ? i - 1 : i], right = row[i + 1 < w ? i + 1 : i];
                float down = j > 0 ? l->data[(size_t)(j - 1) * (size_t)w + (size_t)i] : v;
                float up = j + 1 < h ? l->data[(size_t)(j + 1) * (size_t)w + (size_t)i] : v;
                float hx = (right - left) * k, hy = (up - down) * k;
                float nn = 1.0f / sqrtf(hx * hx + hy * hy + 1.0f);
                float lit = (-hx * lx - hy * ly + lz) * nn * ln - lz * ln;
                float add = 0.30f * fmaxf(lit, 0.0f);
                c.r = c.r * (1.0f + 1.6f * lit) + add;
                c.g = c.g * (1.0f + 1.6f * lit) + add;
                c.b = c.b * (1.0f + 1.6f * lit) + add;
            }
            out[i] = rgbf(c.r, c.g, c.b, 1.0f);
        }
    }
    UpdateTexture(ft->tex, ft->pixels);
}

static void draw_field(int slot, const DemoLayer *l, const ViewXf *t, int changed)
{
    FieldTex *ft = &g_fields[slot];
    int fresh = 0;
    if (ft->w != l->width || ft->h != l->height || ft->tex.id == 0) {
        if (ft->tex.id) UnloadTexture(ft->tex);
        free(ft->pixels);
        ft->pixels = calloc((size_t)l->width * (size_t)l->height, sizeof(Color));
        if (!ft->pixels) {
            ft->w = ft->h = 0;
            ft->tex.id = 0;
            return;
        }
        Image img = { ft->pixels, l->width, l->height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
        ft->tex = LoadTextureFromImage(img);
        ft->w = l->width;
        ft->h = l->height;
        ft->smooth = -1;
        fresh = 1;
    }
    int smooth = (l->flags & DEMO_FLAG_SMOOTH) != 0;
    if (smooth != ft->smooth) {
        SetTextureFilter(ft->tex, smooth ? TEXTURE_FILTER_BILINEAR : TEXTURE_FILTER_POINT);
        ft->smooth = smooth;
    }
    if (changed || fresh) recolor_field(ft, l);
    Vector2 a = to_screen(t, l->x0, l->y1), b = to_screen(t, l->x1, l->y0);
    Rectangle src = { 0.0f, 0.0f, (float)l->width, (float)l->height };
    Rectangle dst = { a.x, a.y, b.x - a.x, b.y - a.y };
    DrawTexturePro(ft->tex, src, dst, (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
}

static void draw_frame(const DemoFrame *f, const ViewXf *t)
{
    int lc = f->layer_count < 0 ? 0 : f->layer_count > DEMO_MAX_LAYERS ? DEMO_MAX_LAYERS : f->layer_count;
    for (int i = 0; i < lc; i++) {
        const DemoLayer *l = &f->layers[i];
        if (l->count <= 0 || !l->data) continue;
        /* Solids only feed the page's water surface shader; never drawn directly. */
        if (l->kind == DEMO_POINTS && (l->flags & DEMO_FLAG_SOLID) && !(l->flags & DEMO_FLAG_WATER)) continue;
        int additive = (l->flags & DEMO_FLAG_ADDITIVE) != 0;
        if (additive) BeginBlendMode(BLEND_ADDITIVE);
        switch (l->kind) {
        case DEMO_POINTS:    draw_points(l, t); break;
        case DEMO_LINES:     draw_lines(l, t); break;
        case DEMO_TRIANGLES: draw_triangles(l, t); break;
        case DEMO_FIELD:
            if (l->width > 0 && l->height > 0 && (long)l->width * l->height == l->count) draw_field(i, l, t, f->changed);
            break;
        default: break;
        }
        if (additive) EndBlendMode();
    }
}

/* ---- Charts (version 2) ------------------------------------------------------------ */

#define CHART_W     320
#define CHART_H     160
#define CHART_GAP   8
#define CHART_FONT  14

/* The range of one axis (0 = x, 1 = y): the frame's, or fitted to the data. */
static void chart_range(const DemoChart *c, int axis, float *lo, float *hi)
{
    float a = axis ? c->y0 : c->x0, b = axis ? c->y1 : c->x1;
    if (isfinite(a) && isfinite(b) && b > a) {
        *lo = a;
        *hi = b;
        return;
    }
    float mn = INFINITY, mx = -INFINITY;
    int sc = c->series_count < 0 ? 0 : c->series_count > DEMO_MAX_SERIES ? DEMO_MAX_SERIES : c->series_count;
    for (int s = 0; s < sc; s++) {
        const DemoSeries *sr = &c->series[s];
        if (!sr->data || sr->count <= 0 || sr->count > DEMO_MAX_CHART_POINTS) continue;
        for (int i = 0; i < sr->count; i++) {
            float v = sr->data[2 * i + axis];
            if (!isfinite(v)) continue;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    }
    if (!(mn <= mx)) {
        mn = 0.0f;
        mx = 1.0f;
    }
    float pad = fmaxf(fabsf(mn), fabsf(mx)) * 0.05f;
    if (!(pad > 0.0f)) pad = 0.5f;
    if (mx - mn <= pad * 1e-3f) { /* flat data: centre it */
        mn -= pad;
        mx += pad;
    } else if (axis == 1) { /* a little headroom above and below */
        float span = mx - mn;
        mn -= span * 0.05f;
        mx += span * 0.05f;
    }
    *lo = mn;
    *hi = mx;
}

/* One segment of a dashed polyline; `phase` carries the pattern on. */
static void dashed_step(Vector2 a, Vector2 b, float *phase, float width, Color c)
{
    const float on = 6.0f, period = 10.0f;
    float dx = b.x - a.x, dy = b.y - a.y;
    float len = sqrtf(dx * dx + dy * dy);
    if (!(len > 1e-4f)) return;
    float s = 0.0f;
    while (s < len) {
        float ph = fmodf(*phase + s, period);
        float e = s + (ph < on ? on - ph : period - ph);
        if (!(e > s + 1e-3f)) e = s + 0.5f;
        if (e > len) e = len;
        if (ph < on)
            DrawLineEx((Vector2){ a.x + dx * s / len, a.y + dy * s / len },
                       (Vector2){ a.x + dx * e / len, a.y + dy * e / len }, width, c);
        s = e;
    }
    *phase = fmodf(*phase + len, period);
}

static void draw_chart(const DemoChart *c, const InfoChart *ic, int x, int y)
{
    static const Color series_color[DEMO_MAX_SERIES] = { { 102, 191, 255, 255 }, { 255, 170, 70, 255 } };
    char text[96];
    DrawRectangle(x, y, CHART_W, CHART_H, Fade(BLACK, 0.62f));
    draw_text(ic->title, x + 8, y + 5, CHART_FONT + 2, RAYWHITE);

    /* Plot area, with room for numbers on the left and labels below. */
    const int px = x + 58, py = y + 28, pw = CHART_W - 58 - 10, ph = CHART_H - 28 - 34;
    float x0, x1, y0, y1;
    chart_range(c, 0, &x0, &x1);
    chart_range(c, 1, &y0, &y1);
    DrawRectangleLines(px, py, pw, ph, Fade(LIGHTGRAY, 0.5f));
    snprintf(text, sizeof text, "%.4g", (double)y1);
    draw_text(text, px - 6 - measure_text(text, CHART_FONT - 2), py, CHART_FONT - 2, LIGHTGRAY);
    snprintf(text, sizeof text, "%.4g", (double)y0);
    draw_text(text, px - 6 - measure_text(text, CHART_FONT - 2), py + ph - (CHART_FONT - 2), CHART_FONT - 2, LIGHTGRAY);
    snprintf(text, sizeof text, "%.4g", (double)x0);
    draw_text(text, px, py + ph + 3, CHART_FONT - 2, LIGHTGRAY);
    snprintf(text, sizeof text, "%.4g", (double)x1);
    draw_text(text, px + pw - measure_text(text, CHART_FONT - 2), py + ph + 3, CHART_FONT - 2, LIGHTGRAY);
    if (ic->x[0]) draw_text(ic->x, px + (pw - measure_text(ic->x, CHART_FONT - 2)) / 2, py + ph + 3, CHART_FONT - 2, GRAY);
    if (ic->y[0]) draw_text(ic->y, x + CHART_W - 10 - measure_text(ic->y, CHART_FONT - 2), y + 7, CHART_FONT - 2, GRAY);

    /* Legend under the axis: one swatch and name per series. */
    int sc = c->series_count < 0 ? 0 : c->series_count > DEMO_MAX_SERIES ? DEMO_MAX_SERIES : c->series_count;
    int lx = px;
    for (int s = 0; s < sc && s < ic->series_count; s++) {
        int ly = y + CHART_H - 13;
        DrawRectangle(lx, ly + 4, 12, 3, series_color[s]);
        draw_text(ic->series[s], lx + 16, ly, CHART_FONT - 3, LIGHTGRAY);
        lx += 16 + measure_text(ic->series[s], CHART_FONT - 3) + 14;
    }

    float sx = (float)pw / (x1 - x0), sy = (float)ph / (y1 - y0);
    if (!isfinite(sx) || !isfinite(sy)) return;
    BeginScissorMode(px, py, pw, ph);
    for (int s = 0; s < sc; s++) {
        const DemoSeries *sr = &c->series[s];
        if (!sr->data || sr->count <= 0 || sr->count > DEMO_MAX_CHART_POINTS) continue;
        float phase = 0.0f;
        Vector2 prev = { 0.0f, 0.0f };
        int have = 0;
        for (int i = 0; i < sr->count; i++) {
            float vx = sr->data[2 * i], vy = sr->data[2 * i + 1];
            if (!isfinite(vx) || !isfinite(vy)) {
                have = 0;
                continue;
            }
            Vector2 p = { (float)px + (vx - x0) * sx, (float)(py + ph) - (vy - y0) * sy };
            if (sr->count == 1) DrawCircleV(p, 2.5f, series_color[s]);
            if (have) {
                if (s == 1) dashed_step(prev, p, &phase, 2.0f, series_color[s]);
                else DrawLineEx(prev, p, 2.0f, series_color[s]);
            }
            prev = p;
            have = 1;
        }
    }
    EndScissorMode();
}

/* Stacked from the lower right corner upwards. */
static void draw_charts(const DemoFrame *f, int sw, int sh)
{
    int cc = f->chart_count < 0 ? 0 : f->chart_count > DEMO_MAX_CHARTS ? DEMO_MAX_CHARTS : f->chart_count;
    int y = sh - 10 - CHART_H;
    for (int i = 0; i < cc; i++) {
        const DemoChart *c = &f->charts[i];
        if (c->kind != DEMO_CHART_LINE || c->info < 0 || c->info >= g_info.chart_count) continue;
        draw_chart(c, &g_info.charts[c->info], sw - 10 - CHART_W, y);
        y -= CHART_H + CHART_GAP;
    }
}

/* ---- Controls ------------------------------------------------------------------- */

static void load_scene(int index)
{
    if (g_info.scene_count == 0) return;
    if (index < 0 || index >= g_info.scene_count) index = 0;
    if (demo_init(g_seed, g_info.scenes[index].id) == 1) g_scene = index;
    else fprintf(stderr, "viewer: demo_init(%u, %d) failed\n", (unsigned)g_seed, g_info.scenes[index].id);
    g_speed_sim = g_speed_real = 0.0;
}

static void change_param(int index, int steps)
{
    if (index < 0 || index >= g_info.param_count) return;
    const InfoParam *p = &g_info.params[index];
    float v = demo_get_param(p->id);
    if (!isfinite(v)) v = (float)p->def;
    v += (float)(steps * p->step);
    if (v < (float)p->min) v = (float)p->min;
    if (v > (float)p->max) v = (float)p->max;
    demo_set_param(p->id, v);
    if (p->restart) load_scene(g_scene); /* applied by the next demo_init */
}

static void cycle_tool(int dir)
{
    if (g_info.tool_param < 0) return;
    const InfoParam *p = info_param_by_id(&g_info, g_info.tool_param);
    if (!p || p->option_count <= 0) return;
    int v = (int)lroundf(demo_get_param(p->id));
    v = ((v + dir) % p->option_count + p->option_count) % p->option_count;
    demo_set_param(p->id, (float)v);
}

static int g_last_buttons;
static Vector2 g_last_mouse = { -1.0f, -1.0f };

/* Mouse to demo_pointer, in world units through the letterboxed view. A
 * press and release within one frame is sent as two events, so taps count. */
static void send_pointer(const ViewXf *t)
{
    Vector2 m = GetMousePosition();
    float x, y;
    to_world(t, m, &x, &y);
    int left = IsMouseButtonDown(MOUSE_BUTTON_LEFT), right = IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
    int buttons = left ? DEMO_BUTTON_PRIMARY : right ? DEMO_BUTTON_SECONDARY : DEMO_BUTTON_NONE;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !left) demo_pointer(0, x, y, DEMO_BUTTON_PRIMARY);
    else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !right && !left) demo_pointer(0, x, y, DEMO_BUTTON_SECONDARY);
    if (buttons != g_last_buttons || m.x != g_last_mouse.x || m.y != g_last_mouse.y) demo_pointer(0, x, y, buttons);
    g_last_buttons = buttons;
    g_last_mouse = m;
}

static void handle_keys(void)
{
    int shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    if (IsKeyPressed(KEY_SPACE)) g_paused = !g_paused;
    if (IsKeyPressed(KEY_R)) load_scene(g_scene);
    if (IsKeyPressed(KEY_H)) g_hide_text = !g_hide_text;
    for (int k = 0; k < 9; k++)
        if (IsKeyPressed(KEY_ONE + k) && k < g_info.scene_count) load_scene(k);
    if (IsKeyPressed(KEY_TAB)) cycle_tool(shift ? -1 : 1);
    for (int k = 0; k < 8; k++)
        if (IsKeyPressed(KEY_F1 + k) && k < g_info.action_count) demo_action(g_info.actions[k].id);
    if (IsKeyPressed(KEY_PERIOD) && g_paused) demo_advance(1.0f / 60.0f, 0.0f);
    if (g_info.param_count > 0) {
        if (IsKeyPressed(KEY_UP) || IsKeyPressedRepeat(KEY_UP))
            g_selected = (g_selected + g_info.param_count - 1) % g_info.param_count;
        if (IsKeyPressed(KEY_DOWN) || IsKeyPressedRepeat(KEY_DOWN)) g_selected = (g_selected + 1) % g_info.param_count;
        int steps = shift ? 10 : 1;
        if (IsKeyPressed(KEY_LEFT) || IsKeyPressedRepeat(KEY_LEFT)) change_param(g_selected, -steps);
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressedRepeat(KEY_RIGHT)) change_param(g_selected, steps);
    }
}

/* ---- Text ------------------------------------------------------------------------ */

static int decimals_for(double step)
{
    if (!(step > 0.0) || step >= 1.0) return 0;
    int d = (int)ceil(-log10(step) - 1e-9);
    return d < 0 ? 0 : d > 4 ? 4 : d;
}

static void param_text(const InfoParam *p, char *buf, size_t n)
{
    float v = demo_get_param(p->id);
    if (p->kind == INFO_CHOICE) {
        int k = (int)lroundf(v);
        snprintf(buf, n, "%s: %s", p->name, k >= 0 && k < p->option_count ? p->options[k] : "?");
    } else if (p->kind == INFO_TOGGLE) {
        snprintf(buf, n, "%s: %s", p->name, v > 0.5f ? "on" : "off");
    } else {
        snprintf(buf, n, "%s: %.*f%s%s%s", p->name, decimals_for(p->step), (double)v, p->unit[0] ? " " : "", p->unit,
                 p->restart ? "  (restarts)" : "");
    }
}

static void draw_text_panel(const DemoFrame *f)
{
    char line[256];
    int x = 12, y = 10;
    int rows = 4 + g_info.param_count + (f ? f->metric_count : 0) + (g_info.action_count ? 1 : 0) + 2;
    DrawRectangle(4, 4, 470, rows * LINE + 12, Fade(BLACK, 0.55f));

    snprintf(line, sizeof line, "%s  -  %s (%d/%d)%s", g_info.name[0] ? g_info.name : DEMO_RESULT_NAME,
             g_info.scene_count ? g_info.scenes[g_scene].name : "?", g_scene + 1, g_info.scene_count,
             g_paused ? "   PAUSED" : "");
    draw_text(line, x, y, FONT + 2, RAYWHITE);
    y += LINE + 4;
    snprintf(line, sizeof line, "%d fps   speed %.2fx   sim %.1f s   [%s]", GetFPS(), (double)g_speed,
             f ? (double)f->sim_time : 0.0, DEMO_RESULT_NAME);
    draw_text(line, x, y, FONT, LIGHTGRAY);
    y += LINE + 4;

    for (int i = 0; i < g_info.param_count; i++) {
        char text[200];
        param_text(&g_info.params[i], text, sizeof text);
        snprintf(line, sizeof line, "%s %s", i == g_selected ? ">" : " ", text);
        draw_text(line, x, y, FONT, i == g_selected ? YELLOW : RAYWHITE);
        y += LINE;
    }
    if (f) {
        int mc = f->metric_count < 0 ? 0 : f->metric_count > g_info.metric_count ? g_info.metric_count : f->metric_count;
        /* Hash metrics (unit "hash", shared/demo.h) are 16-bit pieces of one
         * integer, least significant first: shown joined, in hex. */
        unsigned long long hash = 0;
        int pieces = 0;
        for (int i = 0; i < mc; i++) {
            if (g_info.metrics[i].hash) {
                float v = f->metrics[i];
                unsigned piece = v >= 0.0f && v <= 65535.0f ? (unsigned)v : 0u;
                if (pieces < 4) hash |= (unsigned long long)piece << (16 * pieces);
                pieces++;
                continue;
            }
            snprintf(line, sizeof line, "  %s: %.4g %s", g_info.metrics[i].name, (double)f->metrics[i],
                     g_info.metrics[i].unit);
            draw_text(line, x, y, FONT, SKYBLUE);
            y += LINE;
        }
        if (pieces) {
            snprintf(line, sizeof line, "  State hash: %0*llx", (pieces > 4 ? 4 : pieces) * 4, hash);
            draw_text(line, x, y, FONT, SKYBLUE);
            y += LINE;
        }
    }
    if (g_info.action_count) {
        int len = 0;
        line[0] = '\0';
        for (int i = 0; i < g_info.action_count && i < 8 && len < (int)sizeof line - 40; i++)
            len += snprintf(line + len, sizeof line - (size_t)len, "F%d %s  ", i + 1, g_info.actions[i].name);
        draw_text(line, x, y, FONT, LIGHTGRAY);
        y += LINE;
    }
    draw_text("Space pause  R reset  1-9 scenes  Tab tool  . step", x, y + 4, FONT - 2, GRAY);
    draw_text("Up/Down pick  Left/Right change (Shift x10)  H hide", x, y + 4 + LINE - 2, FONT - 2, GRAY);
}

/* ---- Main ---------------------------------------------------------------------------- */

static void info_warning(const char *msg, void *ctx)
{
    (void)ctx;
    fprintf(stderr, "viewer: demo_info: %s\n", msg);
}

/* A synthetic drag for --shot --drag: across the middle of the view, from
 * 30% to 70% of its width, during frames [frames/4, frames/2]; then release. */
static void shot_drag(int frame, int frames, const float view[4])
{
    int start = frames / 4, end = frames / 2;
    if (frame < start || frame > end + 1 || end <= start) return;
    float t = (float)(frame - start) / (float)(end - start);
    if (t > 1.0f) t = 1.0f;
    float x = view[0] + (view[2] - view[0]) * (0.3f + 0.4f * t);
    float y = view[1] + (view[3] - view[1]) * (0.45f + 0.1f * t);
    demo_pointer(0, x, y, frame <= end ? DEMO_BUTTON_PRIMARY : DEMO_BUTTON_NONE);
}

int main(int argc, char **argv)
{
    int start_scene = 0;
    const char *shot_file = NULL;
    int shot_frames = 0, shot_with_drag = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--scene") == 0 && i + 1 < argc) start_scene = atoi(argv[++i]);
        else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) g_seed = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--paused") == 0) g_paused = 1;
        else if (strcmp(argv[i], "--shot") == 0 && i + 2 < argc) {
            shot_file = argv[++i];
            shot_frames = atoi(argv[++i]);
            if (shot_frames < 1) shot_frames = 1;
        } else if (strcmp(argv[i], "--drag") == 0) shot_with_drag = 1;
        else {
            fprintf(stderr, "usage: %s [--scene INDEX] [--seed N] [--paused] [--shot FILE FRAMES [--drag]]\n", argv[0]);
            return 2;
        }
    }

    if (demo_abi() != DEMO_ABI) {
        fprintf(stderr, "viewer: the demo speaks interface version %d; this viewer knows %d\n", demo_abi(), DEMO_ABI);
        return 1;
    }
    if (info_read(demo_info(), &g_info, info_warning, NULL) < 0 || g_info.scene_count == 0) {
        fprintf(stderr, "viewer: demo_info() has no usable scenes\n");
        return 1;
    }

    for (int i = 0; i < g_info.param_count; i++) {
        const InfoParam *p = &g_info.params[i];
        char lower[64];
        size_t n = 0;
        for (; p->name[n] && n + 1 < sizeof lower; n++)
            lower[n] = (char)((p->name[n] >= 'A' && p->name[n] <= 'Z') ? p->name[n] + 32 : p->name[n]);
        lower[n] = '\0';
        if (p->kind != INFO_CHOICE || strcmp(lower, "look") != 0) continue;
        for (int k = 0; k < p->option_count; k++)
            if (strstr(p->options[k], "Dots") || strstr(p->options[k], "dots")) {
                g_look_id = p->id;
                g_look_dots = k;
            }
    }

    char title[160];
    snprintf(title, sizeof title, "%s - Physics_Visualisation (%s)", g_info.name[0] ? g_info.name : DEMO_RESULT_NAME,
             DEMO_RESULT_NAME);
    SetTraceLogLevel(LOG_WARNING);
    /* A shot needs no vsync: it draws as fast as it can, then exits. */
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | (shot_file ? 0 : FLAG_VSYNC_HINT));
    InitWindow(1280, 800, title);
    if (!IsWindowReady()) {
        fprintf(stderr, "viewer: could not open a window\n");
        return 1;
    }
    SetWindowMinSize(480, 320);
    load_text_font();
    SetTargetFPS(shot_file ? 0 : 240); /* a ceiling in case vsync is not available */
    int frame_no = 0, status = 0;

    /* A shot draws into this fixed-size image instead of the window. */
    RenderTexture2D shot_target = { 0 };
    if (shot_file) {
        shot_target = LoadRenderTexture(SHOT_W, SHOT_H);
        if (shot_target.id == 0) {
            fprintf(stderr, "viewer: could not make a %d x %d render target\n", SHOT_W, SHOT_H);
            unload_text_font();
            CloseWindow();
            return 1;
        }
    }
    const int fixed_size = shot_file != NULL;

    load_scene(start_scene);
    const Color background = { 12, 14, 20, 255 }, world_bg = { 22, 25, 34, 255 };
    /* The last frame's view maps the mouse; until the first frame, the info's world. */
    float view[4] = { (float)g_info.world[0], (float)g_info.world[1], (float)g_info.world[2], (float)g_info.world[3] };

    while (!WindowShouldClose()) {
        int cw = fixed_size ? SHOT_W : GetScreenWidth(), ch = fixed_size ? SHOT_H : GetScreenHeight();
        ViewXf t = make_view(view, cw, ch);

        float dt = GetFrameTime();
        float budget = FRAME_BUDGET_MS;
        if (shot_file) {
            if (shot_with_drag) shot_drag(frame_no, shot_frames, view);
            dt = 1.0f / 60.0f;
            budget = 0.0f; /* no limit: every frame simulates its full step */
        } else {
            handle_keys();
            send_pointer(&t);
        }

        if (!g_paused) {
            float sim = demo_advance(dt, budget);
            g_speed_sim += sim;
            g_speed_real += dt;
            if (g_speed_real >= 1.0) {
                g_speed = (float)(g_speed_sim / g_speed_real);
                g_speed_sim = g_speed_real = 0.0;
            }
        }

        /* One demo_frame per drawn frame, so its "changed" flag means what it says. */
        const DemoFrame *f = demo_frame();
        if (f && f->view[2] > f->view[0] && f->view[3] > f->view[1]) {
            memcpy(view, f->view, sizeof view);
            t = make_view(view, cw, ch);
        }

        BeginDrawing();
        if (fixed_size) BeginTextureMode(shot_target);
        ClearBackground(background);
        DrawRectangleV((Vector2){ t.ox, t.oy }, (Vector2){ t.w, t.h }, world_bg);
        if (f) {
            BeginScissorMode((int)t.ox, (int)t.oy, (int)ceilf(t.w), (int)ceilf(t.h));
            draw_frame(f, &t);
            EndScissorMode();
        }
        if (!g_hide_text) {
            draw_text_panel(f);
            if (f) draw_charts(f, cw, ch);
        }
        if (fixed_size) {
            EndTextureMode();
            /* Show the image in the window too, scaled to fit (render textures are upside down). */
            ClearBackground(background);
            float k = fminf((float)GetScreenWidth() / SHOT_W, (float)GetScreenHeight() / SHOT_H);
            DrawTexturePro(shot_target.texture, (Rectangle){ 0, 0, SHOT_W, -SHOT_H },
                           (Rectangle){ 0, 0, SHOT_W * k, SHOT_H * k }, (Vector2){ 0, 0 }, 0.0f, WHITE);
        }
        EndDrawing();
        if (shot_file && ++frame_no >= shot_frames) {
            Image img = LoadImageFromTexture(shot_target.texture);
            ImageFlipVertical(&img);
            if (!img.data || !ExportImage(img, shot_file)) {
                fprintf(stderr, "viewer: could not save %s\n", shot_file);
                status = 1;
            } else {
                printf("viewer: saved %s (%d x %d, %d frames, sim %.2f s)\n", shot_file, img.width, img.height,
                       frame_no, f ? (double)f->sim_time : 0.0);
            }
            UnloadImage(img);
            break;
        }
    }
    if (shot_target.id) UnloadRenderTexture(shot_target);
    unload_text_font();

    for (int i = 0; i < DEMO_MAX_LAYERS; i++) {
        if (g_fields[i].tex.id) UnloadTexture(g_fields[i].tex);
        free(g_fields[i].pixels);
    }
    CloseWindow();
    return status;
}
