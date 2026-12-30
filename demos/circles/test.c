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
#include <string.h>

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

/* ---- replays of recorded input ------------------------------------------------------ */

/* An input log played back through the interface, one engine step per demo_advance with no
 * time budget (a page at 60 Hz that keeps up), then pe_hash compared with the hash the log
 * records. The native and the WebAssembly tests compare with the same recorded hash, so both
 * passing means they agree bit for bit; `make parity` also compares the halves written to the
 * results files (their names start with "State hash").
 *
 * Log format (tests/replays/<name>.replay), one item per line, '#' starts a comment:
 *   seed N              seed for every demo_init (default 1)
 *   world N             CIRCLES_P_WORLD before the first demo_init: 0 large, 1 small (default 0)
 *   scene N             the first scene (default 0)
 *   steps N             engine steps to run in all
 *   S pointer X Y B     at step S: demo_pointer(0, X, Y, B); world units, B a DEMO_BUTTON_* mask
 *   S param ID VALUE    at step S: demo_set_param(ID, VALUE)
 *   S action ID         at step S: demo_action(ID)
 *   S scene ID          at step S: demo_init(seed, ID), as the page's scene menu does
 *   hash HEX            pe_hash after the last step, 16 hex digits
 * The events of step S run in file order after S steps, just before the next demo_advance; S
 * counts from the first demo_init and goes on across scene events. Every other parameter
 * starts at its default. Numbers are read as doubles and rounded to float, as the page's
 * calls round JavaScript numbers. `test-circles --record-replays` (make replays-update)
 * replays every log natively and rewrites its hash line. */

static const char *const replay_logs[] = {
    "tests/replays/circles-drag.replay",
    "tests/replays/circles-scene-spawn.replay",
    "tests/replays/circles-gravity.replay",
};
#define REPLAY_LOGS ((int)(sizeof replay_logs / sizeof replay_logs[0]))
#define REPLAY_MAX_EVENTS 4096
#define REPLAY_MAX_BYTES (256 * 1024)
#define REPLAY_MAX_LINE 256

enum { REPLAY_POINTER, REPLAY_PARAM, REPLAY_ACTION, REPLAY_SCENE };

typedef struct ReplayEvent {
    long long step;
    int kind, id, buttons;
    float x, y, value;
} ReplayEvent;

typedef struct Replay {
    uint32_t seed;
    int world, scene, events, has_hash;
    long long steps;
    uint64_t hash;
    long hash_at, hash_end; /* byte range of the hash line, for --record-replays */
} Replay;

static char replayText[REPLAY_MAX_BYTES];
static ReplayEvent replayEvents[REPLAY_MAX_EVENTS];

static int replay_long(const char *s, long long *out)
{
    char *end;
    long long v = strtoll(s, &end, 10);
    if (end == s || *end) return 0;
    *out = v;
    return 1;
}

static int replay_float(const char *s, float *out)
{
    char *end;
    double v = strtod(s, &end);
    if (end == s || *end || !isfinite(v)) return 0;
    *out = (float)v;
    return 1;
}

