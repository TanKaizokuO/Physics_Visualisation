/* demo_kit.h: small helpers every demo adapter uses, so the rules in
 * shared/demo.h are implemented once: the wall clock, the fixed-step loop
 * with a time budget (TIME-1..3), pointer tracking (IF-1) and the parameter
 * table (clamping, finite values, restart parameters).
 *
 * Header only. Everything is static, so each demo gets its own copy. */
#ifndef DEMO_KIT_H
#define DEMO_KIT_H

#include <math.h>
#include <stdint.h>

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

#endif /* DEMO_KIT_H */
