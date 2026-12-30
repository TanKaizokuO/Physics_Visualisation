/* demo_kit.h: small helpers every demo adapter uses, so the rules in
 * shared/demo.h are implemented once: the wall clock, the fixed-step loop
 * with a time budget (TIME-1..3), pointer tracking (IF-1), the parameter
 * table (clamping, finite values, restart parameters), layers, and charts with
 * rolling traces.
 *
 * Header only. Everything is static, so each demo gets its own copy. */
#ifndef DEMO_KIT_H
#define DEMO_KIT_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "demo.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#else
#include <time.h>
#endif

#if defined(__GNUC__)
#define DEMO_KIT_UNUSED __attribute__((unused))
#else
#define DEMO_KIT_UNUSED
#endif

/* ---- Wall clock in milliseconds ----------------------------------------- */

static DEMO_KIT_UNUSED double demo_kit_now_ms(void)
{
#if defined(__EMSCRIPTEN__)
    return emscripten_get_now();
#else
    /* C11's timespec_get, so strict -std=c11 builds need no POSIX headers.
     * It is not monotonic, which is fine for a per-frame time budget. */
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
#endif
}

/* ---- Fixed steps within a budget ----------------------------------------
 * Usage in demo_advance:
 *     return demo_kit_advance(&g.stepper, seconds, budget_ms, step_once, NULL);
 * `step_once` runs exactly one fixed step of length stepper.dt. */

#define DEMO_KIT_MAX_FRAME (1.0 / 30.0)

typedef struct DemoStepper {
    double dt;       /* fixed step, seconds                                  */
    double acc;      /* leftover simulated time, always in [0, dt)           */
    double sim_time; /* total simulated seconds since the last reset         */
    int    paused;   /* 1: demo_advance does nothing                         */
    int    last_steps; /* steps taken by the last call                       */
    float  last_ms;  /* wall time of the last call                           */
} DemoStepper;

static DEMO_KIT_UNUSED void demo_kit_stepper_reset(DemoStepper *s, double dt)
{
    s->dt = dt;
    s->acc = 0.0;
    s->sim_time = 0.0;
    s->paused = 0;
    s->last_steps = 0;
    s->last_ms = 0.0f;
}

static DEMO_KIT_UNUSED float demo_kit_advance(DemoStepper *s, float seconds, float budget_ms,
                                              void (*step_once)(void *ctx), void *ctx)
{
    s->last_steps = 0;
    if (s->paused || !(seconds > 0.0f)) { /* also rejects NaN */
        s->last_ms = 0.0f;
        return 0.0f;
    }
    double want = seconds > DEMO_KIT_MAX_FRAME ? DEMO_KIT_MAX_FRAME : (double)seconds;
    double t0 = demo_kit_now_ms();
    double done = 0.0;
    s->acc += want;
    while (s->acc >= s->dt) {
        step_once(ctx);
        s->acc -= s->dt;
        s->sim_time += s->dt;
        done += s->dt;
        s->last_steps++;
        if (budget_ms > 0.0f && demo_kit_now_ms() - t0 >= (double)budget_ms) {
            s->acc = 0.0; /* drop the rest: slow down, never fall behind */
            break;
        }
    }
    s->last_ms = (float)(demo_kit_now_ms() - t0);
    return (float)done;
}

/* Blend factor between the previous and the current state, for TIME-4. */
static DEMO_KIT_UNUSED float demo_kit_alpha(const DemoStepper *s)
{
    if (s->dt <= 0.0) return 1.0f;
    double a = s->acc / s->dt;
    return (float)(a < 0.0 ? 0.0 : a > 1.0 ? 1.0 : a);
}

/* ---- Pointer tracking -----------------------------------------------------
 * Feed every demo_pointer call into demo_kit_pointer. The adapter reads the
 * state once per demo_advance and calls demo_kit_pointer_consume afterwards,
 * which clears the one-shot flags. */

#define DEMO_KIT_MAX_POINTERS 4

typedef struct DemoPointerState {
    int    active;   /* has been seen at least once                         */
    int    buttons;  /* current buttons                                     */
    int    down;     /* any button held                                     */
    int    pressed;  /* went down since the last consume (one-shot)         */
    int    released; /* went up since the last consume (one-shot)           */
    int    press_buttons; /* buttons at the last press                      */
    float  x, y;     /* latest position                                     */
    float  press_x, press_y; /* where the last press happened              */
    float  vx, vy;   /* smoothed velocity, world units per second           */
    double t_ms;     /* time of the latest event                            */
} DemoPointerState;

