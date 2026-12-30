// Windowless checks. Each prints its measured number, then PASS or FAIL.
#include "../src/fluid.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static void check(const char *name, bool ok) {
    printf("  %-52s %s\n", name, ok ? "PASS" : "FAIL");
    failures += !ok;
}

// Linked with --wrap so any allocation during a step is counted.
static long allocs;
void *__real_malloc(size_t n);
void *__real_calloc(size_t a, size_t b);
void *__real_realloc(void *p, size_t n);
void *__wrap_malloc(size_t n) { allocs++; return __real_malloc(n); }
void *__wrap_calloc(size_t a, size_t b) { allocs++; return __real_calloc(a, b); }
void *__wrap_realloc(void *p, size_t n) { allocs++; return __real_realloc(p, n); }

static float frand(void) { return (float)rand() / (float)RAND_MAX; }

// Thresholds below that count particles were set for High (0.04 m). Multiplying by
// this keeps them about the same area of water at every FLUID_LEVEL; it is exactly
// 1 at High and FINE keeps its own spacing, so those builds check what they always did.
#ifdef FINE
#define PER_HIGH 1.0f
#else
#define PER_HIGH (0.04f * 0.04f / VOL)
#endif
// The same for thresholds set by the time step: High's 1/3840 s over this level's
// DT, exactly 1 at High and kept at 1 for FINE.
#ifdef FINE
#define DT_PER_HIGH 1.0
#else
#define DT_PER_HIGH (64.0 / STEPS_PER_FRAME)
#endif
static void run(Fluid *f, float seconds) {
    for (int k = 0, n = (int)(seconds / DT); k < n; k++) fluid_step(f);
}

// fluid_step integrates with the acceleration of the previous step's force pass,
// and a new particle starts with none, so it falls one step late: after n steps
// it has fallen g DT^2 n (n - 1) / 2, short of theory by 1/n = DT / t. That is
// 0.052% at High (the threshold leaves twice that) and 0.104% at Low, so the
// threshold scales with DT: 0.1% at High, 0.13% at Medium, 0.2% at Low.
static void test_free_fall(Fluid *f) {
    puts("free fall");
    fluid_clear(f);
    fluid_add(f, 4, 4, 0, 0, 0);
    run(f, 0.5f);
    double t = (double)f->steps * DT, want = 0.5 * 9.81 * t * t, got = 4.0 - (double)f->y[0];
    const double tol = 1e-3 * DT_PER_HIGH;
    printf("  fell %.5f m, theory %.5f m, one step late would be %.5f m\n", got, want,
           want * (1.0 - 1.0 / (double)f->steps));
    char name[64];
    snprintf(name, sizeof name, "within %.2g%% of theory", 100.0 * tol);
    check(name, fabs(got / want - 1) < tol);
}

static void test_neighbors(Fluid *f) {
    puts("neighbor lists vs brute force, 1000 random layouts");
    long wrong = 0;
    static bool seen[MAX_N];
    for (int t = 0; t < 1000; t++) {
        fluid_clear(f);
        int n = 50 + rand() % 400;
        float w = 0.5f + 7.4f * frand(), h = 0.5f + 3.9f * frand();
        for (int i = 0; i < n; i++) fluid_add(f, w * frand(), h * frand(), 0, 0, 0);
        grid_rebuild(f);
        for (int i = 0; i < MAX_FLUID + f->nw; i == f->nf - 1 ? i = MAX_FLUID : i++) {
            const uint16_t *l = f->list + f->list_start[i];
            int dup = 0;
            for (int k = 0; k < f->list_len[i]; k++) {
                if (l[k] == i) continue;
                dup += seen[l[k]];
                seen[l[k]] = true;
            }
            wrong += dup;
            for (int j = 0; j < MAX_FLUID + f->nw; j == f->nf - 1 ? j = MAX_FLUID : j++) {
                if (j == i) continue;
                float dx = f->x[i] - f->x[j], dy = f->y[i] - f->y[j], d2 = dx * dx + dy * dy;
                bool both_walls = i >= MAX_FLUID && j >= MAX_FLUID;
                if (fabsf(d2 - CELL * CELL) < 1e-6f) continue;   // rounding at the edge
                wrong += (d2 < CELL * CELL && !both_walls) != seen[j];
            }
            memset(seen, 0, sizeof seen);
        }
    }
    printf("  mismatches: %ld\n", wrong);
    check("lists match exactly", wrong == 0);
}

static void test_kernel(void) {
    puts("kernel");
    double sum = 0, dr = REACH / 1e4;
    for (int i = 0; i < 10000; i++) {
        double r = (i + 0.5) * dr;
        sum += 2 * 3.14159265358979 * r * dr * kernel_w((float)r);
    }
    printf("  integral: %.5f\n", sum);
    check("integrates to 1 within 0.1%", fabs(sum - 1) < 1e-3);
}

