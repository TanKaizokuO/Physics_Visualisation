/* test.c: the water checks of WAT-9, at the level this build was compiled for
 * (FLUID_LEVEL). Results go to results/water-<level>-<build>.json (results.h).
 *
 * The logic follows engines/fluid/tests/test_fluid.c. Everything runs through
 * the demo interface where it can: scenes load with demo_init, time passes with
 * demo_advance, and particle positions come from demo_frame. Two engine scenes
 * the page does not offer (the Martin & Moyce column and a still pool) load
 * through water_load_engine_scene, and density, which a frame does not carry, is
 * read from water_fluid().
 *
 *   1. Dam front against Martin & Moyce (1952). The headline.
 *   2. Still tank: hydrostatic pressure, compression, residual motion, level.
 *   3. Dam break: peak compression, plus the engine's soundness checks.
 *   4. Sleep (WAT-8): still water falls asleep and frames are marked unchanged.
 *
 * Tolerances are the engine's at every level unless the README (Accuracy at each
 * level) gives a reason. None is loosened to make a level pass. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "demo.h"
#include "results.h"
#include "water.h"

#define FRAME (1.0f / 60.0f)

/* Engine test durations at High; the coarser levels are cheaper, so they keep them. */
#define STILL_S 40
#define SCENE_S 60
#define SLEEP_LIMIT_S 120

static int failed_setup;

static void frames(int n)
{
    for (int i = 0; i < n; i++) demo_advance(FRAME, 0.0f);
}

/* Largest x among the fluid particles in the frame. Needs the Dots look, which
 * packs each particle exactly once (no mirror images). */
static float frame_front(int *count)
{
    const DemoFrame *fr = demo_frame();
    const DemoLayer *l = &fr->layers[0];
    float front = 0.0f;
    for (int i = 0; i < l->count; i++) {
        float x = l->data[(size_t)i * DEMO_POINT_FLOATS];
        if (x > front) front = x;
    }
    *count = l->count;
    return front;
}

/* A check that records a value with no pass or fail of its own, for context
 * next to a real check (the page shows only the headline). */
static void info(const char *name, double measured, const char *unit)
{
    results_check(name, measured, NAN, measured, INFINITY, unit, 1, 0);
}

/* 1. Table 2 of Martin & Moyce, Phil. Trans. R. Soc. A 244 (1952), mean for
 * a = 2.25 in, height = 2 x width. The paper could not time the release, so it
 * sets T = 1.19 at Z = 1.44 for every run; the simulation clock is shifted to
 * match that same point, and the check's name says so (WAT-10). */
static void check_dam_front(void)
{
    static const double T[] = { 1.19, 1.43, 1.63, 1.83, 1.98, 2.20, 2.32, 2.51,
                                2.65, 2.83, 2.97, 3.11, 3.33, 4.02, 4.44 };
    static const double Z[] = { 1.44, 1.67, 1.89, 2.11, 2.33, 2.56, 2.78, 3.00,
                                3.22, 3.44, 3.67, 3.89, 4.11, 5.00, 5.89 };
    enum { N = sizeof T / sizeof *T, STEPS = 6000 * STEPS_PER_FRAME / 64 }; /* 1.5625 s */
    static double z[STEPS];

    puts("dam front vs Martin & Moyce (1952)");
    demo_set_param(WATER_P_LOOK, WATER_LOOK_DOTS);
    demo_init(1, WATER_EMPTY);
    if (!water_load_engine_scene(SCENE_COLUMN)) { failed_setup = 1; return; }
    Fluid *f = water_fluid();
    f->can_sleep = false;
    const int n = f->nf;
    /* Column width, which the scene rounds to whole particles. */
    const double a = (double)((float)lroundf(1.2f / DX) * DX);
    const double per_step = (double)DT * sqrt(2.0 * GRAVITY / a);

    int zero = -1, packed = n, stuck = 0;
    for (int k = 0; k < STEPS && !stuck; k++) {
        /* One engine step per call: demo_advance keeps the leftover, so asking
         * for DT until the step counter moves never skips or doubles a step. */
        for (int tries = 0; f->steps < (uint64_t)k + 1; tries++) {
            if (tries == 4) { stuck = 1; break; }
            demo_advance(DT, 0.0f);
        }
        int count;
        float front = frame_front(&count);
        if (count != n) packed = count;
        z[k] = (double)(front + DX / 2) / a;   /* as the engine's test computes it */
        if (zero < 0 && z[k] >= 1.44) zero = k;
    }
    if (stuck) {
        failed_setup = 1;
        zero = -1;
    }
    demo_set_param(WATER_P_LOOK, WATER_LOOK_WATER);

    results_check("Frame packs each fluid particle once (Dots look)", packed, n, fabs((double)(packed - n)),
                  0.0, "particles", packed == n, 0);
    if (zero < 0) {
        results_check("Dam front vs Martin & Moyce (1952): mean error, time aligned at Z = 1.44",
                      NAN, 0.0, NAN, 10.0, "%", 0, 1);
        return;
    }
    const double shift = 1.19 - (zero + 1) * per_step;
    double sum = 0.0, worst = 0.0, raw = 0.0;
    int bad = 0;
    printf("  T     exp   sim (time shifted by %.3f)\n", shift);
    for (int k = 0; k < N; k++) {
        int at = (int)((T[k] - shift) / per_step) - 1, at0 = (int)(T[k] / per_step) - 1;
        if (at < 0 || at >= STEPS || at0 < 0 || at0 >= STEPS) { bad = 1; continue; }
        double e = fabs(z[at] / Z[k] - 1.0);
        printf("  %.2f  %.2f  %.2f\n", T[k], Z[k], z[at]);
        worst = fmax(worst, e);
        sum += e;
        raw += fabs(z[at0] / Z[k] - 1.0);
    }
    const double mean = bad ? NAN : 100.0 * sum / N;
    results_check("Dam front vs Martin & Moyce (1952): mean error, time aligned at Z = 1.44",
                  mean, 0.0, mean, 10.0, "%", mean < 10.0, 1);
    info("Dam front: worst error, time aligned (information)", 100.0 * worst, "%");
    info("Dam front: mean error without the time alignment (information)", bad ? NAN : 100.0 * raw / N, "%");
}

