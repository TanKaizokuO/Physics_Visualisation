/* test.c: physics checks for the destruction demo (SPEC 10.5, small version).
 *
 *   1. The Towers scene, run through shared/demo.h, stands for 60 s: no bond
 *      breaks (exact), and its highest circle stays where it settled.
 *   2. Headline: a bonded strip hung from its top row, with a heavy grip at
 *      its bottom, comes apart when the weight below a row of bonds reaches
 *      the sum of their breaking forces, each times the cosine of its angle to
 *      the pull (10%). The weight is raised by slowly raising gravity, which
 *      the engine applies in every substep, so the load grows smoothly.
 *   3. Momentum is conserved through a collision with gravity off (0.1%).
 *   4. The demo's live charts (interface version 2): in the Wall scene, driven
 *      by the autoplay keyframes exactly as the page plays them, and in the
 *      Strip test scene, every chart the frame reports is the designed one
 *      (index, series count), its measured series is filled and every point
 *      is finite (exact).
 *   5. The autoplay's press grabs the wrecking ball and the swing it lets go
 *      breaks bonds (at least one).
 *   6. The Strip test scene, through shared/demo.h, comes apart where its
 *      chart says: the weight hung at its last point against the predicted
 *      breaking load the scene reports (10%, the headline's tolerance, since
 *      it is the same strip; a check of the scene and its chart, not a second
 *      headline).
 *
 * Why the strip is the headline: it is the only check that tests breaking
 * itself, the thing this demo is about; the tower check is pass or fail, and
 * momentum conservation is the engine's general property, already shown by
 * the Circles demo.
 *
 * Why this strip gives a clean reference. Rows are horizontal and the pull is
 * vertical, so every bond across a row interface is a diagonal at 30 degrees
 * to the pull (horizontal bonds do not cross it). Even rows hold `cols`
 * circles and odd rows one fewer, so the strip is mirror symmetric. Under a
 * vertical pull, a uniform stretch with every diagonal at the same tension is
 * an exact equilibrium if the even rows keep their length: both diagonals of
 * an even row's end circle pull it inwards, and something along the row must
 * push back without giving. Contacts give (they leave 1 mm of overlap alone)
 * and so do the horizontal bonds, which are springs; left to them, the even
 * rows narrow at their ends, the outermost diagonals go slack by part of
 * their stretch and their neighbours take more. So the even rows' horizontal
 * bonds are rods here (rigid, unbreakable; they cross no interface). Then all
 * bonds of an interface reach their breaking force together, and the
 * interface below the anchored top row, which carries the most weight, opens
 * at weight = sum(F_break cos 30 deg). See README.md for the first run, made
 * without the rods.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bonds.h"
#include "demo.h"
#include "pe.h"
#include "results.h"

#define SCENE_WALL    0     /* demo.c's scene list: Wall, Towers, Bridge, Strip test */
#define SCENE_TOWERS  1
#define SCENE_STRIP   3
#define DEMO_STRENGTH 50.0f /* demo.c's default bond strength, N              */
#define CHART_PEAK    0     /* demo.c's "charts" list                          */
#define CHART_INTACT  1
#define CHART_STRIP   2
#define METRIC_BROKEN  2    /* demo.c's "metrics" list                         */
#define METRIC_PREDICT 6
#define BRICK_RADIUS_MAX 0.15f /* bricks are DX_RADIUS; the ball is 0.3 m or more */

static PeId ids[512];

/* Height of the highest brick (any body smaller than the ball). */
static float highest_brick(const PeWorld *w)
{
    float top = -INFINITY;
    for (int s = 0; s < w->slotCount; s++)
        if (pe_id_at(w, s) && w->body[s].radius < BRICK_RADIUS_MAX) top = fmaxf(top, w->body[s].y);
    return top;
}