static void test_simd(Fluid *f) {
    puts("AVX2 loop vs scalar loop");
    static float ax[MAX_FLUID], ay[MAX_FLUID], ds[MAX_FLUID];
    scene_load(f, SCENE_DAM);
    run(f, 0.8f);
    f->force_scalar = true;
    forces_compute(f);
    memcpy(ax, f->ax, sizeof ax); memcpy(ay, f->ay, sizeof ay); memcpy(ds, f->ds, sizeof ds);
    f->force_scalar = false;
    forces_compute(f);
    double ea = 0, na = 0, ed = 0, nd = 0;
    for (int i = 0; i < f->nf; i++) {
        ea += pow(f->ax[i] - ax[i], 2) + pow(f->ay[i] - ay[i], 2);
        na += pow(ax[i], 2) + pow(ay[i], 2);
        ed += pow(f->ds[i] - ds[i], 2); nd += pow(ds[i], 2);
    }
    printf("  relative RMS difference: accel %.1e, density rate %.1e\n", sqrt(ea / na), sqrt(ed / nd));
    check("both below 1e-4", sqrt(ea / na) < 1e-4 && sqrt(ed / nd) < 1e-4);
}

// The finer build costs several times as much per simulated second.
#ifdef FINE
#define STILL_S 14
#define SCENE_S 20
#else
#define STILL_S 40
#define SCENE_S 60
#endif

static void test_still(Fluid *f) {
    // Long enough to expose slow drift in density or volume.
    printf("still tank, %d s\n", STILL_S);
    scene_load(f, SCENE_STILL);
    run(f, STILL_S - 1);
    float fastest = 0;                        // over the whole last second
    for (int fr = 0; fr < 60; fr++) {
        for (int k = 0; k < STEPS_PER_FRAME; k++) fluid_step(f);
        fastest = fmaxf(fastest, fluid_stats(f).max_speed);
    }
    Stats st = fluid_stats(f);
    // Compare pressure with depth over the lower half, away from the side walls.
    float top = 0;
    for (int i = 0; i < f->nf; i++) if (f->y[i] > top) top = f->y[i];
    top += DX / 2;
    double p = 0, want = 0; int n = 0;
    for (int i = 0; i < f->nf; i++) {
        if (f->y[i] > 0.3f || f->x[i] < 1 || f->x[i] > 7) continue;
        p += RHO0 * C0 * C0 / 7 * (pow(1 + f->s[i], 7) - 1);
        want += RHO0 * GRAVITY * (top - f->y[i]);
        n++;
    }
    printf("  surface %.3f m (start 1.200), bottom pressure %.0f Pa vs rho g h %.0f Pa\n", top, p / n, want / n);
    printf("  max compression %.2f%%, max speed %.3f m/s\n", 100 * st.max_s, fastest);
    check("bottom pressure within 5%", fabs(p / want - 1) < 0.05);
    check("compression under 1%", st.max_s < 0.01f);
    check("max speed under 0.07 m/s", fastest < 0.07f);
    check("surface within 2 spacings of 1.2 m", fabsf(top - 1.2f) < 2 * DX);
}

static void test_scene(Fluid *f, Scene s) {
    printf("%s, %d s\n", scene_names[s], SCENE_S);
    scene_load(f, s);
    int n = f->nf;
    Stats a = fluid_stats(f);
    double e0 = a.kinetic + a.potential, peak = e0;
    float worst_s = 0, worst_v = 0;
    bool finite = true;
    long before = allocs;
    for (int fr = 0; fr < 60 * SCENE_S; fr++) {
        for (int k = 0; k < STEPS_PER_FRAME; k++) fluid_step(f);
        Stats b = fluid_stats(f);
        finite &= b.finite;
        if (b.kinetic + b.potential > peak) peak = b.kinetic + b.potential;
        if (b.max_s > worst_s) worst_s = b.max_s;
        if (b.max_speed > worst_v) worst_v = b.max_speed;
    }
    long made = allocs - before;
    Stats z = fluid_stats(f);
    double area = 0;                          // settled volume from mean height
    for (int i = 0; i < f->nf; i++) area += f->y[i];
    printf("  energy %.0f -> %.0f J (peak %.0f), peak compression %.1f%%, top speed %.1f m/s\n",
           e0, z.kinetic + z.potential, peak, 100 * worst_s, worst_v);
    printf("  final max speed %.3f m/s, mean height %.3f m (ideal %.3f)\n", z.max_speed,
           area / f->nf, 0.5 * n * VOL / TANK_W);
    printf("  speed clamps %llu, position clamps %llu, list overflows %llu, steps per rebuild %.1f\n",
           (unsigned long long)f->clamped_speed, (unsigned long long)f->clamped_pos,
           (unsigned long long)f->list_overflow, (double)f->steps / (double)f->rebuilds);
    check("no NaN", finite);
    check("no particles lost", f->nf == n);
    check("energy never rises above start by 1%", peak < 1.01 * e0);
    check("settled volume within 5%", fabs(area / f->nf / (0.5 * n * VOL / TANK_W) - 1) < 0.05);
    check("no neighbor list overflow", f->list_overflow == 0);
    check("no allocations while stepping", made == 0);
}

