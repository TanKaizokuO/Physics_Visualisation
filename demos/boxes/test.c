/* test.c: physics checks for the boxes demo, stages D1 to D5 of SPEC 10.5
 * ("Full version: boxes"), recorded with shared/results.h (SPEC 12.2).
 *
 *   D1  One box on a slope slides only when tan(angle) is above its friction
 *       coefficient: checked on both sides of the threshold, at 2% and at
 *       0.5% from it. Above it, the acceleration must be g (sin - mu cos).
 *       (headline: the slide at tan = 1.02 mu)
 *   D2  Box against box with gravity off: momentum is conserved (0.1%) and
 *       nothing sinks in deeply; a head-on hit bounces with the set
 *       restitution.
 *   D3  Ten boxes stacked stand for 60 s with sleeping off, then fall asleep
 *       once it is on; and the demo's Tall stack scene stands for 60 s.
 *   D4  A joint breaks within 5% of its set load, pulled down and sideways.
 *   D5  Cutting keeps the total mass exactly, and momentum, angular momentum,
 *       kinetic energy and the centre of mass up to rounding; also through
 *       the demo's Cut tool.
 *
 * D1 to D5 drive rb.c directly, the same engine demo.c steps, with exact
 * double-precision set-ups; two checks go through shared/demo.h.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "boxes.h"
#include "demo.h"
#include "rb.h"
#include "results.h"
#include "rng.h"

#define G    9.81
#define SEED 20261230u

static RbWorld W; /* every check builds its own world here */

/* ---- D1: the friction threshold on a slope ------------------------------------------- */

typedef struct Slide {
    double distance;     /* m along the slope from 1 s to 5 s               */
    double acceleration; /* m/s^2 from the speeds at 1 s and 5 s            */
    double reference;    /* g (sin - mu cos)                                */
} Slide;

/* A 0.5 m box with friction mu on a slope with tan(angle) = ratio * mu; the
 * slope's coefficient is 1 and pairs take the smaller, so mu rules. Sleeping
 * is off, so a slow start cannot be mistaken for rest. */
static Slide slide(double mu, double ratio)
{
    const double th = atan(ratio * mu), run = 20.0, height = run * tan(th);
    rb_world_init(&W);
    W.sleeping = 0;
    W.gy = -G;
    const double tri[6] = { 0.0, 0.0, run, 0.0, 0.0, height };
    rb_add_polygon(&W, RB_STATIC, tri, 3, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0);
    const double ux = cos(th), uy = -sin(th), nx = sin(th), ny = cos(th), hh = 0.25, d = 6.0;
    const int b = rb_add_box(&W, RB_DYNAMIC, d * ux + nx * (hh + 0.001), height + d * uy + ny * (hh + 0.001), hh, hh,
                             -th, 1.0, mu, 0.0);
    /* It starts 1 mm above the slope, so the first second (the drop and the
     * first contacts) is left out of both measures. */
    double v1 = 0.0, xs1 = 0.0, ys1 = 0.0;
    for (int s = 1; s <= 300; s++) {
        rb_step(&W);
        if (s == 60) {
            v1 = W.body[b].vx * ux + W.body[b].vy * uy;
            xs1 = W.body[b].x;
            ys1 = W.body[b].y;
        }
    }
    const double v5 = W.body[b].vx * ux + W.body[b].vy * uy;
    Slide r;
    r.distance = (W.body[b].x - xs1) * ux + (W.body[b].y - ys1) * uy;
    r.acceleration = (v5 - v1) / 4.0;
    r.reference = G * (sin(th) - mu * cos(th));
    return r;
}