static void check_tower(void)
{
    if (!demo_init(1, SCENE_TOWERS)) {
        results_check("Bonded towers standing for 60 s: bonds lost", NAN, 0.0, NAN, 0.0, "bonds", 0, 0);
        return;
    }
    const PeWorld *w = destruction_world();
    const DxBonds *b = destruction_bonds();
    const int made = b->count;

    /* The first second lets the stack settle onto its bonds and contacts
     * (a few millimetres); "stays up" is measured from there. */
    for (int s = 0; s < 60; s++) demo_advance(PE_DT, 0.0f);
    const float settled = highest_brick(w);
    for (int s = 60; s < 3600; s++) demo_advance(PE_DT, 0.0f);
    const float drop = settled - highest_brick(w);

    const int lost = made - b->alive;
    results_check("Bonded towers standing for 60 s: bonds lost", lost, 0.0, lost, 0.0, "bonds",
                  made > 0 && lost == 0, 0);
    results_check("Bonded towers standing for 60 s: fall of the highest circle", drop, 0.0, fabs(drop), 0.02,
                  "m", fabs(drop) <= 0.02, 0);
}

/* ---- The strip ------------------------------------------------------------------ */

static DxStrip strip;

static void check_strip(void)
{
    PeWorld *w = destruction_world();
    DxBonds *b = destruction_bonds();
    const float x0 = 9.5f, y0 = 4.0f;
    pe_init(w, 20.0f, 20.0f);
    w->substeps = DX_SUBSTEPS;
    w->gravityY = w->lastGravityY = 0.0f;
    w->sleeping = false;
    const int light = pe_add_material(w, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = 1.0f});
    const int heavy =
        pe_add_material(w, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = DX_STRIP_GRIP_DENSITY});
    /* bonds.c builds the strip as described at the top of this file: grip
     * bonds unbreakable, even rows held at their length by rods, the top row
     * hung by rods in a V. The reference is the interface under the top row. */
    dx_strip_build(w, b, &strip, x0, y0, light, heavy, DEMO_STRENGTH);
    const double reference = dx_strip_reference(b, &strip), hung = strip.hung;

    /* Raise gravity from 0, reaching the predicted breaking value after
     * about 12 s: slow next to the strip's own sway (about 2 Hz). */
    const double gPredicted = reference / hung, rate = gPredicted / 12.0;
    double measured = NAN;
    for (int s = 1; s <= 30 * 60; s++) {
        const float gNow = (float)(rate * s * PE_DT);
        w->gravityY = -gNow;
        pe_step(w);
        dx_measure(w, b);
        if (dx_break(w, b) == 0 || dx_strip_attached(b, &strip)) continue;
        /* The load that opened it: the weight of everything now cut off. */
        measured = gNow * dx_strip_mass(w, &strip, 0);
        break;
    }
    const double err = fabs(measured - reference) / reference;
    results_check("Load that pulls a bonded strip apart vs sum of F_break cos(angle)", measured, reference, err,
                  0.10, "N", err <= 0.10, 1);
}

/* ---- Momentum ------------------------------------------------------------------- */

static void momentum(const PeWorld *w, double *px, double *py)
{
    *px = *py = 0.0;
    for (int s = 0; s < w->slotCount; s++) {
        PeId id = pe_id_at(w, s);
        if (!id) continue;
        double m = pe_mass(w, id);
        *px += m * w->body[s].vx;
        *py += m * w->body[s].vy;
    }
}