// Table 2 of Martin & Moyce, Phil. Trans. R. Soc. A 244 (1952), mean for a = 2.25 in.
// The paper could not time the release, so it sets T = 1.19 at Z = 1.44 for every
// run. The simulation clock is shifted to match that same point.
static void test_dam_front(Fluid *f) {
    puts("dam front vs Martin & Moyce (1952), height = 2 x width");
    static const double T[] = { 1.19, 1.43, 1.63, 1.83, 1.98, 2.20, 2.32, 2.51, 2.65, 2.83, 2.97, 3.11, 3.33, 4.02, 4.44 };
    static const double Z[] = { 1.44, 1.67, 1.89, 2.11, 2.33, 2.56, 2.78, 3.00, 3.22, 3.44, 3.67, 3.89, 4.11, 5.00, 5.89 };
    enum { N = sizeof T / sizeof *T, STEPS = 6000 * STEPS_PER_FRAME / 64 };
    static double z[STEPS];                     // front position after each step
    const double a = lroundf(1.2f / DX) * DX, per_step = DT * sqrt(2 * GRAVITY / a);
    scene_load(f, SCENE_COLUMN);
    int zero = -1;
    for (int k = 0; k < STEPS; k++) {
        fluid_step(f);
        float front = 0;
        for (int i = 0; i < f->nf; i++) if (f->x[i] > front) front = f->x[i];
        z[k] = (front + DX / 2) / a;
        if (zero < 0 && z[k] >= 1.44) zero = k;
    }
    double shift = 1.19 - (zero + 1) * per_step, sum = 0, worst = 0, raw = 0;
    printf("  T     exp   sim (time shifted by %.2f)\n", shift);
    for (int k = 0; k < N; k++) {
        int at = (int)((T[k] - shift) / per_step) - 1, at0 = (int)(T[k] / per_step) - 1;
        double e = fabs(z[at] / Z[k] - 1);
        printf("  %.2f  %.2f  %.2f\n", T[k], Z[k], z[at]);
        worst = fmax(worst, e); sum += e;
        raw += fabs(z[at0] / Z[k] - 1);
    }
    printf("  mean error %.1f%%, worst %.1f%% (without the time shift: mean %.1f%%)\n",
           100 * sum / N, 100 * worst, 100 * raw / N);
    check("mean error under 10%", sum / N < 0.10);
}

static bool same(const float *a, const float *b, int n) {
    return !memcmp(a, b, (size_t)n * sizeof *a);
}

// Dam break for half a second with a tool stirring it, so every parallel loop runs.
static void stirred_dam(Fluid *f) {
    scene_load(f, SCENE_DAM);
    f->tool = TOOL_STIR; f->tool_x = 2; f->tool_y = 1; f->tool_r = 0.5f;
    f->tool_vx = 3; f->tool_vy = 1;
    run(f, 0.5f);
    f->tool = TOOL_NONE;
}

// Far more particles in one spot than lists can hold, to reach the overflow paths.
static void crowd(Fluid *f) {
    fluid_clear(f);
    srand(7);
    for (int i = 0; i < MAX_FLUID; i++) fluid_add(f, 1 + 0.4f * frand(), 1 + 0.4f * frand(), 0, 0, 0);
    grid_rebuild(f);
}

static bool same_lists(const Fluid *a, const Fluid *b) {
    for (int i = 0; i < MAX_FLUID + a->nw; i == a->nf - 1 ? i = MAX_FLUID : i++) {
        if (a->list_len[i] != b->list_len[i]) return false;
        if (memcmp(a->list + a->list_start[i], b->list + b->list_start[i],
                   a->list_len[i] * sizeof *a->list)) return false;
    }
    for (int i = BODY0; i < BODY0 + a->nbp; i++)
        if (a->list_len[i] != b->list_len[i] ||
            memcmp(a->list + a->list_start[i], b->list + b->list_start[i], a->list_len[i] * sizeof *a->list)) return false;
    return true;
}

static void test_threads(Fluid *f) {
    puts("threads");
    Fluid *g = fluid_create();                    // the single-thread reference
    if (!g) { check("memory for a second simulation", false); return; }
    int before = pool_threads(f->pool);
    fluid_set_threads(f, 1);
    stirred_dam(g);
    for (int t = 2; t <= 4; t++) {
        fluid_set_threads(f, t);
        long made = allocs;
        stirred_dam(f);
        const int n = g->nf, w = MAX_FLUID, nw = g->nw;
        bool equal = f->nf == n && f->nw == nw && f->rebuilds == g->rebuilds &&
                     f->clamped_speed == g->clamped_speed && f->clamped_pos == g->clamped_pos &&
                     same(f->x, g->x, n) && same(f->y, g->y, n) && same(f->vx, g->vx, n) &&
                     same(f->vy, g->vy, n) && same(f->s, g->s, n) && same(f->s + w, g->s + w, nw) &&
                     same_lists(f, g);
        char label[64];
        snprintf(label, sizeof label, "%d threads: bit-identical to 1 thread", pool_threads(f->pool));
        check(label, pool_threads(f->pool) == t && equal);
        check("no allocations while stepping", allocs == made);
    }
    // Bodies hitting the water and each other.
    scene_load(g, SCENE_FLOAT);
    run(g, 1.5f);
    for (int t = 2; t <= 4; t++) {
        fluid_set_threads(f, t);
        scene_load(f, SCENE_FLOAT);
        run(f, 1.5f);
        bool equal = f->nf == g->nf && f->nbp == g->nbp && f->rebuilds == g->rebuilds &&
                     same(f->x, g->x, g->nf) && same(f->y, g->y, g->nf) && same(f->s, g->s, g->nf) &&
                     same(f->x + BODY0, g->x + BODY0, g->nbp) && same(f->y + BODY0, g->y + BODY0, g->nbp) &&
                     same(f->s + BODY0, g->s + BODY0, g->nbp) && same_lists(f, g);
        for (int i = 0; i < g->nbody; i++)
            equal &= f->body[i].x == g->body[i].x && f->body[i].y == g->body[i].y && f->body[i].angle == g->body[i].angle;
        char label[64];
        snprintf(label, sizeof label, "%d threads: floating bodies bit-identical", t);
        check(label, g->nbody == 5 && equal);
    }
    crowd(g);
    crowd(f);
    printf("  crowded on purpose: %llu overflows with 1 thread, %llu with %d\n",
           (unsigned long long)g->list_overflow, (unsigned long long)f->list_overflow, pool_threads(f->pool));
    check("overflow counted and lists cut the same way",
          g->list_overflow > 0 && f->list_overflow == g->list_overflow && same_lists(f, g));
    fluid_set_threads(f, before);
    fluid_destroy(g);
}

