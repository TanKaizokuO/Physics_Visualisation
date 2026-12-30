/* iface_test.c: the generic interface test (SPEC 5.3 and 12.1), linked with
 * any one demo. It checks the demo against the rules in shared/demo.h:
 *
 *   - demo_abi() and the demo_info() JSON: every documented field and type;
 *   - parameters before demo_init: defaults, read-back, clamping, NaN and
 *     unknown ids ignored, choices and toggles whole numbers;
 *   - every scene loads, twice in a row, and the same seed and scene give the
 *     same first frame; unknown scenes are refused;
 *   - demo_advance: the 1/30 s cap, 0, negative and NaN input, and that the
 *     simulated time adds up (TIME-1..3);
 *   - every parameter value and every action, in every scene;
 *   - thousands of frames of seeded random pointer input, parameter changes
 *     and actions, in every scene with every tool;
 *   - every frame: finite floats, valid kinds, palettes, flags and styles,
 *     sane counts, field sizes, data pointers, at most 8 layers; charts
 *     (version 2): at most 4, known kind, an index into the info's "charts",
 *     at most 2 series and no more than the info names, finite points;
 *     hash metrics whole numbers 0..65535;
 *   - the info's optional version 2 keys (charts, equations, overlays,
 *     autoplay), and the autoplay keyframes played through demo_pointer;
 *   - natively, no allocation after demo_init (MEM-2): the Makefile links
 *     with -Wl,--wrap=malloc,... and the wrappers below count the calls.
 *
 * Usage: iface-<build> [--frames N] [--seed S] [--quiet]
 * Exit code 0 if every check passed, 1 otherwise. Warnings do not fail. */
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "demo.h"
#include "info_reader.h"
#include "json_mini.h"
#include "rng.h"

#ifndef DEMO_NAME
#define DEMO_NAME ""
#endif
#ifndef DEMO_RESULT_NAME
#define DEMO_RESULT_NAME DEMO_NAME
#endif

#if defined(__GNUC__)
#define IFACE_PRINTF(a, b) __attribute__((format(printf, a, b)))
#else
#define IFACE_PRINTF(a, b)
#endif

/* ---- Counting checks ---------------------------------------------------------- */

#define MAX_PRINTED_FAILURES 60
#define MAX_PRINTED_WARNINGS 30

static long g_checks;
static long g_failures;
static long g_warnings;
static int  g_quiet;