static void check_slope(void)
{
    const double mu = 0.5;
    static const double below[2] = { 0.98, 0.995 }, above[2] = { 1.02, 1.005 };
    for (int k = 0; k < 2; k++) {
        char name[96];
        const Slide s = slide(mu, below[k]);
        snprintf(name, sizeof name, "D1 slope at tan = %.3f mu: distance slid from 1 s to 5 s (sticks)", below[k]);
        results_check(name, s.distance, 0.0, fabs(s.distance), 0.001, "m", fabs(s.distance) <= 0.001, 0);
        const Slide m = slide(mu, above[k]);
        const double err = fabs(m.acceleration - m.reference) / m.reference;
        snprintf(name, sizeof name, "D1 slope at tan = %.3f mu: acceleration vs g (sin - mu cos)", above[k]);
        results_check(name, m.acceleration, m.reference, err, 0.05, "m/s^2", err <= 0.05 && m.distance > 0.0,
                      k == 0);
    }
}

/* ---- D2: box against box ------------------------------------------------------------------- */

static void check_collision(void)
{
    rb_world_init(&W);
    W.gx = W.gy = 0.0;
    W.sleeping = 0;
    const int a = rb_add_box(&W, RB_DYNAMIC, 0.0, 0.0, 0.25, 0.25, 0.3, 1.0, 0.6, 0.0);
    const int b = rb_add_box(&W, RB_DYNAMIC, 1.5, 0.15, 0.4, 0.2, 0.0, 1.0, 0.6, 0.0);
    W.body[a].vx = 12.0; /* hits off centre, turning: friction and rotation take part */
    W.body[a].w = 1.0;
    double p0x, p0y, p1x, p1y;
    rb_momentum(&W, &p0x, &p0y);
    W.deepest = 0.0;
    for (int s = 0; s < 120; s++) rb_step(&W);
    rb_momentum(&W, &p1x, &p1y);
    const double p0 = hypot(p0x, p0y), err = hypot(p1x - p0x, p1y - p0y) / p0;
    const double given = W.body[b].m * hypot(W.body[b].vx, W.body[b].vy) / p0;
    results_check("D2 box against box, gravity off: momentum (error = change / start)", hypot(p1x, p1y), p0, err,
                  0.001, "kg m/s", err <= 0.001 && given > 0.1, 0);
    if (!(given > 0.1)) printf("     (the struck box got only %.1f%% of the momentum)\n", 100.0 * given);
    results_check("D2 box against box at 12 m/s: deepest overlap", W.deepest, 0.0, W.deepest, 0.01, "m",
                  W.deepest <= 0.01, 0);

    /* head-on, faces parallel, no friction, restitution 0.5: equal masses
     * leave at (1 - e) / 2 and (1 + e) / 2 of the speed */
    rb_world_init(&W);
    W.gx = W.gy = 0.0;
    W.sleeping = 0;
    const int c = rb_add_box(&W, RB_DYNAMIC, 0.0, 0.0, 0.25, 0.25, 0.0, 1.0, 0.0, 0.5);
    const int d = rb_add_box(&W, RB_DYNAMIC, 1.5, 0.0, 0.25, 0.25, 0.0, 1.0, 0.0, 0.5);
    W.body[c].vx = 4.0;
    for (int s = 0; s < 60; s++) rb_step(&W);
    const double e = (W.body[d].vx - W.body[c].vx) / 4.0, eerr = fabs(e - 0.5) / 0.5;
    results_check("D2 head-on bounce: separation / approach speed (restitution 0.5)", e, 0.5, eerr, 0.02, "", eerr <= 0.02,
                  0);
}

/* ---- D3: stacks ------------------------------------------------------------------------------ */