static float mean_x(const Fluid *f) {
    double s = 0;
    for (int i = 0; i < f->nf; i++) s += f->x[i];
    return (float)(s / f->nf);
}

static void test_tools(Fluid *f) {
    puts("mouse tools");
    // Pour into the air and into the pool: spacing must hold, nothing may explode.
    scene_load(f, SCENE_STILL);
    int before = f->nf, added = 0;
    float fastest = 0;
    for (int fr = 0; fr < 120; fr++) {
        added += pour(f, 4, fr < 60 ? 2.5f : 0.6f, 0.24f);
        for (int k = 0; k < STEPS_PER_FRAME; k++) fluid_step(f);
        fastest = fmaxf(fastest, fluid_stats(f).max_speed);
    }
    printf("  poured %d, top speed %.1f m/s\n", added, fastest);
    check("pour adds fluid and stays below the speed clamp",
          added > 300 * PER_HIGH && f->nf == before + added && fastest < VMAX * 0.99f);
    while (pour(f, 4, 3, 1)) for (int k = 0; k < 2000; k++) fluid_step(f);
    check("pour never exceeds capacity", f->nf <= MAX_FLUID);

    // Push empties the middle of the brush.
    scene_load(f, SCENE_STILL);
    f->tool = TOOL_PUSH; f->tool_x = 4; f->tool_y = 0.6f; f->tool_r = 0.5f;
    run(f, 0.5f);
    int inside = 0;
    for (int i = 0; i < f->nf; i++) inside += hypotf(f->x[i] - 4, f->y[i] - 0.6f) < 0.15f;
    printf("  particles left in the middle after a push: %d (about %.0f before)\n", inside,
           (double)(3.14159265f * 0.15f * 0.15f / VOL));
    check("push clears a hole", inside < 5 * PER_HIGH);

    // Stir drags fluid along with the mouse.
    scene_load(f, SCENE_STILL);
    float x0 = mean_x(f);
    f->tool = TOOL_STIR; f->tool_vx = 4; f->tool_vy = 0;
    run(f, 0.3f);
    printf("  stirring right moves the centre of mass by %+.4f m\n", mean_x(f) - x0);
    check("stir moves fluid with the mouse", mean_x(f) - x0 > 0.002f);

    // A drawn wall holds a dam break back; erasing it lets the water through.
    scene_load(f, SCENE_DAM);
    int tank = f->nw;
    for (float y = 0; y < TANK_H; y += 0.05f) wall_paint(f, 5, y, 0.1f);
    int solid = f->nw - tank, through = 0;
    run(f, 8);
    for (int i = 0; i < f->nf; i++) through += f->x[i] > 5.1f;
    printf("  wall of %d particles, %d fluid particles got through in 8 s\n", solid, through);
    check("drawn wall holds water", solid > 200 * PER_HIGH && through == 0);
    for (float y = 0; y < TANK_H; y += 0.05f) wall_erase(f, 5, y, 0.2f);
    check("erase removes the wall but not the tank", f->nw == tank);
    run(f, 2);
    for (int i = 0; i < f->nf; i++) through += f->x[i] > 5.1f;
    check("water flows once the wall is gone", through > 500 * PER_HIGH);
}

static void test_sleep(Fluid *f) {
    puts("sleep");
    scene_load(f, SCENE_DROP);
    f->can_sleep = true;
    double at = 0;
    while (!f->asleep && at < 120) { run(f, 0.25f); at = (double)f->steps * DT; }
    printf("  falling drop asleep after %.0f s\n", at);
    check("falls asleep within 2 minutes", f->asleep);
    float x = f->x[100], y = f->y[100];
    run(f, 1);
    check("nothing moves while asleep", f->asleep && f->x[100] == x && f->y[100] == y);
    pour(f, 4, 3, 0.2f);
    run(f, 0.1f);
    check("pouring wakes it", !f->asleep);
    while (!f->asleep && f->steps * DT < 300) run(f, 0.25f);
    f->gx = 2;
    run(f, 0.1f);
    check("tilting gravity wakes it", !f->asleep);
    f->gx = 0;
    f->can_sleep = false;
}