/* Reads a log into replayText and replayEvents; on failure prints why and returns 0. */
static int replay_load(const char *file, Replay *r, long *size)
{
    *r = (Replay){.seed = 1, .steps = -1, .hash_at = -1, .hash_end = -1};
    FILE *f = fopen(file, "rb");
    if (!f) {
        printf("     cannot read %s (the tests run from the repository root)\n", file);
        return 0;
    }
    size_t n = fread(replayText, 1, sizeof replayText - 1, f);
    fclose(f);
    if (n == sizeof replayText - 1) {
        printf("     %s is larger than %d bytes\n", file, REPLAY_MAX_BYTES - 1);
        return 0;
    }
    replayText[n] = '\0';
    *size = (long)n;
    long at = 0, lineNo = 0;
    long long lastStep = 0;
    while (at < (long)n) {
        long end = at;
        while (end < (long)n && replayText[end] != '\n') end++;
        lineNo++;
        char line[REPLAY_MAX_LINE];
        if (end - at >= REPLAY_MAX_LINE) {
            printf("     %s:%ld: line too long\n", file, lineNo);
            return 0;
        }
        memcpy(line, replayText + at, (size_t)(end - at));
        line[end - at] = '\0';
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char *tok[6];
        int nt = 0;
        for (char *t = strtok(line, " \t\r"); t; t = strtok(NULL, " \t\r")) {
            if (nt == 6) break;
            tok[nt++] = t;
        }
        long long v = 0;
        int ok = 1;
        if (nt == 0) {
            /* blank or comment */
        } else if (nt == 2 && strcmp(tok[0], "seed") == 0) {
            ok = replay_long(tok[1], &v) && v >= 0 && v <= 0xFFFFFFFFLL;
            r->seed = (uint32_t)v;
        } else if (nt == 2 && strcmp(tok[0], "world") == 0) {
            ok = replay_long(tok[1], &v) && (v == CIRCLES_LARGE || v == CIRCLES_SMALL);
            r->world = (int)v;
        } else if (nt == 2 && strcmp(tok[0], "scene") == 0) {
            ok = replay_long(tok[1], &v) && v >= 0 && v < CIRCLES_SCENES;
            r->scene = (int)v;
        } else if (nt == 2 && strcmp(tok[0], "steps") == 0) {
            ok = replay_long(tok[1], &r->steps) && r->steps > 0;
        } else if (nt == 2 && strcmp(tok[0], "hash") == 0) {
            char *e;
            unsigned long long hv = strtoull(tok[1], &e, 16);
            ok = strlen(tok[1]) == 16 && *e == '\0';
            r->hash = (uint64_t)hv;
            r->has_hash = 1;
            r->hash_at = at;
            r->hash_end = end;
        } else if (nt >= 3 && replay_long(tok[0], &v)) {
            ReplayEvent ev = {.step = v};
            long long id = 0;
            if (r->events == REPLAY_MAX_EVENTS) {
                printf("     %s: more than %d events\n", file, REPLAY_MAX_EVENTS);
                return 0;
            }
            if (strcmp(tok[1], "pointer") == 0 && nt == 5) {
                ev.kind = REPLAY_POINTER;
                ok = replay_float(tok[2], &ev.x) && replay_float(tok[3], &ev.y) && replay_long(tok[4], &id) &&
                     id >= 0 && id <= (DEMO_BUTTON_PRIMARY | DEMO_BUTTON_SECONDARY);
                ev.buttons = (int)id;
            } else if (strcmp(tok[1], "param") == 0 && nt == 4) {
                ev.kind = REPLAY_PARAM;
                ok = replay_long(tok[2], &id) && id >= 0 && id < CIRCLES_PARAMS && replay_float(tok[3], &ev.value);
                ev.id = (int)id;
            } else if (strcmp(tok[1], "action") == 0 && nt == 3) {
                ev.kind = REPLAY_ACTION;
                ok = replay_long(tok[2], &id) && id >= 0 && id < CIRCLES_ACTIONS;
                ev.id = (int)id;
            } else if (strcmp(tok[1], "scene") == 0 && nt == 3) {
                ev.kind = REPLAY_SCENE;
                ok = replay_long(tok[2], &id) && id >= 0 && id < CIRCLES_SCENES;
                ev.id = (int)id;
            } else {
                ok = 0;
            }
            if (ok && (v < 0 || v < lastStep)) {
                printf("     %s:%ld: step %lld comes after step %lld\n", file, lineNo, v, lastStep);
                return 0;
            }
            lastStep = v;
            replayEvents[r->events++] = ev;
        } else {
            ok = 0;
        }
        if (!ok) {
            printf("     %s:%ld: cannot read this line\n", file, lineNo);
            return 0;
        }
        at = end + 1;
    }
    if (r->steps <= 0) {
        printf("     %s: no \"steps\" line\n", file);
        return 0;
    }
    if (r->events > 0 && replayEvents[r->events - 1].step >= r->steps) {
        printf("     %s: an event at step %lld, but the log runs %lld steps\n", file,
               replayEvents[r->events - 1].step, r->steps);
        return 0;
    }
    return 1;
}

/* Plays a loaded log; *grabbed says whether the hand held a circle at some step. */
static uint64_t replay_run(const Replay *r, int *grabbed)
{
    /* The defaults of demo.c's parameter table: the other checks change some of them. */
    static const float defaults[CIRCLES_PARAMS] = {
        [CIRCLES_P_TOOL] = TOOL_HAND, [CIRCLES_P_WORLD] = CIRCLES_LARGE, [CIRCLES_P_GRAVITY] = 9.81f,
        [CIRCLES_P_DIRECTION] = 0, [CIRCLES_P_BOUNCE] = 0.2f, [CIRCLES_P_FRICTION] = 0.5f,
        [CIRCLES_P_COLOUR] = COLOUR_MATERIAL, [CIRCLES_P_CONTACTS] = 0,
    };
    for (int i = 0; i < CIRCLES_PARAMS; i++) demo_set_param(i, defaults[i]);
    demo_set_param(CIRCLES_P_WORLD, (float)r->world);
    *grabbed = 0;
    if (!demo_init(r->seed, r->scene)) return 0;
    int e = 0;
    for (long long s = 0; s < r->steps; s++) {
        for (; e < r->events && replayEvents[e].step == s; e++) {
            const ReplayEvent *ev = &replayEvents[e];
            if (ev->kind == REPLAY_POINTER) demo_pointer(0, ev->x, ev->y, ev->buttons);
            else if (ev->kind == REPLAY_PARAM) demo_set_param(ev->id, ev->value);
            else if (ev->kind == REPLAY_ACTION) demo_action(ev->id);
            else if (!demo_init(r->seed, ev->id)) return 0;
        }
        demo_advance(PE_DT, 0);
        (void)demo_frame(); /* as the page reads one after each advance */
        *grabbed |= w->drag.active;
    }
    return pe_hash(w);
}