static void check_stack(void)
{
    rb_world_init(&W);
    W.sleeping = 0;
    W.gy = -G;
    rb_add_box(&W, RB_STATIC, 8.0, -0.5, 9.0, 0.5, 0.0, 0.0, 1.0, 0.0);
    Rng rng;
    rng_seed(&rng, SEED);
    int id[10];
    for (int i = 0; i < 10; i++)
        id[i] = rb_add_box(&W, RB_DYNAMIC, 8.0 + (double)rng_range(&rng, -0.01f, 0.01f), 0.25 + 0.5 * i, 0.25, 0.25,
                           0.0, 1.0, 0.6, 0.0);
    double x1[10], top1 = 0.0, drift = 0.0;
    for (int s = 1; s <= 3600; s++) {
        rb_step(&W);
        if (s == 60) {
            for (int i = 0; i < 10; i++) x1[i] = W.body[id[i]].x;
            top1 = W.body[id[9]].y;
        }
        if (s > 60 && s % 60 == 0)
            for (int i = 0; i < 10; i++) drift = fmax(drift, fabs(W.body[id[i]].x - x1[i]));
    }
    const double sink = fabs(W.body[id[9]].y - top1);
    results_check("D3 ten boxes, sleeping off: largest sideways drift from 1 s to 60 s", drift, 0.0, drift, 0.01, "m",
                  drift <= 0.01, 0);
    results_check("D3 ten boxes, sleeping off: top box height change from 1 s to 60 s", sink, 0.0, sink, 0.01, "m",
                  sink <= 0.01, 0);

    W.sleeping = 1;
    int steps = 0;
    while (steps < 600 && rb_asleep_count(&W) < 10) {
        rb_step(&W);
        steps++;
    }
    const double t_sleep = steps * W.dt;
    const int all = rb_asleep_count(&W) == 10;
    results_check("D3 ten boxes: time to fall asleep once sleeping is on", t_sleep, RB_SLEEP_TIME, t_sleep, 2.0, "s",
                  all && t_sleep <= 2.0, 0);
}

/* The demo's Tall stack scene (columns of 10, 15 and 20 boxes) through
 * shared/demo.h with default parameters: 60 s, then every box asleep and the
 * highest corner where it was at 1 s. */
static void check_demo_stack(void)
{
    if (!demo_init(SEED, BOXES_SCENE_STACK)) {
        results_check("D3 Tall stack scene stands 60 s: highest corner change", NAN, 0.0, NAN, 0.02, "m", 0, 0);
        return;
    }
    RbWorld *w = boxes_world();
    double top1 = 0.0;
    for (int s = 1; s <= 3600; s++) {
        demo_advance(1.0f / 60.0f, 0.0f);
        if (s == 60) {
            for (int i = 0; i < w->body_count; i++)
                if (w->body[i].alive && w->body[i].type == RB_DYNAMIC)
                    for (int k = 0; k < w->body[i].n; k++) top1 = fmax(top1, w->body[i].wy[k]);
        }
    }
    double top = 0.0;
    int boxes = 0;
    for (int i = 0; i < w->body_count; i++)
        if (w->body[i].alive && w->body[i].type == RB_DYNAMIC) {
            boxes++;
            for (int k = 0; k < w->body[i].n; k++) top = fmax(top, w->body[i].wy[k]);
        }
    const int asleep = rb_asleep_count(w);
    const double change = fabs(top - top1);
    results_check("D3 Tall stack scene (10, 15, 20 boxes) after 60 s: highest corner change", top, top1, change, 0.02,
                  "m", change <= 0.02 && asleep == boxes && boxes == 45, 0);
    if (asleep != boxes) printf("     (%d of %d boxes asleep)\n", asleep, boxes);
}

/* ---- D4: breakable joints ---------------------------------------------------------------- */

/* A 0.4 m box hangs by a joint at the middle of its top edge from a static
 * block 0.3 m above (clear of the box's corners however it turns), breaking
 * force 20 N. After 1 s at rest a force on its centre grows at 2 N/s,
 * downwards or sideways; returns the joint's load at the step it broke
 * (weight plus pull, as vectors), or NAN. Slow enough to be quasi-static. */