static IFACE_PRINTF(1, 2) void fail(const char *fmt, ...)
{
    g_failures++;
    if (g_failures > MAX_PRINTED_FAILURES) {
        if (g_failures == MAX_PRINTED_FAILURES + 1) printf("FAIL (more failures follow; not printed)\n");
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    printf("FAIL ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    fflush(stdout);
}

static IFACE_PRINTF(1, 2) void warn(const char *fmt, ...)
{
    g_warnings++;
    if (g_warnings > MAX_PRINTED_WARNINGS) return;
    va_list ap;
    va_start(ap, fmt);
    printf("warn ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    fflush(stdout);
}

static IFACE_PRINTF(1, 2) void note(const char *fmt, ...)
{
    if (g_quiet) return;
    va_list ap;
    va_start(ap, fmt);
    printf("     ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    fflush(stdout);
}

#define CHECK(cond, ...)                \
    do {                                \
        g_checks++;                     \
        if (!(cond)) fail(__VA_ARGS__); \
    } while (0)

/* ---- Allocation counting (MEM-2), native only ------------------------------------ */

#if !defined(__EMSCRIPTEN__) && !defined(IFACE_NO_WRAP)
#define IFACE_COUNT_ALLOC 1
#else
#define IFACE_COUNT_ALLOC 0
#endif

static volatile int         g_armed;          /* count allocations now      */
static const char *volatile g_call = "setup"; /* demo function being called */

#if IFACE_COUNT_ALLOC
static volatile long        g_alloc_calls;
static long                 g_alloc_reported;
static const char *volatile g_first_fn;       /* first counted allocation   */
static const char *volatile g_first_call;
static volatile size_t      g_first_size;

static void note_alloc(const char *fn, size_t size)
{
    if (!g_armed) return;
    if (g_alloc_calls++ == 0) {
        g_first_fn = fn;
        g_first_call = g_call;
        g_first_size = size;
    }
}

void *__real_malloc(size_t size);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *p, size_t size);
void  __real_free(void *p);
void *__real_aligned_alloc(size_t align, size_t size);
int   __real_posix_memalign(void **p, size_t align, size_t size);

void *__wrap_malloc(size_t size);
void *__wrap_calloc(size_t n, size_t size);
void *__wrap_realloc(void *p, size_t size);
void  __wrap_free(void *p);
void *__wrap_aligned_alloc(size_t align, size_t size);
int   __wrap_posix_memalign(void **p, size_t align, size_t size);

void *__wrap_malloc(size_t size)
{
    note_alloc("malloc", size);
    return __real_malloc(size);
}
void *__wrap_calloc(size_t n, size_t size)
{
    note_alloc("calloc", n * size);
    return __real_calloc(n, size);
}
void *__wrap_realloc(void *p, size_t size)
{
    note_alloc("realloc", size);
    return __real_realloc(p, size);
}
void __wrap_free(void *p)
{
    if (p) note_alloc("free", 0);
    __real_free(p);
}
void *__wrap_aligned_alloc(size_t align, size_t size)
{
    note_alloc("aligned_alloc", size);
    return __real_aligned_alloc(align, size);
}
int __wrap_posix_memalign(void **p, size_t align, size_t size)
{
    note_alloc("posix_memalign", size);
    return __real_posix_memalign(p, align, size);
}
#endif

/* Allocation is allowed before the first demo_init and inside every
 * demo_init; anywhere else it is counted, and reported per phase. */
static void alloc_check(const char *phase)
{
#if IFACE_COUNT_ALLOC
    g_checks++;
    if (g_alloc_calls > g_alloc_reported) {
        fail("%s: %ld allocation calls after demo_init (MEM-2); the first was %s(%zu bytes) inside %s", phase,
             g_alloc_calls - g_alloc_reported, g_first_fn ? g_first_fn : "?", (size_t)g_first_size,
             g_first_call ? g_first_call : "?");
        g_alloc_reported = g_alloc_calls;
    }
#else
    (void)phase;
    (void)g_armed;
    (void)g_call;
#endif
}

/* ---- The demo, called through wrappers that track the allocation phase -------------- */

static int g_inited;

static int t_init(uint32_t seed, int scene)
{
    g_armed = 0;
    g_call = "demo_init";
    int r = demo_init(seed, scene);
    if (r == 1) g_inited = 1;
    g_call = "test";
    g_armed = g_inited;
    return r;
}

static float t_advance(float seconds, float budget)
{
    g_call = "demo_advance";
    float r = demo_advance(seconds, budget);
    g_call = "test";
    return r;
}

static void t_pointer(int id, float x, float y, int buttons)
{
    g_call = "demo_pointer";
    demo_pointer(id, x, y, buttons);
    g_call = "test";
}

static void t_set(int id, float v)
{
    g_call = "demo_set_param";
    demo_set_param(id, v);
    g_call = "test";
}

static float t_get(int id)
{
    g_call = "demo_get_param";
    float v = demo_get_param(id);
    g_call = "test";
    return v;
}

static void t_action(int id)
{
    g_call = "demo_action";
    demo_action(id);
    g_call = "test";
}

static const DemoFrame *t_frame(void)
{
    g_call = "demo_frame";
    const DemoFrame *f = demo_frame();
    g_call = "test";
    return f;
}

static const char *t_info(void)
{
    g_call = "demo_info";
    const char *s = demo_info();
    g_call = "test";
    return s;
}

/* ---- Info ------------------------------------------------------------------------- */

static DemoInfo g_info;
static uint32_t g_seed = 20261230u;
static int      g_frames_total = 3000;

static void info_problem(const char *msg, void *ctx)
{
    (void)ctx;
    fail("%s", msg);
}

static const char *scene_name(int index)
{
    return g_info.scenes[index].name[0] ? g_info.scenes[index].name : "?";
}

/* ---- Frames --------------------------------------------------------------------------- */

#define MAX_ITEMS (1L << 21) /* points, lines or triangles in one layer */
#define MAX_CELLS (1L << 22) /* cells in one field layer                 */

static int floats_per_item(int kind)
{
    switch (kind) {
    case DEMO_POINTS:    return DEMO_POINT_FLOATS;
    case DEMO_LINES:     return DEMO_LINE_FLOATS;
    case DEMO_TRIANGLES: return DEMO_TRI_FLOATS;
    case DEMO_FIELD:     return 1;
    default:             return 0;
    }
}

static int  frame_problems; /* problems in the frame being checked        */
static int  frame_printed;  /* frame problems printed in the current phase */
static long g_value_warned;

static IFACE_PRINTF(2, 3) void frame_fail(const char *where, const char *fmt, ...)
{
    frame_problems++;
    g_failures++;
    if (frame_printed >= 4 || g_failures > MAX_PRINTED_FAILURES) return;
    frame_printed++;
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    printf("FAIL %s: %s\n", where, msg);
    fflush(stdout);
}

static int is_style(float s) { return s == floorf(s) && s >= 0.0f && s <= (float)DEMO_STYLE_DASHED; }

static void check_value(const char *where, int layer, float v)
{
    if (v >= -1e-3f && v <= 1.0f + 1e-3f) return;
    if (g_value_warned++ < 3) warn("%s: layer %d has value %g outside 0..1 (the palette clamps it)", where, layer, v);
}

/* Checks one layer's items after its header passed. */
static void check_items(const DemoLayer *l, int li, const char *where)
{
    int fpi = floats_per_item(l->kind);
    long n = (long)l->count * fpi;
    for (long k = 0; k < n; k++) {
        if (!isfinite(l->data[k])) {
            frame_fail(where, "layer %d (kind %d) item %ld float %ld is %g", li, (int)l->kind, k / fpi, k % fpi,
                       l->data[k]);
            return;
        }
    }
    for (long i = 0; i < l->count; i++) {
        const float *d = l->data + i * fpi;
        if (l->kind == DEMO_POINTS) {
            if (d[2] < 0.0f) {
                frame_fail(where, "points layer %d item %ld: radius %g < 0", li, i, d[2]);
                return;
            }
            if (!is_style(d[5])) {
                frame_fail(where, "points layer %d item %ld: style %g is not a whole number 0..4", li, i, d[5]);
                return;
            }
            check_value(where, li, d[4]);
        } else if (l->kind == DEMO_LINES) {
            if (d[4] < 0.0f) {
                frame_fail(where, "lines layer %d item %ld: width %g < 0", li, i, d[4]);
                return;
            }
            if (!is_style(d[6])) {
                frame_fail(where, "lines layer %d item %ld: style %g is not a whole number 0..4", li, i, d[6]);
                return;
            }
            check_value(where, li, d[5]);
        } else if (l->kind == DEMO_TRIANGLES) {
            for (int c = 0; c < 3; c++) {
                if (!is_style(d[c * 4 + 3])) {
                    frame_fail(where, "triangles layer %d item %ld corner %d: style %g is not a whole number 0..4", li,
                               i, c, d[c * 4 + 3]);
                    return;
                }
                check_value(where, li, d[c * 4 + 2]);
            }
        }
    }
}

/* Charts (version 2): counts within bounds, a known kind, an index into the
 * info's "charts", at most as many series as that chart names, finite points. */
static void check_charts(const DemoFrame *f, const char *where)
{
    if (f->chart_count < 0 || f->chart_count > DEMO_MAX_CHARTS) {
        frame_fail(where, "chart_count %d is outside 0..%d", (int)f->chart_count, DEMO_MAX_CHARTS);
        return;
    }
    for (int ci = 0; ci < f->chart_count; ci++) {
        const DemoChart *c = &f->charts[ci];
        if (c->kind == 0) {
            if (c->series_count != 0)
                frame_fail(where, "chart %d is unused (kind 0) but has series_count %d", ci, (int)c->series_count);
            continue;
        }
        if (c->kind != DEMO_CHART_LINE) {
            frame_fail(where, "chart %d has unknown kind %d", ci, (int)c->kind);
            continue;
        }
        if (c->info < 0 || c->info >= g_info.chart_count) {
            frame_fail(where, "chart %d: info %d is not an index into demo_info \"charts\" (%d listed)", ci,
                       (int)c->info, g_info.chart_count);
            continue;
        }
        if (c->series_count < 0 || c->series_count > DEMO_MAX_SERIES) {
            frame_fail(where, "chart %d: series_count %d is outside 0..%d", ci, (int)c->series_count, DEMO_MAX_SERIES);
            continue;
        }
        const InfoChart *ic = &g_info.charts[c->info];
        if (c->series_count > ic->series_count)
            frame_fail(where, "chart %d (\"%s\"): %d series, but demo_info names %d", ci, ic->title,
                       (int)c->series_count, ic->series_count);
        if (!isfinite(c->x0) || !isfinite(c->y0) || !isfinite(c->x1) || !isfinite(c->y1))
            frame_fail(where, "chart %d (\"%s\"): axis range (%g, %g)-(%g, %g) is not finite", ci, ic->title, c->x0,
                       c->y0, c->x1, c->y1);
        for (int si = 0; si < c->series_count; si++) {
            const DemoSeries *sr = &c->series[si];
            if (sr->count < 0 || sr->count > DEMO_MAX_CHART_POINTS) {
                frame_fail(where, "chart %d series %d: count %d is outside 0..%d", ci, si, (int)sr->count,
                           DEMO_MAX_CHART_POINTS);
                continue;
            }
            if (sr->count == 0) continue;
            if (!sr->data) {
                frame_fail(where, "chart %d series %d has %d points but data is NULL", ci, si, (int)sr->count);
                continue;
            }
            if ((uintptr_t)sr->data % 4 != 0) {
                frame_fail(where, "chart %d series %d data is not 4-byte aligned", ci, si);
                continue;
            }
            for (long k = 0; k < 2L * sr->count; k++) {
                if (!isfinite(sr->data[k])) {
                    frame_fail(where, "chart %d (\"%s\") series %d point %ld %c is %g", ci, ic->title, si, k / 2,
                               k % 2 ? 'y' : 'x', sr->data[k]);
                    break;
                }
            }
        }
    }
}

/* Returns the number of problems in frame f. */
static int check_frame(const DemoFrame *f, const char *where)
{
    frame_problems = 0;
    g_checks++;
    if (!f) {
        frame_fail(where, "demo_frame() returned NULL");
        return frame_problems;
    }
    if ((uintptr_t)f % 4 != 0) frame_fail(where, "the frame pointer is not 4-byte aligned");
    if (f->changed != 0 && f->changed != 1) frame_fail(where, "changed is %d; use 0 or 1", (int)f->changed);
    if (f->layer_count < 0 || f->layer_count > DEMO_MAX_LAYERS)
        frame_fail(where, "layer_count %d is outside 0..%d", (int)f->layer_count, DEMO_MAX_LAYERS);
    if (f->metric_count < 0 || f->metric_count > DEMO_MAX_METRICS)
        frame_fail(where, "metric_count %d is outside 0..%d", (int)f->metric_count, DEMO_MAX_METRICS);
    else if (f->metric_count != g_info.metric_count)
        frame_fail(where, "metric_count %d, but demo_info lists %d metrics", (int)f->metric_count, g_info.metric_count);
    if (!isfinite(f->sim_time) || f->sim_time < 0.0f)
        frame_fail(where, "sim_time %g is not finite and >= 0", f->sim_time);
    for (int i = 0; i < 4; i++)
        if (!isfinite(f->view[i])) frame_fail(where, "view[%d] is %g", i, f->view[i]);
    if (!(f->view[2] > f->view[0] && f->view[3] > f->view[1]))
        frame_fail(where, "view (%g, %g)-(%g, %g) needs x1 > x0 and y1 > y0", f->view[0], f->view[1], f->view[2],
                   f->view[3]);
    int mc = f->metric_count < 0 ? 0 : f->metric_count > DEMO_MAX_METRICS ? DEMO_MAX_METRICS : f->metric_count;
    for (int i = 0; i < mc; i++) {
        if (!isfinite(f->metrics[i])) frame_fail(where, "metric %d is %g", i, f->metrics[i]);
        else if (i < g_info.metric_count && g_info.metrics[i].hash &&
                 !(f->metrics[i] >= 0.0f && f->metrics[i] <= 65535.0f && f->metrics[i] == floorf(f->metrics[i])))
            frame_fail(where, "metric %d \"%s\" (unit \"hash\") is %g, not a whole number 0..65535", i,
                       g_info.metrics[i].name, f->metrics[i]);
    }
    check_charts(f, where);

    int lc = f->layer_count < 0 ? 0 : f->layer_count > DEMO_MAX_LAYERS ? DEMO_MAX_LAYERS : f->layer_count;
    for (int li = 0; li < lc; li++) {
        const DemoLayer *l = &f->layers[li];
        int kind = l->kind;
        if (kind == 0) {
            if (l->count != 0) frame_fail(where, "layer %d is unused (kind 0) but has count %d", li, (int)l->count);
            continue;
        }
        if (kind < DEMO_POINTS || kind > DEMO_TRIANGLES) {
            frame_fail(where, "layer %d has unknown kind %d", li, kind);
            continue;
        }
        if (l->palette < DEMO_PAL_SPEED || l->palette > DEMO_PAL_MONO)
            frame_fail(where, "layer %d has unknown palette %d", li, (int)l->palette);
        if (l->flags & ~0x7F) frame_fail(where, "layer %d has unknown flags 0x%x", li, (unsigned)l->flags);
        long limit = kind == DEMO_FIELD ? MAX_CELLS : MAX_ITEMS;
        if (l->count < 0 || l->count > limit) {
            frame_fail(where, "layer %d count %d is outside 0..%ld", li, (int)l->count, limit);
            continue;
        }
        if (l->count > 0 && !l->data) {
            frame_fail(where, "layer %d has %d items but data is NULL", li, (int)l->count);
            continue;
        }
        if (l->data && (uintptr_t)l->data % 4 != 0) {
            frame_fail(where, "layer %d data is not 4-byte aligned", li);
            continue;
        }
        if (kind == DEMO_FIELD) {
            if (l->width <= 0 || l->height <= 0 || (long)l->width * (long)l->height != (long)l->count) {
                frame_fail(where, "field layer %d: width %d * height %d must equal count %d", li, (int)l->width,
                           (int)l->height, (int)l->count);
                continue;
            }
            if (!isfinite(l->x0) || !isfinite(l->y0) || !isfinite(l->x1) || !isfinite(l->y1) || !(l->x1 > l->x0) ||
                !(l->y1 > l->y0))
                frame_fail(where, "field layer %d: rectangle (%g, %g)-(%g, %g) must be finite, x1 > x0, y1 > y0", li,
                           l->x0, l->y0, l->x1, l->y1);
            if (!isfinite(l->vmin) || !isfinite(l->vmax) || l->vmin == l->vmax)
                frame_fail(where, "field layer %d: vmin %g and vmax %g must be finite and different", li, l->vmin,
                           l->vmax);
            else if (l->vmin > l->vmax && g_value_warned++ < 3)
                warn("%s: field layer %d has vmin %g above vmax %g", where, li, l->vmin, l->vmax);
        }
        if (l->count > 0) check_items(l, li, where);
    }
    return frame_problems;
}

/* FNV-1a over everything a frame shows, except `changed` and the metrics
 * (which include wall-clock timings). */
static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

static uint64_t frame_hash(const DemoFrame *f)
{
    uint64_t h = 14695981039346656037ull;
    if (!f) return 0;
    h = fnv(h, &f->layer_count, sizeof f->layer_count);
    h = fnv(h, &f->sim_time, sizeof f->sim_time);
    h = fnv(h, f->view, sizeof f->view);
    int lc = f->layer_count < 0 ? 0 : f->layer_count > DEMO_MAX_LAYERS ? DEMO_MAX_LAYERS : f->layer_count;
    for (int i = 0; i < lc; i++) {
        const DemoLayer *l = &f->layers[i];
        h = fnv(h, &l->kind, sizeof l->kind);
        h = fnv(h, &l->count, sizeof l->count);
        h = fnv(h, &l->width, sizeof l->width);
        h = fnv(h, &l->height, sizeof l->height);
        h = fnv(h, &l->palette, sizeof l->palette);
        h = fnv(h, &l->flags, sizeof l->flags);
        h = fnv(h, &l->x0, sizeof l->x0);
        h = fnv(h, &l->y0, sizeof l->y0);
        h = fnv(h, &l->x1, sizeof l->x1);
        h = fnv(h, &l->y1, sizeof l->y1);
        h = fnv(h, &l->vmin, sizeof l->vmin);
        h = fnv(h, &l->vmax, sizeof l->vmax);
        long limit = l->kind == DEMO_FIELD ? MAX_CELLS : MAX_ITEMS;
        if (l->data && l->count > 0 && l->count <= limit)
            h = fnv(h, l->data, (size_t)l->count * (size_t)floats_per_item(l->kind) * sizeof(float));
    }
    h = fnv(h, &f->chart_count, sizeof f->chart_count);
    int cc = f->chart_count < 0 ? 0 : f->chart_count > DEMO_MAX_CHARTS ? DEMO_MAX_CHARTS : f->chart_count;
    for (int i = 0; i < cc; i++) {
        const DemoChart *c = &f->charts[i];
        h = fnv(h, &c->kind, sizeof c->kind);
        h = fnv(h, &c->info, sizeof c->info);
        h = fnv(h, &c->series_count, sizeof c->series_count);
        h = fnv(h, &c->x0, sizeof c->x0);
        h = fnv(h, &c->y0, sizeof c->y0);
        h = fnv(h, &c->x1, sizeof c->x1);
        h = fnv(h, &c->y1, sizeof c->y1);
        int sc = c->series_count < 0 ? 0 : c->series_count > DEMO_MAX_SERIES ? DEMO_MAX_SERIES : c->series_count;
        for (int k = 0; k < sc; k++) {
            const DemoSeries *sr = &c->series[k];
            h = fnv(h, &sr->count, sizeof sr->count);
            if (sr->data && sr->count > 0 && sr->count <= DEMO_MAX_CHART_POINTS)
                h = fnv(h, sr->data, (size_t)sr->count * 2u * sizeof(float));
        }
    }
    return h;
}

/* Upper bound for what one demo_advance(1/60, 0) may return once parameters
 * have changed. The 1/30 s cap (TIME-2) is checked in phase_advance, with the
 * defaults; with slow motion on, a demo returns the real time it covered
 * (shared/demo.h), which can pass 1/30 s by one fixed step divided by the
 * slow-motion factor. This bound only catches nonsense. */
#define ADVANCE_SANE_MAX 0.25f

/* Advance n frames of 1/60 s with no budget, checking each one. */
static int run_frames(int n, const char *where)
{
    int bad = 0;
    for (int i = 0; i < n && bad <= 3; i++) {
        float r = t_advance(1.0f / 60.0f, 0.0f);
        if (!isfinite(r) || r < 0.0f || r > ADVANCE_SANE_MAX) {
            fail("%s: demo_advance(1/60, 0) returned %g", where, r);
            bad++;
        }
        if (check_frame(t_frame(), where)) bad++;
    }
    return bad;
}

/* ---- Parameters -------------------------------------------------------------------- */

static float tol_for(const InfoParam *p, float v)
{
    float t = 1e-6f * (fabsf(v) > 1.0f ? fabsf(v) : 1.0f);
    if (p->kind == INFO_RANGE) t += (float)p->step * 0.5f; /* a demo may snap to its step */
    return t;
}

static int whole(float v) { return isfinite(v) && v == floorf(v); }

static void set_and_expect(const InfoParam *p, float set, float expect, const char *what, const char *phase)
{
    t_set(p->id, set);
    float got = t_get(p->id);
    g_checks++;
    if (!isfinite(got) || fabsf(got - expect) > tol_for(p, expect))
        fail("%s: param %d \"%s\": %s: set %g, read back %g, expected %g", phase, p->id, p->name, what, set, got,
             expect);
    if (p->kind != INFO_RANGE) {
        g_checks++;
        if (!whole(got))
            fail("%s: param %d \"%s\" (%s) reads %g, not a whole number", phase, p->id, p->name,
                 p->kind == INFO_CHOICE ? "choice" : "toggle", got);
    }
}

static void param_rules(const InfoParam *p, const char *phase)
{
    float mn = (float)p->min, mx = (float)p->max, def = (float)p->def;
    set_and_expect(p, mn - 1.0f, mn, "min - 1 clamps to min", phase);
    set_and_expect(p, mx + 1.0f, mx, "max + 1 clamps to max", phase);
    set_and_expect(p, -1e30f, mn, "-1e30 clamps to min", phase);
    set_and_expect(p, 1e30f, mx, "1e30 clamps to max", phase);
    if (p->kind == INFO_RANGE) {
        float mid = mn + (mx - mn) * 0.5f;
        set_and_expect(p, mid, mid, "midpoint reads back", phase);
        set_and_expect(p, mn, mn, "min reads back", phase);
        set_and_expect(p, mx, mx, "max reads back", phase);
    } else {
        for (int k = (int)mn; k <= (int)mx && k < 64; k++) {
            set_and_expect(p, (float)k, (float)k, "each option reads back", phase);
            t_set(p->id, (float)k + 0.3f);
            float got = t_get(p->id);
            g_checks++;
            if (!whole(got) || got < mn || got > mx)
                fail("%s: param %d \"%s\": set %g, read back %g; choices and toggles must be whole numbers in range",
                     phase, p->id, p->name, (float)k + 0.3f, got);
        }
    }
    /* Values that are not finite are ignored. */
    set_and_expect(p, def, def, "default reads back", phase);
    const float bad[3] = { NAN, INFINITY, -INFINITY };
    const char *names[3] = { "NaN", "+infinity", "-infinity" };
    for (int i = 0; i < 3; i++) {
        t_set(p->id, bad[i]);
        float got = t_get(p->id);
        g_checks++;
        if (!(fabsf(got - def) <= tol_for(p, def)))
            fail("%s: param %d \"%s\": setting %s changed it from %g to %g (must be ignored)", phase, p->id, p->name,
                 names[i], def, got);
    }
    t_set(p->id, def);
}

/* Ids that no parameter uses. */
static int unknown_ids(int *out, int max)
{
    int n = 0, top = -1;
    for (int i = 0; i < g_info.param_count; i++)
        if (g_info.params[i].id > top) top = g_info.params[i].id;
    const int cand[6] = { -1, -1000, top + 1, top + 7, 1000, 1 << 20 };
    for (int i = 0; i < 6 && n < max; i++)
        if (!info_param_by_id(&g_info, cand[i])) out[n++] = cand[i];
    return n;
}

static void unknown_param_rules(const char *phase)
{
    float before[INFO_MAX_PARAMS];
    for (int i = 0; i < g_info.param_count; i++) before[i] = t_get(g_info.params[i].id);
    int ids[6];
    int n = unknown_ids(ids, 6);
    for (int k = 0; k < n; k++) {
        t_set(ids[k], 0.5f);
        t_set(ids[k], 1e9f);
        float v = t_get(ids[k]);
        g_checks++;
        if (!isnan(v)) fail("%s: demo_get_param(%d) for an unknown id returned %g, not NaN", phase, ids[k], v);
    }
    for (int i = 0; i < g_info.param_count; i++) {
        float now = t_get(g_info.params[i].id);
        g_checks++;
        if (!(now == before[i] || (isnan(now) && isnan(before[i]))))
            fail("%s: setting unknown ids changed param %d \"%s\" from %g to %g", phase, g_info.params[i].id,
                 g_info.params[i].name, before[i], now);
    }
}

static void restore_defaults(void)
{
    for (int i = 0; i < g_info.param_count; i++) t_set(g_info.params[i].id, (float)g_info.params[i].def);
}

/* ---- Phases ------------------------------------------------------------------------- */

static void phase_info(void)
{
    g_checks++;
    int abi = demo_abi();
    if (abi != DEMO_ABI) fail("demo_abi() returned %d, shared/demo.h is version %d", abi, DEMO_ABI);

    const char *s = t_info();
    g_checks++;
    if (!s) {
        fail("demo_info() returned NULL");
        return;
    }
    size_t len = strlen(s);
    g_checks++;
    if (len > (1u << 20)) fail("demo_info() is %zu bytes; keep it small", len);
    g_checks++;
    if (info_read(s, &g_info, info_problem, NULL) < 0) return;
    if (strlen(DEMO_NAME) > 0) {
        g_checks++;
        if (strcmp(g_info.id, DEMO_NAME) != 0)
            fail("info: \"id\" is \"%s\" but the demo's folder is demos/%s", g_info.id, DEMO_NAME);
    }
    const char *s2 = t_info();
    g_checks++;
    if (!s2 || strcmp(s, s2) != 0) fail("demo_info() returned different text on a second call");
    note("info: \"%s\" (%s): %d scenes, %d params, %d tools, %d actions, %d metrics", g_info.name, g_info.id,
         g_info.scene_count, g_info.param_count, g_info.tool_count, g_info.action_count, g_info.metric_count);
    int overlays = 0;
    for (int i = 0; i < g_info.param_count; i++) overlays += g_info.params[i].overlay;
    note("info (version 2): %d charts, %d equations, %d overlays, autoplay %s (%d keys)", g_info.chart_count,
         g_info.equation_count, overlays, g_info.has_autoplay ? "yes" : "no", g_info.key_count);
}

static void phase_params_before_init(void)
{
    const char *phase = "params before demo_init";
    for (int i = 0; i < g_info.param_count; i++) {
        const InfoParam *p = &g_info.params[i];
        float v = t_get(p->id);
        g_checks++;
        if (!(fabsf(v - (float)p->def) <= tol_for(p, (float)p->def)))
            fail("%s: param %d \"%s\" starts at %g, but its default is %g", phase, p->id, p->name, v, p->def);
    }
    for (int i = 0; i < g_info.param_count; i++) param_rules(&g_info.params[i], phase);
    unknown_param_rules(phase);
    restore_defaults();
    note("%s: %d params", phase, g_info.param_count);
}

static void phase_scenes(void)
{
    char where[160];
    for (int si = 0; si < g_info.scene_count; si++) {
        int id = g_info.scenes[si].id;
        snprintf(where, sizeof where, "scene %d \"%s\"", id, scene_name(si));
        frame_printed = 0;
        int r1 = t_init(g_seed, id);
        CHECK(r1 == 1, "%s: demo_init(seed, %d) returned %d, expected 1", where, id, r1);
        if (r1 != 1) continue;
        const DemoFrame *f = t_frame();
        check_frame(f, where);
        uint64_t h1 = frame_hash(f);
        float t1 = f ? f->sim_time : -1.0f;
        CHECK(t1 == 0.0f, "%s: sim_time is %g right after demo_init, expected 0", where, t1);

        int r2 = t_init(g_seed, id);
        CHECK(r2 == 1, "%s: a second demo_init(seed, %d) in a row returned %d", where, id, r2);
        uint64_t h2 = frame_hash(t_frame());
        CHECK(h1 == h2, "%s: the same seed and scene gave a different first frame", where);

        run_frames(60, where);
        uint64_t a = frame_hash(t_frame());
        t_init(g_seed, id);
        run_frames(60, where);
        uint64_t b = frame_hash(t_frame());
        if (a != b) warn("%s: the same seed and scene gave different frames after 60 steps (not repeatable)", where);

        int r3 = t_init(g_seed + 1u, id);
        CHECK(r3 == 1, "%s: demo_init with another seed returned %d", where, r3);
        check_frame(t_frame(), where);
        alloc_check(where);
    }

    /* Unknown scenes are refused. */
    int top = -1;
    for (int si = 0; si < g_info.scene_count; si++)
        if (g_info.scenes[si].id > top) top = g_info.scenes[si].id;
    const int bad[3] = { -1, top + 1, 1 << 20 };
    for (int i = 0; i < 3; i++) {
        int r = t_init(g_seed, bad[i]);
        CHECK(r == 0, "demo_init(seed, %d) for an unknown scene returned %d, expected 0", bad[i], r);
    }
    t_init(g_seed, g_info.scenes[0].id);
    note("scenes: %d, each loaded twice and run", g_info.scene_count);
}

static void phase_advance(void)
{
    const char *where = "demo_advance";
    t_init(g_seed, g_info.scenes[0].id);
    const float none[4] = { 0.0f, -1.0f, NAN, -INFINITY };
    const char *names[4] = { "0", "-1", "NaN", "-infinity" };
    for (int i = 0; i < 4; i++) {
        float r = t_advance(none[i], 0.0f);
        CHECK(r == 0.0f, "%s(%s, 0) returned %g, expected 0", where, names[i], r);
    }
    float cap = (float)(1.0 / 30.0) + 1e-4f;
    float r = t_advance(1.0f, 0.0f);
    CHECK(isfinite(r) && r >= 0.0f && r <= cap, "%s(1.0, 0) returned %g; one call simulates at most 1/30 s (TIME-2)",
          where, r);
    r = t_advance(INFINITY, 0.0f);
    CHECK(isfinite(r) && r >= 0.0f && r <= cap, "%s(infinity, 0) returned %g; one call simulates at most 1/30 s", where,
          r);
    r = t_advance(1.0f / 60.0f, 0.001f);
    CHECK(isfinite(r) && r >= 0.0f && r <= cap, "%s(1/60, 0.001 ms) returned %g", where, r);
    check_frame(t_frame(), where);

    /* Thirty calls of 1/60 s simulate 0.5 s, give or take one fixed step (TIME-1). */
    t_init(g_seed, g_info.scenes[0].id);
    double sum = 0.0;
    for (int i = 0; i < 30; i++) sum += t_advance(1.0f / 60.0f, 0.0f);
    CHECK(fabs(sum - 0.5) <= 1.0 / 30.0 + 1e-3,
          "%s: 30 calls of 1/60 s simulated %.6f s, expected 0.5 within one step (TIME-1)", where, sum);
    const DemoFrame *f = t_frame();
    check_frame(f, where);
    if (f && fabs((double)f->sim_time - sum) > 1.0 / 30.0 + 1e-3)
        warn("%s: frame sim_time %.4f differs from the %.4f s demo_advance reported", where, f->sim_time, sum);
    alloc_check(where);
}

static void phase_params_after_init(void)
{
    char where[200];
    int scene = g_info.scenes[0].id;
    Rng rng;
    rng_seed(&rng, g_seed ^ 0x5eedu);
    t_init(g_seed, scene);
    for (int i = 0; i < g_info.param_count; i++) {
        const InfoParam *p = &g_info.params[i];
        snprintf(where, sizeof where, "param %d \"%s\" after demo_init", p->id, p->name);
        frame_printed = 0;
        float values[24];
        int n = 0;
        if (p->kind == INFO_RANGE) {
            values[n++] = (float)p->min;
            values[n++] = (float)p->max;
            values[n++] = rng_range(&rng, (float)p->min, (float)p->max);
            values[n++] = rng_range(&rng, (float)p->min, (float)p->max);
        } else {
            for (int k = (int)p->min; k <= (int)p->max && n < 23; k++) values[n++] = (float)k;
        }
        values[n++] = (float)p->def;
        for (int k = 0; k < n; k++) {
            float v = values[k];
            t_set(p->id, v);
            float got = t_get(p->id);
            CHECK(isfinite(got) && got >= (float)p->min - tol_for(p, (float)p->min) &&
                      got <= (float)p->max + tol_for(p, (float)p->max),
                  "%s: set %g, read %g, outside %g..%g", where, v, got, p->min, p->max);
            if (p->restart) {
                int r = t_init(g_seed, scene);
                CHECK(r == 1, "%s: demo_init after setting %g returned %d", where, v, r);
                check_frame(t_frame(), where);
            }
            run_frames(10, where);
        }
        param_rules(p, where);
        if (p->restart) t_init(g_seed, scene);
        alloc_check(where);
    }
    restore_defaults();
    t_init(g_seed, scene);
    note("params after demo_init: every value of %d params run for 10 frames", g_info.param_count);
}

static void phase_actions(void)
{
    char where[200];
    for (int si = 0; si < g_info.scene_count; si++) {
        for (int ai = 0; ai < g_info.action_count; ai++) {
            snprintf(where, sizeof where, "action %d \"%s\" in scene \"%s\"", g_info.actions[ai].id,
                     g_info.actions[ai].name, scene_name(si));
            frame_printed = 0;
            t_init(g_seed, g_info.scenes[si].id);
            run_frames(5, where);
            t_action(g_info.actions[ai].id);
            check_frame(t_frame(), where);
            run_frames(15, where);
            t_action(g_info.actions[ai].id); /* repeated, back to back */
            t_action(g_info.actions[ai].id);
            run_frames(5, where);
            alloc_check(where);
        }
    }
    /* Unknown actions are ignored. */
    int top = -1;
    for (int ai = 0; ai < g_info.action_count; ai++)
        if (g_info.actions[ai].id > top) top = g_info.actions[ai].id;
    t_init(g_seed, g_info.scenes[0].id);
    t_action(-1);
    t_action(top + 1);
    t_action(1 << 20);
    frame_printed = 0;
    run_frames(5, "unknown actions");
    alloc_check("unknown actions");
    note("actions: %d, in each of %d scenes", g_info.action_count, g_info.scene_count);
}

/* Seeded random pointer input over thousands of frames, in every scene with
 * every tool, with occasional parameter changes and actions. */
typedef struct Finger {
    int   buttons;
    float x, y;
} Finger;

static void phase_random(void)
{
    Rng rng;
    rng_seed(&rng, g_seed ^ 0xC0FFEEu);
    const InfoParam *tool = g_info.tool_param >= 0 ? info_param_by_id(&g_info, g_info.tool_param) : NULL;
    int tools = tool && tool->option_count > 0 ? tool->option_count : 1;
    int per = g_frames_total / (g_info.scene_count * tools);
    if (per < 120) per = 120;
    long total = 0;
    char where[200];

    for (int si = 0; si < g_info.scene_count; si++) {
        for (int ti = 0; ti < tools; ti++) {
            snprintf(where, sizeof where, "random input, scene \"%s\"%s%s", scene_name(si), tool ? ", tool " : "",
                     tool ? tool->options[ti] : "");
            frame_printed = 0;
            restore_defaults();
            int r = t_init(g_seed + (uint32_t)(si * 31 + ti), g_info.scenes[si].id);
            CHECK(r == 1, "%s: demo_init returned %d", where, r);
            if (tool) t_set(tool->id, (float)ti);
            const DemoFrame *f = t_frame();
            float vx0 = 0.0f, vy0 = 0.0f, vx1 = 1.0f, vy1 = 1.0f;
            if (f && f->view[2] > f->view[0] && f->view[3] > f->view[1]) {
                vx0 = f->view[0];
                vy0 = f->view[1];
                vx1 = f->view[2];
                vy1 = f->view[3];
            }
            float w = vx1 - vx0, h = vy1 - vy0;
            Finger fingers[3] = { { 0, vx0 + w * 0.5f, vy0 + h * 0.5f }, { 0, vx0 + w * 0.3f, vy0 + h * 0.3f },
                                  { 0, vx0 + w * 0.7f, vy0 + h * 0.7f } };
            int bad_frames = 0;
            float last_time = 0.0f;
            for (int k = 0; k < per; k++) {
                int events = rng_int(&rng, 0, 4);
                for (int e = 0; e < events; e++) {
                    int id = rng_float(&rng) < 0.9f ? 0 : rng_int(&rng, 1, 2);
                    Finger *fg = &fingers[id];
                    if (rng_float(&rng) < 0.05f) { /* jump, sometimes outside the view */
                        fg->x = vx0 + rng_range(&rng, -0.1f, 1.1f) * w;
                        fg->y = vy0 + rng_range(&rng, -0.1f, 1.1f) * h;
                    } else { /* drag */
                        fg->x += rng_range(&rng, -0.03f, 0.03f) * w;
                        fg->y += rng_range(&rng, -0.03f, 0.03f) * h;
                    }
                    float u = rng_float(&rng);
                    if (fg->buttons == 0 && u < 0.10f) fg->buttons = DEMO_BUTTON_PRIMARY;
                    else if (fg->buttons == 0 && u < 0.13f && id == 0) fg->buttons = DEMO_BUTTON_SECONDARY;
                    else if (fg->buttons != 0 && u < 0.08f) fg->buttons = DEMO_BUTTON_NONE;
                    t_pointer(id, fg->x, fg->y, fg->buttons);
                }
                float u = rng_float(&rng);
                if (u < 0.01f && g_info.param_count > 0) {
                    const InfoParam *p = &g_info.params[rng_int(&rng, 0, g_info.param_count - 1)];
                    if (p != tool) {
                        float v = rng_range(&rng, (float)p->min, (float)p->max);
                        if (p->kind != INFO_RANGE) v = floorf(v + 0.5f);
                        t_set(p->id, v);
                    }
                } else if (u < 0.013f && g_info.action_count > 0) {
                    t_action(g_info.actions[rng_int(&rng, 0, g_info.action_count - 1)].id);
                }
                float adv = t_advance(1.0f / 60.0f, 0.0f);
                if (!isfinite(adv) || adv < 0.0f || adv > ADVANCE_SANE_MAX) {
                    fail("%s, frame %d: demo_advance(1/60, 0) returned %g", where, k, adv);
                    bad_frames++;
                }
                f = t_frame();
                if (check_frame(f, where)) bad_frames++;
                if (f && f->sim_time + 1e-6f < last_time && g_value_warned++ < 3)
                    warn("%s, frame %d: sim_time went back from %g to %g without demo_init", where, k, last_time,
                         f->sim_time);
                if (f) last_time = f->sim_time;
                total++;
                if (bad_frames > 5) {
                    fail("%s: stopped after %d bad frames", where, bad_frames);
                    break;
                }
            }
            for (int id = 0; id < 3; id++)
                if (fingers[id].buttons) t_pointer(id, fingers[id].x, fingers[id].y, DEMO_BUTTON_NONE);
            run_frames(2, where);
            alloc_check(where);
            note("%s: %d frames", where, per);
        }
    }
    restore_defaults();
    note("random input: %ld frames in all", total);
}

/* The autoplay keyframes (version 2) played as the page plays them: in the
 * first scene with default parameters, 60 events a second, x and y linear
 * between keys, the buttons of the key before, nothing held before the first
 * key, released at loop_s. Two loops, every frame checked. */
static void autoplay_at(double t, float *x, float *y, int *b)
{
    const InfoKey *k = g_info.keys;
    int n = g_info.key_count, i = 0;
    if (t < k[0].t) {
        *x = (float)k[0].x;
        *y = (float)k[0].y;
        *b = DEMO_BUTTON_NONE;
        return;
    }
    while (i + 1 < n && k[i + 1].t <= t) i++;
    double a = 0.0;
    if (i + 1 < n && k[i + 1].t > k[i].t) a = (t - k[i].t) / (k[i + 1].t - k[i].t);
    const InfoKey *nx = i + 1 < n ? &k[i + 1] : &k[i];
    *x = (float)(k[i].x + (nx->x - k[i].x) * a);
    *y = (float)(k[i].y + (nx->y - k[i].y) * a);
    *b = k[i].b;
}

static void phase_autoplay(void)
{
    if (!g_info.has_autoplay) return;
    const char *where = "autoplay";
    frame_printed = 0;
    restore_defaults();
    int r = t_init(g_seed, g_info.scenes[0].id);
    CHECK(r == 1, "%s: demo_init returned %d", where, r);
    int frames = (int)ceil(g_info.autoplay_loop * 60.0);
    if (frames > 60 * 120) frames = 60 * 120; /* loops longer than two minutes: test the first two */
    int bad = 0;
    for (int loop = 0; loop < 2 && bad <= 3; loop++) {
        for (int k = 0; k <= frames && bad <= 3; k++) {
            float x, y;
            int b;
            autoplay_at((double)k / 60.0, &x, &y, &b);
            if (k == frames) b = DEMO_BUTTON_NONE; /* released at loop_s */
            t_pointer(0, x, y, b);
            float adv = t_advance(1.0f / 60.0f, 0.0f);
            if (!isfinite(adv) || adv < 0.0f || adv > ADVANCE_SANE_MAX) {
                fail("%s: demo_advance(1/60, 0) returned %g", where, adv);
                bad++;
            }
            if (check_frame(t_frame(), where)) bad++;
        }
    }
    alloc_check(where);
    note("autoplay: %d keys over %.2f s, two loops in scene \"%s\"", g_info.key_count, g_info.autoplay_loop,
         scene_name(0));
}

/* ---- Main ---------------------------------------------------------------------------- */

static char g_info_copy[1 << 16];

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            g_frames_total = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            g_seed = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--quiet") == 0) {
            g_quiet = 1;
        } else {
            fprintf(stderr, "usage: %s [--frames N] [--seed S] [--quiet]\n", argv[0]);
            return 2;
        }
    }
    if (g_frames_total < 1) g_frames_total = 1;

    printf("iface %s: interface test against shared/demo.h version %d, seed %u\n", DEMO_RESULT_NAME, DEMO_ABI,
           (unsigned)g_seed);
    if (!IFACE_COUNT_ALLOC) printf("     allocation counting is native only; skipped in this build\n");
    fflush(stdout);

    phase_info();
    if (g_info.scene_count == 0) {
        fail("no usable scenes in demo_info(); nothing more can be tested");
    } else {
        const char *s = t_info();
        int copied = snprintf(g_info_copy, sizeof g_info_copy, "%s", s ? s : "");
        phase_params_before_init();
        phase_scenes();
        phase_advance();
        phase_params_after_init();
        phase_actions();
        phase_random();
        phase_autoplay();
        const char *s3 = t_info();
        g_checks++;
        if (copied >= 0 && (size_t)copied < sizeof g_info_copy && (!s3 || strcmp(s3, g_info_copy) != 0))
            fail("demo_info() text changed while the demo ran");
        alloc_check("demo_info after running");
    }
    g_armed = 0;

    printf("iface %s: %ld checks, %ld failed, %ld warnings: %s\n", DEMO_RESULT_NAME, g_checks, g_failures, g_warnings,
           g_failures ? "FAIL" : "ok");
    return g_failures ? 1 : 0;
}
