/* test.c: physics checks for the cloth demo (SPEC 10.3), against references
 * that do not come from the solver itself.
 *
 *   1. A chain hung between two pins settles on the catenary of its length
 *      (headline). The catenary parameter is solved numerically.
 *   2. The tension at the top of a chain hanging from one pin equals the
 *      weight below it.
 *   3. A thread breaks when the load on it reaches its breaking force.
 *   4. The demo's curtain, hanging under its own weight, stretches its longest
 *      thread by less than 5%.
 *   5. The demo's charts, after running the Curtain and the Chain: every
 *      chart has a measured series and every point is finite.
 *   6. The demo's autoplay script (demo_info "autoplay"), played through
 *      demo_pointer at 60 Hz for two loops, tears no thread.
 *   7. The demo's Curtain: the top thread of the middle column carries the
 *      weight below it (the live "Top tension" and "Weight below" metrics).
 *   8. The demo's Chain scene settles on the catenary (the live "Catenary
 *      gap" metric), with the demo's own drag.
 *
 * Checks 1 to 3 use the same solver and material as the demo (cloth.c,
 * cloth.h) in a separate Cloth; checks 4 to 8 run the demo itself through
 * shared/demo.h. Drag only damps motion, so checks 1 to 3 raise it to settle
 * faster: it changes no static shape or force.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cloth.h"
#include "demo.h"
#include "results.h"

#define DT          (1.0f / 60.0f)
#define TEST_DRAG   3.0f  /* 1/s */
#define TEST_BOX    40.0f /* m: a box large enough that no wall is ever touched */

/* The demo's scenes and metrics, as listed in its demo_info. */
#define SCENE_CURTAIN 0
#define SCENE_CHAIN   3
#define M_TOP    4 /* "Top tension", N                                          */
#define M_WEIGHT 5 /* "Weight below", N                                         */
#define M_GAP    6 /* "Catenary gap", % of the span                             */

static Cloth chain;


/* A vertical chain of n links hanging from a pin at (x, top): node 0 is the
 * pin, node k hangs k rest lengths below it. */
static void hang_chain(int n, float x, float top, float breakForce)
{
    cloth_reset(&chain, TEST_BOX, TEST_BOX);
    chain.drag = TEST_DRAG;
    for (int k = 0; k <= n; k++)
        cloth_add_node(&chain, x, top - (float)k * CLOTH_SPACING, k == 0 ? 0.0f : CLOTH_NODE_MASS);
    for (int k = 0; k < n; k++)
        cloth_add_link(&chain, k, k + 1, CLOTH_THREAD, CLOTH_SPACING, CLOTH_THREAD_COMPLIANCE, breakForce);
}

static void check_catenary(void)
{
    const int n = 30;                    /* links                                  */
    const double S = n * CLOTH_SPACING;  /* 7.5 m of chain                         */
    const float xa = 17.0f, xb = 23.0f, yp = 30.0f;
    const double D = xb - xa, xm = 0.5 * (xa + xb);

    /* Start on the straight line between the pins: 0.2 m apart, so every
     * thread is slack and the chain falls into shape on its own. */
    cloth_reset(&chain, TEST_BOX, TEST_BOX);
    chain.drag = TEST_DRAG;
    for (int k = 0; k <= n; k++) {
        float x = xa + (xb - xa) * (float)k / (float)n;
        cloth_add_node(&chain, x, yp, (k == 0 || k == n) ? 0.0f : CLOTH_NODE_MASS);
    }
    for (int k = 0; k < n; k++)
        cloth_add_link(&chain, k, k + 1, CLOTH_THREAD, CLOTH_SPACING, CLOTH_THREAD_COMPLIANCE, 0.0f);
    for (int s = 0; s < 40 * 60; s++) cloth_step(&chain, DT);

    /* The catenary parameter: cloth_catenary_a (cloth.c) solves 2 a sinh(D / 2a)
     * = S by bisection. It is mathematics, not the solver, and the demo's Chain
     * chart uses the same function. */
    const double a = cloth_catenary_a(D, S);
    double gap = 0.0, lowest = yp;
    for (int k = 1; k < n; k++) {
        double y = yp - a * (cosh(D / (2.0 * a)) - cosh((chain.x[k] - xm) / a));
        gap = fmax(gap, fabs(chain.y[k] - y));
        lowest = fmin(lowest, chain.y[k]);
    }
    const double sag = yp - lowest, sagRef = a * (cosh(D / (2.0 * a)) - 1.0);
    const double err = gap / D;
    results_check("Hanging chain vs catenary: sag (error = largest gap / span)", sag, sagRef, err, 0.01,
                  "m", err <= 0.01, 1);
}

static void check_top_tension(void)
{
    const int n = 20;
    hang_chain(n, 20.0f, 30.0f, 0.0f);
    for (int s = 0; s < 15 * 60; s++) cloth_step(&chain, DT);
    const double weight = n * (double)CLOTH_NODE_MASS * chain.gravity;
    const double tension = chain.link[0].force;
    const double err = fabs(tension - weight) / weight;
    results_check("Tension at the top of a hanging chain vs weight below it", tension, weight, err, 0.05,
                  "N", err <= 0.05, 0);
}

