/* test.c: checks for the circle demo (SPEC 12). Each check prints one line and goes into
 * results/circles-<build>.json, which the page reads; README.md explains each reference.
 *
 * The checks borrow the adapter's world (circles_world()): WebAssembly memory has a fixed size,
 * and a second 15 MiB world would only waste it. Every check starts from pe_init or demo_init,
 * so the order of the checks does not matter. */
#include "circles.h"
#include "demo.h"
#include "results.h"
#include "rng.h"

#include "../../engines/circles/demo/pe_demo.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static PeWorld *w;

static void steps(int n)
{
    for (int i = 0; i < n; i++) pe_step(w);
}

/* One step per call, as a page at 60 Hz would ask: PE_DT is exactly the stepper's step. */
static void frames(int n)
{
    for (int i = 0; i < n; i++) demo_advance(PE_DT, 0);
}

/* Press at (x0, y0), drag to (x1, y1) and let go, with one frame after each event. */
static void stroke(float x0, float y0, float x1, float y1, int buttons)
{
    demo_pointer(0, x0, y0, buttons);
    frames(1);
    demo_pointer(0, x1, y1, buttons);
    frames(1);
    demo_pointer(0, x1, y1, DEMO_BUTTON_NONE);
    frames(1);
}

/* ---- the adapter ------------------------------------------------------------------ */

/* IF-3: the circle layer holds the live circles and nothing else, even after erasing has
 * left empty slots in the engine. */
static void frame_holds_live_circles(void)
{
    demo_set_param(CIRCLES_P_WORLD, CIRCLES_SMALL);
    demo_set_param(CIRCLES_P_TOOL, TOOL_ERASE);
    demo_init(3, CIRCLES_FUNNEL);
    int before = w->bodyCount;
    stroke(3.0f, 8.4f, 12.0f, 8.4f, DEMO_BUTTON_PRIMARY); /* through the circles waiting at the top */
    const DemoFrame *f = demo_frame();
    const DemoLayer *l = &f->layers[CIRCLES_L_BODIES];
    int bad = 0;
    for (int i = 0; i < l->count; i++) {
        const float *p = l->data + i * DEMO_POINT_FLOATS;
        for (int k = 0; k < DEMO_POINT_FLOATS; k++) bad += !isfinite(p[k]);
        bad += !(p[2] >= PE_MIN_RADIUS && p[2] <= PE_MAX_RADIUS);
    }
    int removed = before - w->bodyCount;
    int pass = l->kind == DEMO_POINTS && removed > 0 && l->count == w->bodyCount && bad == 0;
    printf("     erased %d of %d circles; %d bad values in the layer\n", removed, before, bad);
    results_check("Frame holds exactly the live circles after erasing", l->count, w->bodyCount,
                  abs(l->count - w->bodyCount) + bad, 0, "circles", pass, 0);
    demo_set_param(CIRCLES_P_TOOL, TOOL_HAND);
    demo_set_param(CIRCLES_P_WORLD, CIRCLES_LARGE);
}

static uint64_t scene_hash(uint32_t seed, int scene, int size, int n)
{
    demo_set_param(CIRCLES_P_WORLD, (float)size);
    if (!demo_init(seed, scene)) return 0;
    steps(n);
    return pe_hash(w);
}

/* Every tool, both buttons, every setting and both actions through the interface, then
 * five seconds to play out. */
static uint64_t played_hash(void)
{
    demo_set_param(CIRCLES_P_WORLD, CIRCLES_SMALL);
    demo_set_param(CIRCLES_P_TOOL, TOOL_HAND);
    demo_init(5, CIRCLES_FUNNEL);
    stroke(6.0f, 8.4f, 3.0f, 4.0f, DEMO_BUTTON_PRIMARY); /* grab a circle and throw it */
    demo_set_param(CIRCLES_P_TOOL, TOOL_WALL);
    stroke(1.0f, 1.5f, 6.0f, 2.0f, DEMO_BUTTON_PRIMARY);
    demo_set_param(CIRCLES_P_TOOL, TOOL_ROPE);
    stroke(9.0f, 9.5f, 13.0f, 8.0f, DEMO_BUTTON_PRIMARY);  /* pinned */
    stroke(2.0f, 9.5f, 4.0f, 9.5f, DEMO_BUTTON_SECONDARY); /* loose */
    demo_set_param(CIRCLES_P_TOOL, TOOL_ERASE);
    stroke(10.0f, 3.0f, 12.0f, 3.0f, DEMO_BUTTON_PRIMARY);
    demo_set_param(CIRCLES_P_TOOL, TOOL_HAND);
    stroke(7.0f, 5.0f, 7.2f, 5.0f, DEMO_BUTTON_SECONDARY); /* spray circles */
    demo_set_param(CIRCLES_P_GRAVITY, 5.0f);
    demo_set_param(CIRCLES_P_DIRECTION, 30.0f);
    demo_set_param(CIRCLES_P_BOUNCE, 0.6f);
    demo_set_param(CIRCLES_P_FRICTION, 0.2f);
    demo_action(CIRCLES_A_EXPLODE);
    demo_action(CIRCLES_A_DROP);
    frames(300);
    uint64_t h = pe_hash(w);
    demo_set_param(CIRCLES_P_BOUNCE, 0.2f); /* back to the defaults, which carry over */
    demo_set_param(CIRCLES_P_FRICTION, 0.5f);
    demo_set_param(CIRCLES_P_WORLD, CIRCLES_LARGE);
    return h;
}