static void test_abuse(Fluid *f, unsigned seed, int frames) {
    printf("rough mouse use, %.0f simulated seconds, seed %u\n", frames / 60.0, seed);
    srand(seed);
    scene_load(f, SCENE_DAM);
    bool finite = true;
    float x = 4, y = 1, tx = 4, ty = 1, worst = 0;
    for (int fr = 0; fr < frames; fr++) {
        if (fr % 20 == 0) { tx = TANK_W * frand(); ty = TANK_H * frand(); }
        float nx = x + 0.2f * (tx - x), ny = y + 0.2f * (ty - y);
        f->tool = fr / 90 % 3 == 0 ? TOOL_PUSH : fr / 90 % 3 == 1 ? TOOL_STIR : TOOL_NONE;
        f->tool_x = nx; f->tool_y = ny; f->tool_r = 0.5f;
        f->tool_vx = (nx - x) * 60; f->tool_vy = (ny - y) * 60;
        x = nx; y = ny;
        if (fr % 7 == 0) pour(f, x, y, 0.2f);
        if (fr % 400 == 0) wall_paint(f, x, y, 0.16f);
        if (fr % 900 == 0) wall_erase(f, x, y, 1.0f);
        if (fr % 600 == 0) { float g = 6.2832f * frand(); f->gx = GRAVITY * sinf(g); f->gy = -GRAVITY * cosf(g); }
        for (int k = 0; k < STEPS_PER_FRAME; k++) fluid_step(f);
        Stats st = fluid_stats(f);
        finite &= st.finite;
        if (st.max_speed > worst) worst = st.max_speed;
        if (!finite) { printf("  went bad at frame %d\n", fr); break; }
    }
    printf("  %d particles, %d solid, top speed %.1f m/s, speed clamps %llu, position clamps %llu, overflows %llu\n",
           f->nf, f->nw, worst, (unsigned long long)f->clamped_speed,
           (unsigned long long)f->clamped_pos, (unsigned long long)f->list_overflow);
    f->gx = 0; f->gy = -GRAVITY;
    check("no NaN", finite);
    check("no neighbor list overflow", f->list_overflow == 0);
}

// Point t (0..1) on the outline of a body.
static void outline(const Body *b, float t, float *x, float *y) {
    float u, v;
    if (b->round) {
        u = b->hw * cosf(6.2832f * t);
        v = b->hw * sinf(6.2832f * t);
    } else {
        float q = fmodf(4 * t, 1.0f) * 2 - 1;
        int side = (int)(4 * t) & 3;
        u = side == 0 ? q * b->hw : side == 1 ? b->hw : side == 2 ? -q * b->hw : -b->hw;
        v = side == 0 ? -b->hh : side == 1 ? q * b->hh : side == 2 ? b->hh : -q * b->hh;
    }
    *x = b->x + b->c * u - b->s * v;
    *y = b->y + b->s * u + b->c * v;
}

// Share of a body's area below the height `level`.
static float submerged(const Body *b, float level) {
    int in = 0, under = 0;
    for (int a = 0; a < 100; a++)
        for (int c = 0; c < 100; c++) {
            float u = ((a + 0.5f) / 50 - 1) * b->hw, v = ((c + 0.5f) / 50 - 1) * b->hh;
            if (b->round && u * u + v * v > b->hw * b->hw) continue;
            in++;
            under += b->y + b->s * u + b->c * v < level;
        }
    return (float)under / (float)in;
}

// Water surface height, from columns more than 1 m away from x.
static float water_level(const Fluid *f, float x) {
    float top[TANK_NX] = {0};
    for (int i = 0; i < f->nf; i++) {
        int c = (int)(f->x[i] / DX);
        if (c >= 0 && c < TANK_NX && f->y[i] > top[c]) top[c] = f->y[i];
    }
    double sum = 0;
    int n = 0;
    for (int c = 5; c < TANK_NX - 5; c++)
        if (fabsf((c + 0.5f) * DX - x) > 1.0f) { sum += top[c] + DX / 2; n++; }
    return (float)(sum / n);
}

static void float_case(Fluid *f, const char *label, bool ball, float density) {
    scene_load(f, SCENE_STILL);
    if (ball) body_add_ball(f, 4, 1.3f, 0.2f, density);
    else body_add_box(f, 4, 1.3f, 0.48f, 0.48f, 0, density);
    run(f, 10);
    double frac = 0, speed = 0;                       // mean over the last 2 s
    for (int k = 0; k < 40; k++) {
        run(f, 0.05f);
        const Body *b = &f->body[0];
        frac += submerged(b, water_level(f, b->x)) / 40;
        speed += hypot(b->vx, b->vy) / 40;
    }
    float low = TANK_H, x, y;
    for (int k = 0; k < 400; k++) { outline(&f->body[0], k / 400.0f, &x, &y); low = fminf(low, y); }
    printf("  %s, density %.1f: submerged %.2f, lowest point %.3f m, speed %.3f m/s\n",
           label, density, frac, low, speed);
    if (density < 1) check("floats with submerged share = density +- 0.1", fabs(frac - density) < 0.1);
    else check("sinks to the floor", low < DX && speed < 0.05);
}