static void check_breaking_load(void)
{
    const int n = 10;
    const float breakForce = 5.0f; /* N, every link                            */
    const float rate = 0.25f;      /* N/s: slow, so the chain stays in balance */
    hang_chain(n, 20.0f, 30.0f, breakForce);

    /* Pull the bottom node down harder and harder. The top link carries the
     * pull plus the weight of every node, so it is the one that goes. */
    const double weight = n * (double)CLOTH_NODE_MASS * chain.gravity;
    double load = NAN;
    int top = 0;
    for (int s = 0; s < 60 * 60; s++) {
        const float pull = rate * (float)s * DT;
        chain.fy[n] = -pull;
        cloth_step(&chain, DT);
        if (chain.threadsBroken > 0) {
            load = pull + weight;
            top = !chain.link[0].alive;
            break;
        }
    }
    const double err = fabs(load - breakForce) / breakForce;
    results_check("Load that breaks a thread vs its breaking force", load, breakForce, err, 0.05, "N",
                  top && err <= 0.05, 0);
    if (!top) printf("     (the first thread to break was not the top one)\n");
}

static void check_sheet_stretch(void)
{
    const int nx = 40, ny = 25; /* the demo's sheet (SPEC 10.3)                */
    if (!demo_init(1, 0)) {     /* scene 0: the curtain, pinned along its top */
        results_check("Longest thread in a hanging sheet: stretch", NAN, 0.0, NAN, 0.05, "", 0, 0);
        return;
    }
    for (int s = 0; s < 10 * 60; s++) demo_advance(DT, 0.0f);

    const Cloth *c = cloth_demo();
    double worst = NAN;
    if (c->nodeCount == nx * ny && c->threadsBroken == 0) {
        /* A thread here is a whole column, from the rod to the hem. */
        const double rest = (ny - 1) * (double)CLOTH_SPACING;
        worst = 0.0;
        for (int i = 0; i < nx; i++) {
            double len = 0.0;
            for (int j = 0; j + 1 < ny; j++) {
                int a = j * nx + i, b = a + nx;
                len += hypot(c->x[b] - c->x[a], c->y[b] - c->y[a]);
            }
            worst = fmax(worst, len / rest - 1.0);
        }
    } else {
        printf("     (the curtain lost threads while hanging, or is not 40 x 25)\n");
    }
    results_check("Longest thread in a hanging sheet: stretch", worst, 0.0, worst, 0.05, "of rest length",
                  worst <= 0.05, 0);
}

static void run_demo(double seconds)
{
    const int steps = (int)(seconds * 60.0 + 0.5);
    for (int s = 0; s < steps; s++) demo_advance(DT, 0.0f);
}

/* Every chart the frame reports has a measured series with points, and every
 * point of every series is finite. The Curtain shows two charts (column
 * tension, thread load), the Chain one (chain vs catenary). */
static void check_charts(void)
{
    static const int scenes[2] = {SCENE_CURTAIN, SCENE_CHAIN};
    static const int expected[2] = {2, 1};
    int problems = 0, charts = 0;
    for (int si = 0; si < 2; si++) {
        if (!demo_init(1, scenes[si])) {
            printf("     (demo_init(1, %d) failed)\n", scenes[si]);
            problems++;
            continue;
        }
        run_demo(5.0);
        const DemoFrame *f = demo_frame();
        if (f->chart_count != expected[si]) {
            printf("     (scene %d shows %d charts, expected %d)\n", scenes[si], (int)f->chart_count, expected[si]);
            problems++;
        }
        for (int ci = 0; ci < f->chart_count && ci < DEMO_MAX_CHARTS; ci++) {
            const DemoChart *c = &f->charts[ci];
            charts++;
            if (c->series_count < 1 || c->series[0].count < 1 || !c->series[0].data) {
                printf("     (scene %d chart %d (info %d) has no measured points)\n", scenes[si], ci, (int)c->info);
                problems++;
            }
            for (int k = 0; k < c->series_count && k < DEMO_MAX_SERIES; k++) {
                const DemoSeries *sr = &c->series[k];
                for (int p = 0; sr->data && p < 2 * sr->count; p++)
                    if (!isfinite(sr->data[p])) problems++;
            }
            if (!isfinite(c->x0) || !isfinite(c->x1) || !isfinite(c->y0) || !isfinite(c->y1)) problems++;
        }
    }
    results_check("Charts after running Curtain and Chain: empty or non-finite", (double)problems, 0.0,
                  (double)problems, 0.0, "problems", problems == 0 && charts == 3, 0);
}

/* ---- The autoplay script, read from demo_info as the page reads it -------------------- */

typedef struct Key {
    double t, x, y;
    int    b;
} Key;

/* Reads a number that follows "name": in [p, end); returns 0 if missing. */
static int json_number(const char *p, const char *end, const char *name, double *out)
{
    char pat[16];
    snprintf(pat, sizeof pat, "\"%s\":", name);
    const char *q = strstr(p, pat);
    if (!q || q >= end) return 0;
    char *stop = NULL;
    *out = strtod(q + strlen(pat), &stop);
    return stop != q + strlen(pat);
}