/* demo_init's promise: the same seed and scene give the same start, and so (the engine
 * being deterministic) the same state after any number of steps. */
static void repeats(void)
{
    int differ = 0;
    for (int s = 0; s < CIRCLES_SCENES; s++) {
        uint64_t a = scene_hash(7, s, CIRCLES_SMALL, 600), b = scene_hash(7, s, CIRCLES_SMALL, 600);
        if (a != b) {
            printf("     scene %d: %016llx, then %016llx\n", s, (unsigned long long)a, (unsigned long long)b);
            differ++;
        }
    }
    uint64_t a = played_hash(), b = played_hash();
    if (a != b) {
        printf("     played: %016llx, then %016llx\n", (unsigned long long)a, (unsigned long long)b);
        differ++;
    }
    results_check("Same seed and scene repeat bit for bit (6 runs, each twice)", differ, 0, differ, 0, "runs",
                  differ == 0, 0);

    uint64_t one = scene_hash(1, CIRCLES_FUNNEL, CIRCLES_LARGE, 0);
    uint64_t two = scene_hash(2, CIRCLES_FUNNEL, CIRCLES_LARGE, 0);
    results_check("A different seed builds a different scene", one != two, 1, one == two, 0, "", one != two, 0);
}

/* ---- physics ----------------------------------------------------------------------- */

static void momentum(double *px, double *py)
{
    *px = *py = 0;
    for (int s = 0; s < w->slotCount; s++) {
        PeId id = pe_id_at(w, s);
        if (!id) continue;
        double m = pe_mass(w, id);
        *px += m * w->body[s].vx;
        *py += m * w->body[s].vy;
    }
}

static float wall_clearance(void)
{
    float least = INFINITY;
    for (int s = 0; s < w->slotCount; s++) {
        if (!pe_id_at(w, s)) continue;
        const PeBody *b = &w->body[s];
        least = fminf(least, fminf(b->x - b->radius, w->width - b->x - b->radius));
        least = fminf(least, fminf(b->y - b->radius, w->height - b->y - b->radius));
    }
    return least;
}

/* Contacts push both circles with equal and opposite impulses, and overlap is fixed by moving
 * positions, never speeds, so with gravity off and the walls out of reach the total momentum
 * cannot change. Two blocks of mixed sizes and materials (densities 0.9 to 6) meet at 7 m/s,
 * the second half a row higher so the impacts are oblique. The tolerance, 0.1% of the
 * starting momentum, is SPEC's for momentum through a collision (10.5). */