static void momentum(const Fluid *f, double *px, double *py) {
    *px = *py = 0;
    for (int i = 0; i < f->nf; i++) { *px += RHO0 * VOL * f->vx[i]; *py += RHO0 * VOL * f->vy[i]; }
    for (int i = 0; i < f->nbody; i++) { *px += f->body[i].m * f->body[i].vx; *py += f->body[i].m * f->body[i].vy; }
}

static void test_body_momentum(Fluid *f) {
    fluid_clear(f);
    f->gx = f->gy = 0;
    const int side = (int)lroundf(0.8f / DX);    // a 0.8 m square: 20 x 20 at High
    for (int j = 0; j < side; j++)
        for (int i = 0; i < side; i++) fluid_add(f, 3.2f + i * DX, 1.8f + j * DX, 1.0f, 0, 0);
    body_add_box(f, 4.4f, 2.3f, 0.4f, 0.3f, 0.4f, 0.5f);
    body_add_ball(f, 4.35f, 1.85f, 0.18f, 2.0f);
    f->body[0].vx = -1.5f;
    f->body[1].vx = -0.5f;
    f->body[1].vy = 0.2f;
    float v0 = f->body[0].vx;
    double px, py, qx, qy, scale = 0, worst = 0;
    momentum(f, &px, &py);
    scale = RHO0 * VOL * f->nf * 1.0;
    float margin = TANK_W;
    for (int k = 0; k < 60; k++) {
        run(f, 0.01f);
        momentum(f, &qx, &qy);
        worst = fmax(worst, hypot(qx - px, qy - py) / scale);
        for (int i = 0; i < MAX_N; i == f->nf - 1 ? i = BODY0 : i++) {
            if (i >= BODY0 + f->nbp) break;
            margin = fminf(margin, fminf(fminf(f->x[i], TANK_W - f->x[i]), fminf(f->y[i], TANK_H - f->y[i])));
        }
    }
    printf("  momentum: drift %.1e of the fluid's, box vx %.2f -> %.2f, closest to a wall %.2f m\n",
           worst, v0, f->body[0].vx, margin);
    check("fluid + body momentum is conserved", worst < 1e-4 && margin > REACH);
    check("the fluid and the box pushed each other", fabsf(f->body[0].vx - v0) > 0.3f);
    f->gy = -GRAVITY;
}

static bool live(const Fluid *f, int i) {
    return i < f->nf || (i >= MAX_FLUID && i < MAX_FLUID + f->nw) || (i >= BODY0 && i < BODY0 + f->nbp);
}

// Every pair closer than r must be listed; with exact set, no other pair may be.
static long list_errors(const Fluid *f, float r, bool exact) {
    static bool seen[MAX_N];
    long wrong = 0;
    for (int i = 0; i < MAX_N; i++) {
        if (!live(f, i)) continue;
        const uint16_t *l = f->list + f->list_start[i];
        for (int k = 0; k < f->list_len[i]; k++)
            if (l[k] != i) { wrong += seen[l[k]]; seen[l[k]] = true; }
        for (int j = 0; j < MAX_N; j++) {
            if (j == i || !live(f, j)) continue;
            float dx = f->x[i] - f->x[j], dy = f->y[i] - f->y[j], d2 = dx * dx + dy * dy;
            if (fabsf(d2 - r * r) < 1e-6f) continue;
            bool want = d2 < r * r && (i < MAX_FLUID || j < MAX_FLUID);
            wrong += exact ? want != seen[j] : want && !seen[j];
        }
        memset(seen, 0, sizeof seen);
    }
    return wrong;
}

static void test_body_neighbors(Fluid *f) {
    long stale = 0, wrong = 0;
    for (int t = 0; t < 10; t++) {
        fluid_clear(f);
        for (int i = 0, n = 200 + rand() % 400; i < n; i++)
            fluid_add(f, 1 + 2 * frand(), 2 * frand(), 0, 0, 0);
        for (int i = 0; i < 6; i++) {
            float x = 1 + 2 * frand(), y = 0.3f + 1.7f * frand(), d = 0.3f + 2 * frand();
            if (i & 1) body_add_ball(f, x, y, 0.1f + 0.15f * frand(), d);
            else body_add_box(f, x, y, 0.2f + 0.3f * frand(), 0.2f + 0.3f * frand(), 6 * frand(), d);
            f->body[f->nbody - 1].vx = 6 * frand() - 3;     // fast bodies, so lists age quickly
            f->body[f->nbody - 1].w = 8 * frand() - 4;
        }
        for (int s = 0; s < 10; s++) {
            for (int k = 0; k < 73; k++) fluid_step(f);
            stale += list_errors(f, REACH, false);         // lists as the run left them
        }
        grid_rebuild(f);
        wrong += list_errors(f, CELL, true);
    }
    printf("  neighbor lists with bodies: %ld missed while running, %ld wrong after a rebuild\n", stale, wrong);
    check("moving bodies never leave a list stale", stale == 0);
    check("lists with bodies match brute force", wrong == 0);
}