/* Fills keys from demo_info's "autoplay"; returns the key count (0 if none). */
static int read_autoplay(Key *keys, int cap, double *loop)
{
    const char *info = demo_info();
    const char *a = strstr(info, "\"autoplay\":");
    if (!a) return 0;
    const char *end = strstr(a, "]}");
    if (!end || !json_number(a, end, "loop_s", loop)) return 0;
    int n = 0;
    const char *p = strstr(a, "\"keys\":");
    while (p && n < cap) {
        p = strchr(p, '{');
        if (!p || p > end) break;
        const char *close = strchr(p, '}');
        if (!close) break;
        double t, x, y, b;
        if (!json_number(p, close, "t", &t) || !json_number(p, close, "x", &x) || !json_number(p, close, "y", &y) ||
            !json_number(p, close, "b", &b))
            return 0;
        keys[n++] = (Key){t, x, y, (int)b};
        p = close + 1;
    }
    return n;
}

/* The pointer at time t, played as the page and tools/iface_test.c play it:
 * nothing held before the first key, x and y linear between keys, the buttons
 * of the key before. */
static void autoplay_at(const Key *k, int n, double t, float *x, float *y, int *b)
{
    if (t < k[0].t) {
        *x = (float)k[0].x;
        *y = (float)k[0].y;
        *b = 0;
        return;
    }
    int i = 0;
    while (i + 1 < n && k[i + 1].t <= t) i++;
    double u = 0.0;
    if (i + 1 < n && k[i + 1].t > k[i].t) u = (t - k[i].t) / (k[i + 1].t - k[i].t);
    const Key *nx = i + 1 < n ? &k[i + 1] : &k[i];
    *x = (float)(k[i].x + (nx->x - k[i].x) * u);
    *y = (float)(k[i].y + (nx->y - k[i].y) * u);
    *b = k[i].b;
}

/* The page loops the autoplay while the visitor is idle, so it must never tear
 * the curtain at the default strength. Two loops at 60 Hz, released at
 * loop_s, in scene 0 with the default tool (Pull). */
static void check_autoplay(void)
{
    static Key keys[64];
    double loop = 0.0;
    const int n = read_autoplay(keys, 64, &loop);
    double peak = NAN;
    int broken = -1;
    if (n > 0 && loop > 0.0 && demo_init(1, SCENE_CURTAIN)) {
        demo_set_param(0, 0.0f); /* the Pull tool, the default */
        const Cloth *c = cloth_demo();
        const int frames = (int)ceil(loop * 60.0);
        peak = 0.0;
        for (int l = 0; l < 2; l++) {
            for (int k = 0; k <= frames; k++) {
                float x, y;
                int b;
                autoplay_at(keys, n, (double)k / 60.0, &x, &y, &b);
                if (k == frames) b = 0; /* released at loop_s */
                demo_pointer(0, x, y, b);
                demo_advance(DT, 0.0f);
                peak = fmax(peak, c->peakRatio);
            }
        }
        broken = c->threadsBroken;
    } else {
        printf("     (no autoplay script in demo_info, or the Curtain did not load)\n");
    }
    results_check("Autoplay, two loops: highest thread load (no thread may break)", 100.0 * peak, 100.0, peak, 1.0,
                  "of strength", broken == 0 && peak < 1.0, 0);
    if (broken > 0) printf("     (%d threads broke)\n", broken);
}

/* The Curtain's live metrics after it settles: the top thread of the middle
 * column against the weight below it. Same tolerance as check 2. The shear
 * and bend links carry the rest (a few per cent; see README.md). */
static void check_curtain_tension(void)
{
    double top = NAN, weight = NAN;
    if (demo_init(1, SCENE_CURTAIN)) {
        run_demo(10.0);
        const DemoFrame *f = demo_frame();
        if (f->metric_count > M_WEIGHT) {
            top = f->metrics[M_TOP];
            weight = f->metrics[M_WEIGHT];
        }
    }
    const double err = fabs(top - weight) / weight;
    results_check("Curtain: top thread of the middle column vs weight below", top, weight, err, 0.05, "N",
                  err <= 0.05, 0);
}

/* The Chain scene's live "Catenary gap" after it settles with the demo's own
 * drag (0.8 /s). Same tolerance as check 1: 1% of the span. */
static void check_chain_scene(void)
{
    double gap = NAN;
    if (demo_init(1, SCENE_CHAIN)) {
        run_demo(30.0);
        const DemoFrame *f = demo_frame();
        if (f->metric_count > M_GAP) gap = f->metrics[M_GAP] / 100.0;
    }
    results_check("Chain scene vs catenary (largest gap / span)", gap, 0.0, gap, 0.01, "of span", gap <= 0.01, 0);
}

int main(void)
{
    results_begin("cloth");
    check_catenary();
    check_top_tension();
    check_breaking_load();
    check_sheet_stretch();
    check_charts();
    check_autoplay();
    check_curtain_tension();
    check_chain_scene();
    return results_end();
}