/* 2. A 1.2 m pool left alone. Long enough to expose slow drift in density or
 * volume. Pressure is compared with depth over the bottom 0.3 m, away from the
 * side walls. */
static void check_still(void)
{
    printf("still tank, %d s\n", STILL_S);
    demo_init(1, WATER_EMPTY);
    if (!water_load_engine_scene(SCENE_STILL)) { failed_setup = 1; return; }
    Fluid *f = water_fluid();
    f->can_sleep = false;             /* measure the physics, not the sleep shortcut */
    frames(60 * (STILL_S - 1));
    float fastest = 0.0f;             /* over the whole last second */
    for (int fr = 0; fr < 60; fr++) {
        frames(1);
        fastest = fmaxf(fastest, fluid_stats(f).max_speed);
    }
    Stats st = fluid_stats(f);
    float top = 0.0f;
    for (int i = 0; i < f->nf; i++)
        if (f->y[i] > top) top = f->y[i];
    top += 0.5f * DX;
    double p = 0.0, want = 0.0;
    int n = 0;
    for (int i = 0; i < f->nf; i++) {
        if (f->y[i] > 0.3f || f->x[i] < 1.0f || f->x[i] > 7.0f) continue;
        p += RHO0 * C0 * C0 / 7.0 * (pow(1.0 + (double)f->s[i], 7.0) - 1.0);
        want += RHO0 * GRAVITY * (double)(top - f->y[i]);
        n++;
    }
    const double ratio = n ? p / want : NAN;
    /* Residual motion in settled SPH water is discretisation noise, whose natural
     * speed is that of a gravity wave one particle long, sqrt(g DX). The engine's
     * 0.07 m/s at 0.04 m therefore scales with sqrt(DX / 0.04): exactly 0.07 at
     * High, 0.081 at Medium, 0.099 at Low. */
    const float speed_tol = 0.07f * sqrtf(DX / 0.04f);
    printf("  surface %.3f m, bottom pressure %.0f Pa vs rho g h %.0f Pa\n", (double)top,
           n ? p / n : 0.0, n ? want / n : 0.0);
    results_check("Still tank: bottom pressure against rho g h", 100.0 * ratio, 100.0,
                  100.0 * fabs(ratio - 1.0), 5.0, "%", fabs(ratio - 1.0) < 0.05, 0);
    results_check("Still tank: largest compression", 100.0 * (double)st.max_s, 0.0, 100.0 * (double)st.max_s,
                  1.0, "%", st.max_s < 0.01f, 0);
    results_check("Still tank: fastest particle over the last second", (double)fastest, 0.0, (double)fastest,
                  (double)speed_tol, "m/s", fastest < speed_tol, 0);
    /* The pool is described as 1.2 m and rounded to whole particles (23 rows,
     * 1.227 m, at Medium), so two spacings of slack cover that rounding too. */
    results_check("Still tank: surface within 2 particle spacings of 1.2 m", (double)top, 1.2,
                  fabs((double)top - 1.2), 2.0 * (double)DX, "m", fabsf(top - 1.2f) < 2.0f * DX, 0);
}