static void momentum_conserved(void)
{
    enum { BLOCK = 400 }; /* circles in each block */
    static float vx0[2 * BLOCK], vy0[2 * BLOCK];
    pe_init(w, 60, 40);
    w->gravityY = 0;
    w->sleeping = false; /* a sleeper is infinitely heavy to the solver and would soak up momentum */
    int material[4];
    material[0] = 0;
    material[1] = pe_add_material(w, (PeMaterial){0.4f, 0.1f, 6.0f});   /* steel */
    material[2] = pe_add_material(w, (PeMaterial){0.9f, 0.8f, 1.0f});   /* rubber */
    material[3] = pe_add_material(w, (PeMaterial){0.02f, 0.05f, 0.9f}); /* ice */
    Rng rng;
    rng_seed(&rng, 11);
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < BLOCK; i++) {
            float r = rng_range(&rng, 0.1f, 0.2f);
            int m = rng_int(&rng, 0, 3);
            PeBodyDef d = pe_body_def((k ? 30.0f : 14.0f) + 0.42f * (float)(i % 20),
                                      16.0f + (k ? 0.21f : 0.0f) + 0.42f * (float)(i / 20), r);
            d.material = (uint8_t)material[m];
            d.vx = k ? -3.0f : 4.0f;
            pe_spawn(w, &d);
        }
    for (int s = 0; s < w->slotCount && s < 2 * BLOCK; s++) { /* a fresh world fills slots in order */
        vx0[s] = w->body[s].vx;
        vy0[s] = w->body[s].vy;
    }
    double px0, py0, px1, py1;
    momentum(&px0, &py0);
    float least = wall_clearance();
    for (int i = 0; i < 150; i++) {
        pe_step(w);
        least = fminf(least, wall_clearance());
    }
    momentum(&px1, &py1);
    int hit = 0; /* evidence that the blocks really met */
    for (int s = 0; s < w->slotCount && s < 2 * BLOCK; s++)
        hit += fabsf(w->body[s].vx - vx0[s]) > 1.0f || fabsf(w->body[s].vy - vy0[s]) > 1.0f;
    double change = 100 * hypot(px1 - px0, py1 - py0) / hypot(px0, py0);
    printf("     %d of %d circles changed speed by over 1 m/s; closest to a wall %.2f m\n", hit, w->bodyCount,
           (double)least);
    int pass = change <= 0.1 && hit >= w->bodyCount / 2 && least > 0.5f;
    results_check("Momentum through collisions of 800 circles, gravity off", change, 0, change, 0.1, "%", pass, 0);
}

/* The engine integrates each substep of length h = PE_DT / substeps as v += g h, then
 * y += v h (semi-implicit Euler). From rest, after k substeps: v = k g h and
 * y = y0 + g h^2 k (k + 1) / 2, which is the reference here, in double precision with the
 * engine's own float g and h. 1 mm and 1 mm/s are above the worst that float rounding can
 * add over 240 substeps (0.6 mm, 0.12 mm/s), and twenty times smaller than the 20 mm by which
 * the exact parabola differs, so the check would notice a change of integrator. */
static void free_fall(void)
{
    pe_init(w, 60, 40);
    w->sleeping = false;
    PeBodyDef d = pe_body_def(30, 35, 0.15f);
    PeId id = pe_spawn(w, &d);
    const int n = 60; /* one second */
    steps(n);
    double h = (double)(PE_DT / (float)w->substeps), g = (double)w->gravityY, k = (double)n * w->substeps;
    double vRef = k * g * h, yRef = 35.0 + g * h * h * k * (k + 1) / 2;
    const PeBody *b = pe_get(w, id);
    double dy = fabs((double)b->y - yRef), dv = fabs((double)b->vy - vRef);
    printf("     the exact parabola would be %.1f mm lower\n", (yRef - (35.0 + 0.5 * g * (k * h) * (k * h))) * 1e3);
    results_check("Free fall for 1 s: height against semi-implicit Euler", b->y, yRef, dy, 1e-3, "m", dy <= 1e-3, 0);
    results_check("Free fall for 1 s: speed against semi-implicit Euler", b->vy, vRef, dv, 1e-3, "m/s", dv <= 1e-3,
                  0);
}

/* The engine's bounce pass makes every contact that took load leave at e times its approach
 * speed, with e the larger restitution of the two materials. Two equal circles head on, one
 * at rest: afterwards their speed apart over 2 m/s must be e = 0.5. */
static void restitution(void)
{
    pe_init(w, 60, 40);
    w->gravityY = 0;
    w->sleeping = false;
    w->materials[0].restitution = 0.5f;
    PeBodyDef a = pe_body_def(28, 20, 0.15f), b = pe_body_def(30, 20, 0.15f);
    a.vx = 2;
    PeId ia = pe_spawn(w, &a), ib = pe_spawn(w, &b);
    steps(120);
    const PeBody *A = pe_get(w, ia), *B = pe_get(w, ib);
    double e = ((double)B->vx - (double)A->vx) / 2.0, err = fabs(e - 0.5) / 0.5;
    results_check("Head-on bounce of equal circles: speed apart over approach speed", e, 0.5, err, 1e-3, "", err <= 1e-3,
                  0);
}

/* Worst overlap of two circles, or of a circle and the box, from positions alone, so that
 * pairs the solver might have missed count too. */