static DEMO_KIT_UNUSED void demo_kit_pointer(DemoPointerState *p, float x, float y, int buttons)
{
    if (!isfinite(x) || !isfinite(y)) return;
    double now = demo_kit_now_ms();
    if (p->active) {
        double dt = (now - p->t_ms) * 0.001;
        if (dt > 1e-4) {
            float ivx = (float)((x - p->x) / dt);
            float ivy = (float)((y - p->y) / dt);
            /* Smooth over roughly 30 ms so one jittery event cannot spike it. */
            float k = (float)(dt / (dt + 0.03));
            p->vx += (ivx - p->vx) * k;
            p->vy += (ivy - p->vy) * k;
        }
        if (dt > 0.1) { p->vx = 0.0f; p->vy = 0.0f; } /* stale: restart */
    }
    int was_down = p->down;
    p->down = buttons != DEMO_BUTTON_NONE;
    if (p->down && !was_down) {
        p->pressed = 1;
        p->press_buttons = buttons;
        p->press_x = x;
        p->press_y = y;
        p->vx = 0.0f;
        p->vy = 0.0f;
    }
    if (!p->down && was_down) p->released = 1;
    p->buttons = buttons;
    p->x = x;
    p->y = y;
    p->t_ms = now;
    p->active = 1;
}

static DEMO_KIT_UNUSED void demo_kit_pointer_consume(DemoPointerState *p)
{
    p->pressed = 0;
    p->released = 0;
}

/* ---- Parameter table ------------------------------------------------------ */

typedef struct DemoParam {
    float min, max, value, def;
    int   restart; /* applied by the next demo_init                          */
    int   integer; /* round to a whole number (choices, toggles, counts)     */
} DemoParam;

/* Returns 1 if the stored value changed. */
static DEMO_KIT_UNUSED int demo_kit_param_set(DemoParam *table, int n, int id, float v)
{
    if (id < 0 || id >= n || !isfinite(v)) return 0;
    DemoParam *p = &table[id];
    if (p->integer) v = floorf(v + 0.5f);
    if (v < p->min) v = p->min;
    if (v > p->max) v = p->max;
    if (v == p->value) return 0;
    p->value = v;
    return 1;
}

static DEMO_KIT_UNUSED float demo_kit_param_get(const DemoParam *table, int n, int id)
{
    if (id < 0 || id >= n) return NAN;
    return table[id].value;
}

static DEMO_KIT_UNUSED void demo_kit_params_default(DemoParam *table, int n)
{
    for (int i = 0; i < n; i++) table[i].value = table[i].def;
}

/* ---- Layer helpers ---------------------------------------------------------- */

static DEMO_KIT_UNUSED void demo_kit_layer(DemoLayer *l, int kind, int count, const float *data,
                                           int palette, int flags)
{
    l->kind = kind;
    l->count = count;
    l->width = 0;
    l->height = 0;
    l->palette = palette;
    l->flags = flags;
    l->data = data;
    l->x0 = l->y0 = l->x1 = l->y1 = 0.0f;
    l->vmin = 0.0f;
    l->vmax = 1.0f;
}

static DEMO_KIT_UNUSED void demo_kit_field(DemoLayer *l, int w, int h, const float *data, float x0,
                                           float y0, float x1, float y1, float vmin, float vmax,
                                           int palette, int flags)
{
    demo_kit_layer(l, DEMO_FIELD, w * h, data, palette, flags);
    l->width = w;
    l->height = h;
    l->x0 = x0;
    l->y0 = y0;
    l->x1 = x1;
    l->y1 = y1;
    l->vmin = vmin;
    l->vmax = vmax;
}

/* ---- Charts ------------------------------------------------------------------------
 * Usage in demo_frame, with a trace filled in demo_advance:
 *     static float hist[2 * 600];
 *     static DemoKitTrace front = { hist, 600, 0, DEMO_KIT_TRACE_SCROLL, 1, 0 };
 *     ...
 *     f->chart_count = 0;
 *     DemoChart *c = demo_kit_chart(f, 0, 0.0f, 0.0f, 0.0f, 0.0f); // fit both axes
 *     demo_kit_chart_series(c, front.xy, front.count);              // measured
 *     demo_kit_chart_series(c, ref_xy, ref_count);                  // reference
 * The chart's `info` (here 0) indexes the "charts" list in demo_info. */