/* --record-replays: the log with its hash line replaced (or added at the end). */
static int replay_record(const char *file, const Replay *r, long size, uint64_t got)
{
    static char out[REPLAY_MAX_BYTES + 64];
    char line[40];
    snprintf(line, sizeof line, "hash %016llx", (unsigned long long)got);
    long n = 0;
    if (r->has_hash) {
        memcpy(out, replayText, (size_t)r->hash_at);
        n = r->hash_at;
        n += sprintf(out + n, "%s", line);
        memcpy(out + n, replayText + r->hash_end, (size_t)(size - r->hash_end));
        n += size - r->hash_end;
    } else {
        memcpy(out, replayText, (size_t)size);
        n = size;
        if (n > 0 && out[n - 1] != '\n') out[n++] = '\n';
        n += sprintf(out + n, "%s\n", line);
    }
    FILE *f = fopen(file, "wb");
    if (!f || fwrite(out, 1, (size_t)n, f) != (size_t)n) {
        if (f) fclose(f);
        printf("cannot write %s\n", file);
        return 0;
    }
    fclose(f);
    printf("%s: %s%s\n", file, line, r->has_hash && r->hash == got ? " (unchanged)" : "");
    return 1;
}

static void replays(void)
{
    for (int i = 0; i < REPLAY_LOGS; i++) {
        const char *file = replay_logs[i];
        const char *base = strrchr(file, '/');
        char label[32];
        snprintf(label, sizeof label, "%s", base ? base + 1 : file);
        char *dot = strrchr(label, '.');
        if (dot) *dot = '\0';
        Replay r;
        long size = 0;
        int grabbed = 0;
        int loaded = replay_load(file, &r, &size);
        uint64_t got = loaded ? replay_run(&r, &grabbed) : 0;
        int pass = loaded && r.has_hash && got == r.hash;
        if (loaded)
            printf("     %s: %d events over %lld steps, %d circles at the end%s; pe_hash %016llx, recorded %s%016llx\n",
                   label, r.events, r.steps, w->bodyCount, grabbed ? ", the hand held a circle" : "",
                   (unsigned long long)got, r.has_hash ? "" : "(none) ", (unsigned long long)r.hash);
        char name[96];
        double hi = (double)(uint32_t)(got >> 32), lo = (double)(uint32_t)(got & 0xFFFFFFFFu);
        double rhi = (double)(uint32_t)(r.hash >> 32), rlo = (double)(uint32_t)(r.hash & 0xFFFFFFFFu);
        snprintf(name, sizeof name, "State hash after replay %s (%lld steps, high 32 bits)", label, loaded ? r.steps : 0LL);
        results_check(name, hi, rhi, fabs(hi - rhi), 0, "", pass, 0);
        snprintf(name, sizeof name, "State hash after replay %s (%lld steps, low 32 bits)", label, loaded ? r.steps : 0LL);
        results_check(name, lo, rlo, fabs(lo - rlo), 0, "", pass, 0);
    }
}

/* make replays-update: replay every log natively and write the hash it gives. */
static int record_replays(void)
{
    int failed = 0;
    for (int i = 0; i < REPLAY_LOGS; i++) {
        Replay r;
        long size = 0;
        int grabbed = 0;
        if (!replay_load(replay_logs[i], &r, &size)) {
            failed++;
            continue;
        }
        uint64_t got = replay_run(&r, &grabbed);
        failed += !replay_record(replay_logs[i], &r, size, got);
    }
    return failed ? 1 : 0;
}

int main(int argc, char **argv)
{
    w = circles_world();
    if (argc == 2 && strcmp(argv[1], "--record-replays") == 0) return record_replays();
    if (argc > 1) {
        fprintf(stderr, "usage: %s [--record-replays]\n", argv[0]);
        return 2;
    }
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
    replays();
    return results_end();
}