static double worst_overlap(void)
{
    double worst = 0;
    PeId near[64];
    for (int s = 0; s < w->slotCount; s++) {
        PeId id = pe_id_at(w, s);
        if (!id) continue;
        const PeBody *b = &w->body[s];
        double x = b->x, y = b->y, r = b->radius;
        worst = fmax(worst, fmax(fmax(r - x, x + r - w->width), fmax(r - y, y + r - w->height)));
        int n = pe_query_circle(w, b->x, b->y, b->radius, near, 64);
        for (int i = 0; i < n; i++) {
            const PeBody *q = pe_get(w, near[i]);
            if (near[i] == id || !q) continue;
            double dx = (double)q->x - x, dy = (double)q->y - y;
            worst = fmax(worst, r + q->radius - sqrt(dx * dx + dy * dy));
        }
    }
    return worst;
}

/* The headline. The engine's benchmark pile ("settled" in engines/circles/bench/bench.c) with
 * this repo's random numbers: 10,000 circles of 0.1 to 0.2 m in columns across a 60 m box,
 * 71 rows deep, sleeping off, 1,500 steps (25 s). The handoff measured 2.6 mm on it. The limit
 * of 5 mm is 5% of the smallest radius, under 0.15 px at either world's screen scale, and
 * about twice the measured value, for other random sizes. */
static void settled_pile(void)
{
    pe_init(w, 60, 40);
    w->sleeping = false;
    Rng rng;
    rng_seed(&rng, 42);
    int cols = (int)(60 / 0.42f);
    for (int i = 0; i < 10000; i++) {
        float jitter = rng_range(&rng, -0.01f, 0.01f), r = rng_range(&rng, 0.1f, 0.2f);
        PeBodyDef d = pe_body_def(0.21f + (float)(i % cols) * 0.42f + jitter, 0.21f + (float)(i / cols) * 0.42f, r);
        pe_spawn(w, &d);
    }
    steps(1500);
    double mm = worst_overlap() * 1e3;
    results_check("Worst overlap in a settled pile of 10,000 circles", mm, 0, mm, 5.0, "mm", mm <= 5.0, 1);
}

/* SPEC 12.3: the scene the page starts with (Funnel and pegs, large world, seed 1), whose
 * setup has no sine or cosine, after 3,600 steps. A tool in tools/ compares these numbers
 * between the native and the WebAssembly results. A double holds 32 bits exactly, so the
 * 64-bit pe_hash is recorded as two halves. The scene runs twice; the halves must repeat. */
static uint64_t state_hash(void)
{
    uint64_t h[2];
    for (int run = 0; run < 2; run++) h[run] = scene_hash(1, CIRCLES_FUNNEL, CIRCLES_LARGE, CIRCLES_PARITY_STEPS);
    int same = h[0] == h[1];
    printf("     pe_hash %016llx (%d circles)\n", (unsigned long long)h[0], w->bodyCount);
    double hi[2], lo[2];
    for (int run = 0; run < 2; run++) {
        hi[run] = (double)(uint32_t)(h[run] >> 32);
        lo[run] = (double)(uint32_t)(h[run] & 0xFFFFFFFFu);
    }
    results_check("State hash after 3,600 steps (high 32 bits)", hi[0], hi[1], fabs(hi[0] - hi[1]), 0, "", same, 0);
    results_check("State hash after 3,600 steps (low 32 bits)", lo[0], lo[1], fabs(lo[0] - lo[1]), 0, "", same, 0);
    return h[0];
}

/* ---- what the page shows ----------------------------------------------------------- */

static uint64_t frame_hash_metrics(const DemoFrame *f)
{
    uint64_t h = 0;
    for (int k = 0; k < 4; k++) h |= (uint64_t)f->metrics[CIRCLES_M_HASH0 + k] << (16 * k);
    return h;
}

/* The page's "bit for bit with native" badge: in the first scene with default parameters it
 * waits for the Steps metric to reach 3,600 and compares the four hash metrics with the hash
 * recorded above (results/circles-native.json, high and low 32 bits). This runs the scene the
 * way the page does, through demo_advance, with 1.5 steps per call, so the parity step falls
 * inside a call, and checks that the metrics carry exactly the recorded hash, and keep it. */