static void test_body_dam(Fluid *f) {
    scene_load(f, SCENE_DAM);
    for (float x = 5.6f; x < 6.4f; x += 0.05f) wall_paint(f, x, 0.3f, 0.08f);
    body_add_box(f, 0.8f, 2.9f, 0.50f, 0.36f, 0.2f, 0.5f);
    body_add_ball(f, 1.9f, 3.0f, 0.24f, 0.4f);
    body_add_box(f, 3.0f, 2.8f, 0.40f, 0.40f, 0.8f, 0.8f);
    body_add_ball(f, 3.8f, 3.2f, 0.18f, 2.0f);
    body_add_box(f, 4.8f, 1.0f, 0.60f, 0.24f, 0.0f, 0.6f);
    body_add_box(f, 6.0f, 1.2f, 0.36f, 0.36f, 0.5f, 3.0f);
    body_add_ball(f, 7.0f, 0.5f, 0.30f, 0.3f);
    body_add_box(f, 7.5f, 2.0f, 0.40f, 0.60f, 1.2f, 1.5f);
    int bodies = f->nbody, n = f->nf;
    bool finite = true;
    float escape = 0;
    for (int fr = 0; fr < 1800; fr++) {
        for (int k = 0; k < STEPS_PER_FRAME; k++) fluid_step(f);
        finite &= fluid_stats(f).finite;
        for (int i = 0; i < f->nbody; i++) {
            const Body *b = &f->body[i];
            finite &= isfinite(b->x) && isfinite(b->y) && isfinite(b->angle) && isfinite(b->w);
            for (int k = 0; k < 64; k++) {
                float x, y;
                outline(b, k / 64.0f, &x, &y);
                escape = fmaxf(escape, fmaxf(fmaxf(-x, x - TANK_W), fmaxf(-y, y - TANK_H)));
            }
        }
    }
    float pair = 0, wall = 0, deep = 0;
    int inside = 0;
    for (int i = 0; i < f->nbody; i++) {
        for (int o = 0; o < f->nbody; o++)
            for (int k = 0; k < 400 && o != i; k++) {
                float x, y;
                outline(&f->body[i], k / 400.0f, &x, &y);
                pair = fmaxf(pair, -body_sdf(f, o, x, y));
            }
        for (int w = MAX_FLUID; w < MAX_FLUID + f->nw; w++)      // wall surface is DX/2 out
            if (f->x[w] > 0 && f->x[w] < TANK_W && f->y[w] > 0 && f->y[w] < TANK_H)
                wall = fmaxf(wall, DX / 2 - body_sdf(f, i, f->x[w], f->y[w]));
        for (int k = 0; k < f->nf; k++) {
            float d = body_sdf(f, i, f->x[k], f->y[k]);
            inside += d < 0;
            deep = fmaxf(deep, -d);
        }
    }
    printf("  30 s dam break with %d bodies: deepest overlap body-body %.3f m, body-wall %.3f m, past the tank %.3f m\n",
           bodies, pair, wall, escape);
    printf("  fluid centres inside bodies: %d (deepest %.3f m), speed clamps %llu, overflows %llu\n",
           inside, deep, (unsigned long long)f->clamped_speed, (unsigned long long)f->list_overflow);
    check("no NaN", finite);
    check("all bodies and fluid kept", f->nbody == 8 && f->nf == n);
    check("no body left the tank", escape < DX);
    check("settled overlaps under one spacing", pair < DX && wall < DX);
    check("no fluid inside bodies", inside == 0);
    check("no neighbor list overflow", f->list_overflow == 0);
}