static double break_load(int sideways, double strength)
{
    rb_world_init(&W);
    W.sleeping = 0;
    W.gy = -G;
    const int anchor = rb_add_box(&W, RB_STATIC, 0.0, 5.4, 0.1, 0.1, 0.0, 0.0, 1.0, 0.0);
    const int b = rb_add_box(&W, RB_DYNAMIC, 0.0, 4.8, 0.2, 0.2, 0.0, 1.0, 0.6, 0.0);
    const int j = rb_add_joint(&W, anchor, b, 0.0, 5.0, strength);
    const double m = W.body[b].m;
    for (int s = 0; s < 60; s++) rb_step(&W);
    if (!W.joint[j].alive) return NAN;
    for (int s = 1; s <= 60 * 60; s++) {
        const double f = 2.0 * s / 60.0;
        W.body[b].fx = sideways ? f : 0.0;
        W.body[b].fy = sideways ? 0.0 : -f;
        rb_step(&W);
        if (!W.joint[j].alive) return sideways ? hypot(f, m * G) : m * G + f;
    }
    return NAN;
}

static void check_joints(void)
{
    const double set = 20.0;
    const double down = break_load(0, set), side = break_load(1, set);
    const double e1 = fabs(down - set) / set, e2 = fabs(side - set) / set;
    results_check("D4 joint pulled down: load at which it breaks", down, set, e1, 0.05, "N", e1 <= 0.05, 0);
    results_check("D4 joint pulled sideways: load at which it breaks", side, set, e2, 0.05, "N", e2 <= 0.05, 0);
}

/* ---- D5: pre-cut pieces ---------------------------------------------------------------------- */

static void centre_of_mass(const RbWorld *w, double *x, double *y)
{
    double sx = 0.0, sy = 0.0, m = 0.0;
    for (int i = 0; i < w->body_count; i++) {
        const RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        sx += b->m * b->x;
        sy += b->m * b->y;
        m += b->m;
    }
    *x = sx / m;
    *y = sy / m;
}

static void check_cut(void)
{
    rb_world_init(&W);
    W.gx = W.gy = 0.0;
    W.sleeping = 0;
    const int a = rb_add_box(&W, RB_DYNAMIC, 1.0, 2.0, 0.5, 0.25, 0.4, 1.0, 0.6, 0.0);
    const int b = rb_add_box(&W, RB_DYNAMIC, 4.0, 2.2, 0.3, 0.3, -0.2, 2.0, 0.6, 0.0);
    const int c = rb_add_box(&W, RB_DYNAMIC, 2.5, 4.0, 0.6, 0.15, 1.1, 1.5, 0.6, 0.0);
    W.body[a].vx = 2.0;
    W.body[a].vy = 1.0;
    W.body[a].w = 3.0;
    W.body[b].vx = -1.0;
    W.body[b].vy = 0.5;
    W.body[b].w = -1.0;
    W.body[c].vy = -0.7;
    W.body[c].w = 2.0;

    const double m0 = rb_total_mass(&W), l0 = rb_angular_momentum(&W), k0 = rb_kinetic_energy(&W);
    double p0x, p0y, c0x, c0y;
    rb_momentum(&W, &p0x, &p0y);
    centre_of_mass(&W, &c0x, &c0y);
    const int bodies0 = rb_dynamic_count(&W);

    /* one cut across the first box, then 40 attempts at random lines through
     * random bodies (some are refused: pieces too small, too many vertices) */
    int cuts = rb_cut(&W, a, 0.0, 1.5, 2.0, 2.6) >= 0;
    Rng rng;
    rng_seed(&rng, SEED);
    for (int k = 0; k < 40; k++) {
        const int i = rng_int(&rng, 0, W.body_count - 1);
        if (!W.body[i].alive) continue;
        const double ang = (double)rng_range(&rng, 0.0f, 3.14159265f), off = (double)rng_range(&rng, -0.1f, 0.1f);
        const double x = W.body[i].x + off * sin(ang), y = W.body[i].y - off * cos(ang);
        if (rb_cut(&W, i, x - cos(ang), y - sin(ang), x + cos(ang), y + sin(ang)) >= 0) cuts++;
    }
    const double m1 = rb_total_mass(&W), l1 = rb_angular_momentum(&W), k1 = rb_kinetic_energy(&W);
    double p1x, p1y, c1x, c1y;
    rb_momentum(&W, &p1x, &p1y);
    centre_of_mass(&W, &c1x, &c1y);
    const int made = rb_dynamic_count(&W) - bodies0;
    printf("     (%d cuts made, %d bodies now)\n", cuts, rb_dynamic_count(&W));

    results_check("D5 total mass after cutting (exact)", m1, m0, fabs(m1 - m0), 0.0, "kg",
                  m1 == m0 && cuts >= 10 && made == cuts, 0);
    const double ep = hypot(p1x - p0x, p1y - p0y) / hypot(p0x, p0y);
    results_check("D5 momentum after cutting (relative change)", hypot(p1x, p1y), hypot(p0x, p0y), ep, 1e-9, "kg m/s",
                  ep <= 1e-9, 0);
    const double el = fabs(l1 - l0) / fabs(l0);
    results_check("D5 angular momentum after cutting (relative change)", l1, l0, el, 1e-9, "kg m^2/s", el <= 1e-9, 0);
    const double ek = fabs(k1 - k0) / k0;
    results_check("D5 kinetic energy after cutting (relative change)", k1, k0, ek, 1e-9, "J", ek <= 1e-9, 0);
    const double ec = hypot(c1x - c0x, c1y - c0y);
    results_check("D5 centre of mass after cutting (shift)", ec, 0.0, ec, 1e-9, "m", ec <= 1e-9, 0);

    /* the pieces fly apart and collide for 2 s */
    for (int s = 0; s < 120; s++) rb_step(&W);
    double p2x, p2y;
    rb_momentum(&W, &p2x, &p2y);
    const double e2 = hypot(p2x - p0x, p2y - p0y) / hypot(p0x, p0y);
    results_check("D5 momentum of the pieces 2 s after cutting, gravity off", hypot(p2x, p2y), hypot(p0x, p0y), e2,
                  0.001, "kg m/s", e2 <= 0.001, 0);
}