static void parity_metrics(uint64_t recorded)
{
    demo_set_param(CIRCLES_P_WORLD, CIRCLES_LARGE);
    demo_init(1, CIRCLES_FUNNEL);
    const DemoFrame *f = demo_frame();
    int bad = f->metrics[CIRCLES_M_STEPS] != 0 || frame_hash_metrics(f) != pe_hash(w);
    while (demo_frame()->metrics[CIRCLES_M_STEPS] < CIRCLES_PARITY_STEPS) demo_advance(1.5f * PE_DT, 0);
    f = demo_frame();
    const double steps = f->metrics[CIRCLES_M_STEPS];
    uint64_t shown = frame_hash_metrics(f);
    for (int i = 0; i < 30; i++) demo_advance(1.5f * PE_DT, 0); /* held after the parity step */
    bad += frame_hash_metrics(demo_frame()) != shown;
    printf("     metrics after %.0f steps: %016llx, recorded %016llx\n", steps, (unsigned long long)shown,
           (unsigned long long)recorded);
    int pass = shown == recorded && bad == 0 && steps >= CIRCLES_PARITY_STEPS && steps <= CIRCLES_PARITY_STEPS + 2;
    results_check("Hash metrics through the interface equal the recorded state hash", shown == recorded, 1,
                  shown != recorded || bad, 0, "", pass, 0);
}

/* Every chart the frame carries: kind, finite points, and at least `least` measured points
 * in the chart with index `info` (0 = only check that it is absent). */
static int chart_problems(const DemoFrame *f, int info, int least)
{
    int bad = 0, found = 0;
    for (int c = 0; c < f->chart_count; c++) {
        const DemoChart *ch = &f->charts[c];
        bad += ch->kind != DEMO_CHART_LINE || ch->info < 0 || ch->info >= CIRCLES_CHARTS;
        for (int s = 0; s < ch->series_count; s++)
            for (int k = 0; k < 2 * ch->series[s].count; k++) bad += !isfinite(ch->series[s].data[k]);
        if (ch->info == info) found = ch->series_count > 0 ? ch->series[0].count : -1;
    }
    if (least > 0 && found < least) {
        printf("     chart %d has %d points, expected %d or more\n", info, found, least);
        bad++;
    }
    return bad;
}

/* The live charts and the inside view. The Momentum test scene is test.c's momentum check
 * run through the interface, so after the same 150 steps its momentum change must meet the
 * same 0.1%, and its chart must show it. */
static void charts_and_overlay(void)
{
    int bad = 0;
    demo_set_param(CIRCLES_P_WORLD, CIRCLES_LARGE);
    demo_init(1, CIRCLES_FUNNEL);
    frames(300);
    bad += chart_problems(demo_frame(), CIRCLES_C_ENERGY, 40);
    demo_set_param(CIRCLES_P_CONTACTS, 1);
    const DemoFrame *f = demo_frame();
    int lines = f->layers[CIRCLES_L_CONTACTS].count, contacts = w->contactCount;
    demo_set_param(CIRCLES_P_CONTACTS, 0);
    int off = demo_frame()->layers[CIRCLES_L_CONTACTS].count;
    printf("     inside view: %d contact lines for %d contacts; %d when off\n", lines, contacts, off);
    bad += !(lines > 0 && lines <= contacts && off == 0);

    demo_init(1, CIRCLES_MOMENTUM);
    frames(150);
    f = demo_frame();
    bad += chart_problems(f, CIRCLES_C_MOMENTUM, 50) + chart_problems(f, CIRCLES_C_KINETIC, 50);
    const float change = f->metrics[CIRCLES_M_MOMENTUM];
    const DemoChart *m = NULL;
    for (int c = 0; c < f->chart_count; c++)
        if (f->charts[c].info == CIRCLES_C_MOMENTUM) m = &f->charts[c];
    float last = m && m->series[0].count ? m->series[0].data[2 * m->series[0].count - 1] : NAN;
    printf("     Momentum test scene after 150 steps: momentum changed %.5f%%, chart ends at %.5f%%\n",
           (double)change, (double)last);
    bad += !(fabsf(last - 100.0f) <= 0.1f);
    results_check("Momentum test scene, through the interface: momentum change after 150 steps", change, 0,
                  change, 0.1, "%", change <= 0.1f, 0);
    results_check("Live charts and the inside view are filled and finite", bad, 0, bad, 0, "problems", bad == 0, 0);
}

int main(void)
{
    w = circles_world();
    results_begin("circles");
    frame_holds_live_circles();
    repeats();
    momentum_conserved();
    free_fall();
    restitution();
    settled_pile();
    uint64_t recorded = state_hash();
    parity_metrics(recorded);
    charts_and_overlay();
    return results_end();
}