static void check_momentum(void)
{
    PeWorld *w = destruction_world();
    DxBonds *b = destruction_bonds();
    /* A big empty world: nothing reaches a wall within the second simulated. */
    pe_init(w, 48.0f, 48.0f);
    w->substeps = DX_SUBSTEPS;
    w->gravityY = w->lastGravityY = 0.0f;
    w->sleeping = false; /* a sleeper has no inverse mass and would soak up momentum */
    int brick = pe_add_material(w, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = 1.0f});
    int heavy = pe_add_material(w, (PeMaterial){.friction = 0.4f, .restitution = 0.1f, .density = 5.0f});
    dx_bonds_reset(b);
    int n = dx_lattice(w, 23.0f, 23.0f, 8, 8, DX_RADIUS, brick, NULL, NULL, ids, 512);
    dx_bond_all(w, b, ids, n, DEMO_STRENGTH);

    /* The demo's wrecking ball, 0.3 m from the block, a little above its
     * middle so the block spins as well as breaks. */
    PeBodyDef d = pe_body_def(22.9f - 0.3f - 0.6f, 23.75f, 0.6f);
    d.vx = 6.0f;
    d.material = (uint8_t)heavy;
    PeId ball = pe_spawn(w, &d);

    double p0x, p0y, p1x, p1y;
    momentum(w, &p0x, &p0y);
    for (int s = 0; s < 60; s++) {
        pe_step(w);
        dx_measure(w, b);
        dx_break(w, b);
    }
    momentum(w, &p1x, &p1y);
    const double p0 = hypot(p0x, p0y), change = hypot(p1x - p0x, p1y - p0y);
    const double err = change / p0;
    /* The check means nothing unless the ball really hit the block. */
    const PeBody *bb = pe_get(w, ball);
    const double given = bb ? 1.0 - pe_mass(w, ball) * bb->vx / p0x : 0.0;
    results_check("Momentum through a collision, gravity off (error = change / start)", hypot(p1x, p1y), p0, err,
                  0.001, "kg m/s", err <= 0.001 && given > 0.05, 0);
    if (!(given > 0.05)) printf("     (the ball passed on only %.1f%% of its momentum)\n", 100.0 * given);
}

/* ---- Charts, autoplay and the Strip test scene ----------------------------------- */

/* Problems found in the frame's charts against the design: `want` lists the
 * chart indexes expected, in order, and `series` their series counts. */
static int chart_problems(const DemoFrame *f, const int *want, const int *series, int n, const char *scene)
{
    int bad = 0;
    if (f->chart_count != n) {
        printf("     (%s: %d charts, expected %d)\n", scene, (int)f->chart_count, n);
        return 1;
    }
    for (int i = 0; i < n; i++) {
        const DemoChart *c = &f->charts[i];
        if (c->kind != DEMO_CHART_LINE || c->info != want[i] || c->series_count != series[i]) {
            printf("     (%s: chart %d is kind %d, info %d, %d series; expected info %d, %d series)\n", scene, i,
                   (int)c->kind, (int)c->info, (int)c->series_count, want[i], series[i]);
            bad++;
            continue;
        }
        if (!isfinite(c->x0) || !isfinite(c->y0) || !isfinite(c->x1) || !isfinite(c->y1)) bad++;
        if (c->series[0].count <= 0) {
            printf("     (%s: chart %d's measured series is empty)\n", scene, i);
            bad++;
        }
        if (series[i] > 1 && c->series[1].count != 2) {
            printf("     (%s: chart %d's reference has %d points, expected 2)\n", scene, i, (int)c->series[1].count);
            bad++;
        }
        for (int s = 0; s < c->series_count; s++) {
            const DemoSeries *sr = &c->series[s];
            if (sr->count > 0 && !sr->data) bad++;
            for (int k = 0; sr->data && k < 2 * sr->count; k++)
                if (!isfinite(sr->data[k])) {
                    printf("     (%s: chart %d series %d point %d is not finite)\n", scene, i, s, k / 2);
                    bad++;
                    break;
                }
        }
    }
    return bad;
}

/* Pointer state at time t of the autoplay loop, as the page plays it (see
 * shared/demo.h): x and y linear between keys, the buttons of the key
 * before, nothing held before the first key. */
