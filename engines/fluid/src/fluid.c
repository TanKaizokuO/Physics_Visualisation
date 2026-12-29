#include "fluid.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

Fluid *fluid_create(void) {
    size_t size = (sizeof(Fluid) + 63) & ~(size_t)63;
    Fluid *f = aligned_alloc(64, size);
    if (!f) return NULL;
    memset(f, 0, size);
    f->gy = -GRAVITY;
    f->alpha = ALPHA0;
    fluid_clear(f);
    return f;
}

void fluid_destroy(Fluid *f) {
    if (f) pool_destroy(f->pool);
    free(f);
}

void fluid_set_threads(Fluid *f, int n) {
    pool_destroy(f->pool);
    f->pool = pool_create(n);
}

void fluid_clear(Fluid *f) {
    f->nf = f->nw = 0;
    f->nbody = f->nbp = 0;
    f->grab = -1;
    f->tool = TOOL_NONE;
    f->asleep = false;
    f->calm_steps = 0;
    f->steps = f->rebuilds = f->clamped_speed = f->clamped_pos = f->list_overflow = 0;

    int nx = (int)lroundf(TANK_W / DX), ny = (int)lroundf(TANK_H / DX);
    for (int l = 0; l < WALL_LAYERS; l++) {
        float off = -(l + 0.5f) * DX;
        for (int i = -WALL_LAYERS; i < nx + WALL_LAYERS; i++) {
            fluid_add_wall(f, (i + 0.5f) * DX, off);
            fluid_add_wall(f, (i + 0.5f) * DX, TANK_H - off);
        }
        for (int j = 0; j < ny; j++) {
            fluid_add_wall(f, off, (j + 0.5f) * DX);
            fluid_add_wall(f, TANK_W - off, (j + 0.5f) * DX);
        }
    }
    f->dirty = f->walls_dirty = true;
}

static void set_slot(Fluid *f, int i, float x, float y, float vx, float vy, float s) {
    f->x[i] = x;  f->y[i] = y;
    f->vx[i] = f->vxe[i] = vx;
    f->vy[i] = f->vye[i] = vy;
    f->s[i] = f->se[i] = s;
    f->ax[i] = f->ay[i] = f->ds[i] = 0;
}

static void move_slot(Fluid *f, int to, int from) {
    float *a[] = { f->x, f->y, f->vx, f->vy, f->s, f->vxe, f->vye, f->se, f->ax, f->ay, f->ds };
    for (size_t k = 0; k < sizeof a / sizeof *a; k++) a[k][to] = a[k][from];
}

bool fluid_add(Fluid *f, float x, float y, float vx, float vy, float s) {
    if (f->nf >= MAX_FLUID) return false;
    set_slot(f, f->nf++, x, y, vx, vy, s);
    f->dirty = true;
    return true;
}

void fluid_remove(Fluid *f, int i) {
    move_slot(f, i, --f->nf);
    f->dirty = true;
}

bool fluid_add_wall(Fluid *f, float x, float y) {
    if (f->nw >= MAX_WALL) return false;
    set_slot(f, MAX_FLUID + f->nw++, x, y, 0, 0, 0);
    f->dirty = f->walls_dirty = true;
    return true;
}

void fluid_remove_wall(Fluid *f, int slot) {
    move_slot(f, slot, MAX_FLUID + --f->nw);
    f->dirty = f->walls_dirty = true;
}

// One thread's share of the reductions below, a cache line each.
typedef struct { _Alignas(64) float disp, top; int fast, out; } Tally;

// Advance velocity, position and density of fluid slots [a, b), then extrapolate
// velocity and density to the new time so one force pass per step is enough.
static inline void integrate_fluid(Fluid *f, int a, int b, Tally *t) {
    const float dt = DT, half = 0.5f * DT;
    float *restrict x = f->x, *restrict y = f->y, *restrict vx = f->vx, *restrict vy = f->vy;
    float *restrict vxe = f->vxe, *restrict vye = f->vye, *restrict s = f->s, *restrict se = f->se;
    const float *restrict ax = f->ax, *restrict ay = f->ay, *restrict ds = f->ds;
    const float *restrict xr = f->xref, *restrict yr = f->yref;
    float disp = t->disp, top = t->top;
    int fast = 0, out = 0;

    #pragma omp simd reduction(max:disp,top) reduction(+:fast,out)
    for (int i = a; i < b; i++) {
        float u = vx[i] + dt * ax[i], v = vy[i] + dt * ay[i];
        float sp2 = u * u + v * v;
        float k = sp2 > VMAX * VMAX ? VMAX / sqrtf(sp2) : 1.0f;
        fast += sp2 > VMAX * VMAX;
        u *= k; v *= k;
        top = sp2 > top ? sp2 : top;

        // Wall particles do the real work; this clamp only catches escapes.
        float px = x[i] + dt * u, py = y[i] + dt * v;
        float cx = px < 0 ? 0 : px > TANK_W ? TANK_W : px;
        float cy = py < 0 ? 0 : py > TANK_H ? TANK_H : py;
        u = cx != px ? 0 : u;
        v = cy != py ? 0 : v;
        out += (cx != px) | (cy != py);

        x[i] = cx; y[i] = cy; vx[i] = u; vy[i] = v;
        vxe[i] = u + half * ax[i];
        vye[i] = v + half * ay[i];
        s[i] += dt * ds[i];
        se[i] = s[i] + half * ds[i];

        float dx = cx - xr[i], dy = cy - yr[i], d2 = dx * dx + dy * dy;
        disp = d2 > disp ? d2 : disp;
    }
    t->disp = disp;
    t->top = top;
    t->fast += fast;
    t->out += out;
}