/* The Cut tool through shared/demo.h: a stroke across the pyramid's top box. */
static void check_demo_cut(void)
{
    if (!demo_init(SEED, BOXES_SCENE_PYRAMID)) {
        results_check("D5 Cut tool in the demo: total mass", NAN, 0.0, NAN, 0.0, "kg", 0, 0);
        return;
    }
    RbWorld *w = boxes_world();
    for (int s = 0; s < 30; s++) demo_advance(1.0f / 60.0f, 0.0f);
    const double m0 = rb_total_mass(w);
    const int n0 = rb_dynamic_count(w);
    demo_set_param(BOXES_P_TOOL, (float)BOXES_TOOL_CUT);
    demo_pointer(0, 7.4f, 4.8f, DEMO_BUTTON_PRIMARY);
    demo_advance(1.0f / 60.0f, 0.0f);
    demo_pointer(0, 8.0f, 4.75f, DEMO_BUTTON_PRIMARY);
    demo_advance(1.0f / 60.0f, 0.0f);
    demo_pointer(0, 8.6f, 4.7f, DEMO_BUTTON_NONE);
    demo_advance(1.0f / 60.0f, 0.0f);
    const double m1 = rb_total_mass(w);
    const int n1 = rb_dynamic_count(w);
    demo_set_param(BOXES_P_TOOL, (float)BOXES_TOOL_DRAG);
    results_check("D5 Cut tool across the pyramid's top box: total mass (exact)", m1, m0, fabs(m1 - m0), 0.0, "kg",
                  m1 == m0 && n1 == n0 + 1, 0);
    if (n1 != n0 + 1) printf("     (bodies %d -> %d, expected one more)\n", n0, n1);
}

int main(void)
{
    results_begin("boxes");
    check_slope();
    check_collision();
    check_stack();
    check_demo_stack();
    check_joints();
    check_cut();
    check_demo_cut();
    return results_end();
}