static void autoplay_at(const float *k, int n, double t, float *x, float *y, int *b)
{
    if (t < k[0]) {
        *x = k[1];
        *y = k[2];
        *b = DEMO_BUTTON_NONE;
        return;
    }
    int i = 0;
    while (i + 1 < n && k[4 * (i + 1)] <= t) i++;
    const int j = i + 1 < n ? i + 1 : i;
    const double a = j > i && k[4 * j] > k[4 * i] ? (t - k[4 * i]) / (k[4 * j] - k[4 * i]) : 0.0;
    *x = (float)(k[4 * i + 1] + (k[4 * j + 1] - k[4 * i + 1]) * a);
    *y = (float)(k[4 * i + 2] + (k[4 * j + 2] - k[4 * i + 2]) * a);
    *b = (int)k[4 * i + 3];
}

static void check_charts(void)
{
    int bad = 0;

    /* The Wall scene, one autoplay loop at 60 events a second. */
    int keys = 0;
    float loop = 0.0f;
    const float *k = destruction_autoplay(&keys, &loop);
    int grabbed = 0, released = 0, held = 0;
    float brokenAtRelease = 0.0f, brokenAtEnd = 0.0f;
    if (!demo_init(1, SCENE_WALL) || keys < 1) {
        bad++;
    } else {
        const PeWorld *w = destruction_world();
        const int frames = (int)ceilf(loop * 60.0f);
        for (int f = 0; f <= frames; f++) {
            float x, y;
            int b;
            autoplay_at(k, keys, f / 60.0, &x, &y, &b);
            if (f == frames) b = DEMO_BUTTON_NONE; /* the page releases at loop_s */
            demo_pointer(0, x, y, b);
            demo_advance(PE_DT, 0.0f);
            const DemoFrame *fr = demo_frame();
            if (b && w->drag.active) grabbed = 1;
            if (held && !b && !released) {
                released = 1;
                brokenAtRelease = fr->metrics[METRIC_BROKEN];
            }
            held = b != 0;
            brokenAtEnd = fr->metrics[METRIC_BROKEN];
        }
        static const int wallCharts[2] = {CHART_PEAK, CHART_INTACT}, wallSeries[2] = {2, 1};
        bad += chart_problems(demo_frame(), wallCharts, wallSeries, 2, "Wall");
    }

    /* The Strip test scene until its chart stops growing (it comes apart),
     * at most 20 s. */
    double weightAtBreak = NAN, predicted = NAN;
    if (!demo_init(1, SCENE_STRIP)) {
        bad++;
    } else {
        int last = -1, still = 0;
        for (int f = 0; f < 20 * 60 && still < 30; f++) {
            demo_advance(PE_DT, 0.0f);
            const DemoFrame *fr = demo_frame();
            const int n = fr->chart_count > 0 ? fr->charts[0].series[0].count : 0;
            still = n == last ? still + 1 : 0;
            last = n;
        }
        const DemoFrame *fr = demo_frame();
        static const int stripCharts[1] = {CHART_STRIP}, stripSeries[1] = {2};
        bad += chart_problems(fr, stripCharts, stripSeries, 1, "Strip test");
        const DemoSeries *m = fr->chart_count > 0 ? &fr->charts[0].series[0] : NULL;
        if (still >= 30 && m && m->count > 0) weightAtBreak = m->data[2 * m->count - 2];
        predicted = fr->metrics[METRIC_PREDICT];
    }

    results_check("Charts: designed charts, measured series filled, points finite", bad, 0.0, bad, 0.0, "problems",
                  bad == 0, 0);
    const double broken = brokenAtEnd - brokenAtRelease;
    const int swung = grabbed && released && broken >= 1.0;
    results_check("Autoplay (Wall): bonds broken by the swing it lets go, at least 1", broken, 1.0, swung ? 0.0 : 1.0,
                  0.0, "bonds", swung, 0);
    if (!grabbed) printf("     (the autoplay's press did not grab the wrecking ball)\n");
    const double err = fabs(weightAtBreak - predicted) / predicted;
    results_check("Strip test scene: weight hung when it came apart vs predicted", weightAtBreak, predicted, err, 0.10,
                  "N", err <= 0.10, 0);
}

int main(void)
{
    results_begin("destruction");
    check_tower();
    check_strip();
    check_momentum();
    check_charts();
    return results_end();
}