/* Adds a line chart to the frame and returns it, or NULL if the frame already
 * holds DEMO_MAX_CHARTS. Axis ranges as in DemoChart: x1 <= x0 or y1 <= y0
 * fits that axis to the data. */
static DEMO_KIT_UNUSED DemoChart *demo_kit_chart(DemoFrame *f, int info, float x0, float y0, float x1, float y1)
{
    if (f->chart_count < 0) f->chart_count = 0;
    if (f->chart_count >= DEMO_MAX_CHARTS) return NULL;
    DemoChart *c = &f->charts[f->chart_count++];
    c->kind = DEMO_CHART_LINE;
    c->info = info;
    c->series_count = 0;
    c->x0 = x0;
    c->y0 = y0;
    c->x1 = x1;
    c->y1 = y1;
    for (int s = 0; s < DEMO_MAX_SERIES; s++) {
        c->series[s].count = 0;
        c->series[s].data = NULL;
    }
    return c;
}

/* Adds the next series (x, y, x, y ...) to a chart; returns its index, or -1
 * if the chart is NULL or full. Series keep their order (0 measured, 1
 * reference), so an empty measured series still takes slot 0. Counts above
 * DEMO_MAX_CHART_POINTS keep the latest points. */
static DEMO_KIT_UNUSED int demo_kit_chart_series(DemoChart *c, const float *xy, int count)
{
    if (!c || c->series_count >= DEMO_MAX_SERIES) return -1;
    DemoSeries *s = &c->series[c->series_count];
    if (!xy || count < 0) count = 0;
    if (count > DEMO_MAX_CHART_POINTS) {
        xy += 2 * (count - DEMO_MAX_CHART_POINTS);
        count = DEMO_MAX_CHART_POINTS;
    }
    s->count = count;
    s->data = count > 0 ? xy : NULL;
    return c->series_count++;
}

/* A rolling series in a static buffer of `cap` points (2 * cap floats).
 * SCROLL keeps the latest `cap` points, a moving window. THIN keeps the whole
 * run: when full it drops every other point and from then on records only
 * every `stride`-th push, doubling the stride each time. */
enum { DEMO_KIT_TRACE_SCROLL = 0, DEMO_KIT_TRACE_THIN = 1 };

typedef struct DemoKitTrace {
    float *xy;     /* 2 * cap floats, static storage of the demo              */
    int    cap;    /* points the buffer holds, 2..DEMO_MAX_CHART_POINTS       */
    int    count;  /* live points                                             */
    int    mode;   /* DEMO_KIT_TRACE_SCROLL or DEMO_KIT_TRACE_THIN            */
    int    stride; /* THIN: record one push in `stride`; start at 1           */
    int    skip;   /* THIN: pushes since the last one recorded                */
} DemoKitTrace;

static DEMO_KIT_UNUSED void demo_kit_trace_reset(DemoKitTrace *t)
{
    t->count = 0;
    t->stride = 1;
    t->skip = 0;
}

/* Appends (x, y); points that are not finite are ignored. */
static DEMO_KIT_UNUSED void demo_kit_trace_push(DemoKitTrace *t, float x, float y)
{
    if (!t->xy || t->cap < 2 || !isfinite(x) || !isfinite(y)) return;
    if (t->stride < 1) t->stride = 1;
    if (t->mode == DEMO_KIT_TRACE_THIN) {
        if (t->count > 0 && ++t->skip < t->stride) return;
        t->skip = 0;
        if (t->count >= t->cap) {
            int n = 0;
            for (int i = 0; i < t->count; i += 2, n++) {
                t->xy[2 * n] = t->xy[2 * i];
                t->xy[2 * n + 1] = t->xy[2 * i + 1];
            }
            t->count = n;
            t->stride *= 2;
        }
    } else if (t->count >= t->cap) {
        memmove(t->xy, t->xy + 2, (size_t)(t->cap - 1) * 2 * sizeof(float));
        t->count = t->cap - 1;
    }
    t->xy[2 * t->count] = x;
    t->xy[2 * t->count + 1] = y;
    t->count++;
}

#endif /* DEMO_KIT_H */