static void test_body_api(Fluid *f) {
    // Without bodies nothing may differ, even after some were added and removed.
    static float x0[MAX_FLUID], y0[MAX_FLUID];
    scene_load(f, SCENE_DAM);
    run(f, 0.5f);
    int n = f->nf;
    memcpy(x0, f->x, sizeof x0); memcpy(y0, f->y, sizeof y0);
    scene_load(f, SCENE_DAM);
    body_add_ball(f, 6, 2, 0.2f, 1);
    body_add_box(f, 7, 2, 0.3f, 0.3f, 0, 1);
    body_remove(f, 0);
    body_remove(f, 0);
    run(f, 0.5f);
    check("no bodies: results bit-identical",
          n == f->nf && !memcmp(x0, f->x, n * sizeof *x0) && !memcmp(y0, f->y, n * sizeof *y0));

    scene_load(f, SCENE_STILL);
    n = f->nf;
    body_add_box(f, 2, 0.6f, 0.4f, 0.4f, 0, 2);
    check("adding a body removes the fluid it covers", f->nf < n - 60 * PER_HIGH && body_at(f, 2, 0.6f) == 0);
    n = f->nf;
    pour(f, 2, 0.6f, 0.3f);
    int wall = f->nw;
    wall_paint(f, 2, 0.6f, 0.1f);
    // The brush overhangs the box by 0.1 m. At High every spot of its lattice there
    // is still under water, so nothing at all may be poured, as the engine always
    // checked. At Low the lattice row above the box lands exactly on the row of
    // water the box removed (half a spacing above its top, where rounding decides
    // removal), and the next row is a full spacing away, so pour rightly refills it.
    // What must hold at every level: nothing is poured inside a body or the
    // half-spacing margin that body_add clears around it (less float rounding).
    int poured_inside = 0;
    for (int i = n; i < f->nf; i++)
        poured_inside += body_sdf(f, 0, f->x[i], f->y[i]) < 0.5f * DX * (1.0f - 1e-4f);
    check("pour and draw stay out of bodies",
          poured_inside == 0 && (PER_HIGH != 1.0f || f->nf == n) && f->nw == wall);

    body_add_ball(f, 6, 2, 0.2f, 0.5f);
    body_add_box(f, 4, 2, 0.3f, 0.3f, 0, 0.5f);
    body_remove(f, 0);
    check("remove keeps the others", f->nbody == 2 && body_at(f, 6, 2) >= 0 && body_at(f, 4, 2) >= 0);
    int added = 0;
    for (int i = 0; i < 40; i++) added += body_add_box(f, 0.3f + 0.19f * i, 3.5f, 0.2f, 0.2f, 0, 1);
    bool few = f->nbody <= MAX_BODIES && f->nbp <= MAX_BODY_P;
    for (int i = 0; i < 40; i++) body_add_ball(f, 4, 3, 2.0f, 1);
    check("adds fail when full", few && added < 40 && f->nbody <= MAX_BODIES && f->nbp <= MAX_BODY_P);

    // Drag a floating box out of the water, then throw it.
    scene_load(f, SCENE_STILL);
    body_add_box(f, 3, 1.25f, 0.4f, 0.4f, 0, 0.5f);
    run(f, 2);
    check("grab takes the body under the mouse", body_grab(f, f->body[0].x + 0.1f, f->body[0].y));
    for (int k = 1; k <= 60; k++) { body_drag(f, 3, 1.25f + 0.025f * k); run(f, 1.0f / 60); }
    run(f, 1);
    float held = f->body[0].y;
    for (int k = 1; k <= 20; k++) { body_drag(f, 3 + 0.08f * k, 2.75f); run(f, 1.0f / 60); }
    body_release(f);
    float thrown = f->body[0].vx;
    printf("  lifted to %.2f m (mouse at 2.75), thrown at %.1f m/s\n", held, thrown);
    check("drag lifts it and release throws it", held > 2.4f && thrown > 2 && thrown < VMAX / 2);

    scene_load(f, SCENE_STILL);
    body_add_ball(f, 4, 1.25f, 0.2f, 0.5f);
    f->can_sleep = true;
    while (!f->asleep && f->steps * DT < 120) run(f, 0.25f);
    printf("  pool with a ball asleep after %.0f s\n", (double)f->steps * DT);
    check("falls asleep with a resting body", f->asleep && f->body[0].vx == 0);
    body_add_ball(f, 2, 2, 0.15f, 0.5f);
    run(f, 0.1f);
    check("adding a body wakes it", !f->asleep);
    while (!f->asleep && f->steps * DT < 300) run(f, 0.25f);
    body_grab(f, f->body[0].x, f->body[0].y);
    run(f, 0.1f);
    check("grabbing wakes it", !f->asleep);
    body_release(f);
    f->can_sleep = false;
}

static void test_bodies(Fluid *f) {
    puts("floating bodies");
    long before = allocs;
    float_case(f, "box", false, 0.5f);
    float_case(f, "box", false, 0.8f);
    float_case(f, "ball", true, 0.5f);
    float_case(f, "box", false, 2.0f);
    test_body_momentum(f);
    test_body_neighbors(f);
    test_body_dam(f);
    test_body_api(f);
    check("no allocations with bodies", allocs == before);
}

int main(int argc, char **argv) {
    int threads = 1;
    if (argc > 2 && !strcmp(argv[1], "--threads")) { threads = atoi(argv[2]); argv += 2; argc -= 2; }
    const char *only = argc > 1 ? argv[1] : "";
    #define WANT(n) (!*only || !strcmp(only, n))
    srand(1);
    Fluid *f = fluid_create();
    if (!f) return 2;
    fluid_set_threads(f, threads);
    printf("%s build, spacing %.4f m, %d steps per frame, simulation memory: %.2f MB\n",
           FLUID_LEVEL_NAME, (double)DX, STEPS_PER_FRAME, sizeof(Fluid) / 1e6);
    if (WANT("fall"))   test_free_fall(f);
    if (WANT("grid"))   test_neighbors(f);
    if (WANT("kernel")) test_kernel();
    if (WANT("simd"))   test_simd(f);
    if (WANT("threads")) test_threads(f);
    if (WANT("still"))  test_still(f);
    if (WANT("front"))  test_dam_front(f);
    if (WANT("dam"))    test_scene(f, SCENE_DAM);
    if (WANT("drop"))   test_scene(f, SCENE_DROP);
    if (WANT("tools"))  test_tools(f);
    if (WANT("sleep"))  test_sleep(f);
    if (WANT("bodies")) test_bodies(f);
    if (WANT("abuse"))                            // one seed, or 1-5 when none is given
        for (int s = argc > 2 ? atoi(argv[2]) : 1, end = argc > 2 ? s : 5; s <= end; s++)
            test_abuse(f, (unsigned)s, argc > 3 ? atoi(argv[3]) : 3600);
    fluid_destroy(f);
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures != 0;
}