// Walls push but never pull, so their density error stays >= 0.
static inline void integrate_walls(Fluid *f, int a, int b) {
    const float dt = DT, half = 0.5f * DT;
    float *restrict s = f->s, *restrict se = f->se;
    const float *restrict ds = f->ds;
    #pragma omp simd
    for (int i = a; i < b; i++) {
        float t = s[i] + dt * ds[i];
        s[i] = t > 0 ? t : 0;
        float e = s[i] + half * ds[i];
        se[i] = e > 0 ? e : 0;
    }
}

typedef struct { Fluid *f; Tally tally[POOL_MAX]; } Integrate;

static void integrate_piece(void *ctx, int a, int b, int thread) {
    Integrate *g = ctx;
    integrate_fluid(g->f, a, b, &g->tally[thread]);
}

static void walls_piece(void *ctx, int a, int b, int thread) {
    (void)thread;
    integrate_walls(ctx, a, b);
}

// Returns the largest squared displacement since the last neighbor rebuild.
static float integrate(Fluid *f) {
    Tally sum = { 0 };
    if (!f->pool) {
        integrate_fluid(f, 0, f->nf, &sum);
        integrate_walls(f, MAX_FLUID, MAX_FLUID + f->nw);
    } else {
        Integrate g = { .f = f };
        // Pieces are multiples of 16 floats, so threads never share a cache line.
        parallel_for(f->pool, 0, f->nf, 1024, integrate_piece, &g);
        parallel_for(f->pool, MAX_FLUID, MAX_FLUID + f->nw, 2048, walls_piece, f);
        for (int k = 0; k < POOL_MAX; k++) {     // maxima and sums: order is irrelevant
            sum.disp = g.tally[k].disp > sum.disp ? g.tally[k].disp : sum.disp;
            sum.top = g.tally[k].top > sum.top ? g.tally[k].top : sum.top;
            sum.fast += g.tally[k].fast;
            sum.out += g.tally[k].out;
        }
    }
    f->calm_steps = sum.top < SLEEP_SPEED * SLEEP_SPEED ? f->calm_steps + 1 : 0;
    f->clamped_speed += (uint64_t)sum.fast;
    f->clamped_pos += (uint64_t)sum.out;
    return sum.disp;
}

// True if the step can be skipped because the fluid is at rest and undisturbed.
static bool resting(Fluid *f) {
    bool disturbed = f->dirty || f->tool != TOOL_NONE || f->grab >= 0 || !f->can_sleep;
    if (f->asleep) {
        if (!disturbed && f->gx == f->sleep_gx && f->gy == f->sleep_gy) return true;
        f->asleep = false;
        f->calm_steps = 0;
        return false;
    }
    if (disturbed || f->calm_steps < SLEEP_STEPS) return false;
    f->asleep = true;
    f->sleep_gx = f->gx;
    f->sleep_gy = f->gy;
    for (int i = 0; i < f->nf; i++) f->vx[i] = f->vy[i] = f->vxe[i] = f->vye[i] = 0;
    bodies_rest(f);
    return true;
}

void fluid_step(Fluid *f) {
    f->steps++;                                  // time passes even while asleep
    if (resting(f)) return;
    float disp = integrate(f);
    if (f->nbody) disp = fmaxf(disp, bodies_integrate(f));
    if (f->dirty || disp > 0.25f * SKIN * SKIN) grid_rebuild(f);
    forces_compute(f);
    if (f->nbody) bodies_collect(f);
    if (f->tool != TOOL_NONE) tool_forces(f);
}

Stats fluid_stats(const Fluid *f) {
    Stats st = { .finite = true };
    const double m = RHO0 * VOL;
    double sum = 0;
    for (int i = 0; i < f->nf; i++) {
        float v2 = f->vx[i] * f->vx[i] + f->vy[i] * f->vy[i];
        if (!isfinite(v2) || !isfinite(f->x[i]) || !isfinite(f->y[i]) || !isfinite(f->s[i]))
            st.finite = false;
        st.kinetic += 0.5 * m * v2;
        st.potential -= m * ((double)f->gx * f->x[i] + (double)f->gy * f->y[i]);
        if (v2 > st.max_speed) st.max_speed = v2;
        if (f->s[i] > st.max_s) st.max_s = f->s[i];
        sum += f->s[i];
    }
    st.max_speed = sqrtf(st.max_speed);
    st.mean_s = f->nf ? (float)(sum / f->nf) : 0;
    return st;
}