/* 3. The dam break the page opens with, for a minute. */
static void check_dam_break(void)
{
    printf("dam break, %d s\n", SCENE_S);
    demo_init(1, WATER_DAM);
    Fluid *f = water_fluid();
    f->can_sleep = false;
    const int n = f->nf;
    Stats a = fluid_stats(f);
    const double e0 = a.kinetic + a.potential;
    double peak = e0, worst_mean = 0.0;
    float worst_s = 0.0f;
    bool finite = true;
    for (int fr = 0; fr < 60 * SCENE_S; fr++) {
        frames(1);
        Stats b = fluid_stats(f);
        finite &= b.finite;
        if (b.kinetic + b.potential > peak) peak = b.kinetic + b.potential;
        if (b.max_s > worst_s) worst_s = b.max_s;
        if ((double)b.mean_s > worst_mean) worst_mean = (double)b.mean_s;
    }
    double height = 0.0;              /* settled volume, from the mean height */
    for (int i = 0; i < f->nf; i++) height += (double)f->y[i];
    height = f->nf ? height / f->nf : 0.0;
    const double ideal = 0.5 * n * (double)VOL / (double)TANK_W;
    printf("  energy %.0f -> peak %.0f J, peak compression %.1f%%, overflows %llu\n", e0, peak,
           100.0 * (double)worst_s, (unsigned long long)f->list_overflow);

    /* The engine's README reports about 10% for single particles in hard impacts
     * at High. This fails at 1.5 times that: at 15% the Tait pressure is 23 times
     * its value at 1%, and the flow is no longer nearly incompressible. */
    results_check("Dam break: peak compression of any particle", 100.0 * (double)worst_s, 0.0,
                  100.0 * (double)worst_s, 15.0, "%", worst_s < 0.15f, 0);
    results_check("Dam break: mean compression, highest over the run", 100.0 * worst_mean, 0.0,
                  100.0 * worst_mean, 1.0, "%", worst_mean < 0.01, 0);
    results_check("Dam break: energy never rises above the start", 100.0 * (peak / e0 - 1.0), 0.0,
                  100.0 * (peak / e0 - 1.0), 1.0, "%", peak < 1.01 * e0, 0);
    results_check("Dam break: settled volume from the mean height", height, ideal,
                  100.0 * fabs(height / ideal - 1.0), 5.0, "%", fabs(height / ideal - 1.0) < 0.05, 0);
    results_check("Dam break: particles kept", f->nf, n, fabs((double)(f->nf - n)), 0.0, "particles",
                  f->nf == n, 0);
    results_check("Dam break: no invalid numbers", finite ? 1.0 : 0.0, 1.0, finite ? 0.0 : 1.0, 0.0, "",
                  finite, 0);
    results_check("Dam break: neighbour lists never overflow", (double)f->list_overflow, 0.0,
                  (double)f->list_overflow, 0.0, "", f->list_overflow == 0, 0);
}

/* 4. WAT-8, as the page runs it: sleep is on in the demo. */
static void check_sleep(void)
{
    puts("sleep");
    demo_init(1, WATER_DROP);
    Fluid *f = water_fluid();
    int fr = 0;
    while (!f->asleep && fr < 60 * SLEEP_LIMIT_S) {
        frames(15);
        demo_frame();
        fr += 15;
    }
    const double at = fr / 60.0;
    results_check("Sleep: the falling drop comes to rest and the physics stops", f->asleep ? at : NAN,
                  0.0, at, SLEEP_LIMIT_S, "s", f->asleep, 0);
    if (!f->asleep) return;

    frames(1);
    demo_frame();                     /* the frame it fell asleep on may still draw */
    frames(1);
    const int changed = demo_frame()->changed;
    results_check("Sleep: frames are marked unchanged while nothing touches the water", changed, 0.0,
                  changed, 0.0, "", changed == 0, 0);

    demo_set_param(WATER_P_TOOL, WATER_T_PUSH);
    demo_pointer(0, 4.0f, 1.0f, DEMO_BUTTON_PRIMARY);
    frames(1);
    const int redrawn = demo_frame()->changed, awake = !f->asleep;
    demo_pointer(0, 4.0f, 1.0f, DEMO_BUTTON_NONE);
    frames(1);
    results_check("Sleep: a touch wakes the water", awake && redrawn ? 1.0 : 0.0, 1.0,
                  awake && redrawn ? 0.0 : 1.0, 0.0, "", awake && redrawn, 0);
}

int main(void)
{
    printf("water, %s level: spacing %.4f m, %d steps per 1/60 s, state %.2f MB\n", FLUID_LEVEL_NAME,
           (double)DX, STEPS_PER_FRAME, (double)sizeof(Fluid) / 1e6);
    if (demo_abi() != DEMO_ABI) return 2;
    results_begin("water-" FLUID_LEVEL_NAME);
    check_dam_front();
    check_still();
    check_dam_break();
    check_sleep();
    if (failed_setup) results_check("Test setup: every scene loaded", 0.0, 1.0, 1.0, 0.0, "", 0, 0);
    return results_end();
}
