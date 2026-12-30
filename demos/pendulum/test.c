/* test.c: physics checks for the pendulum demo (SPEC 10.1), recorded with
 * shared/results.h (SPEC 12.2).
 *
 * Every check drives pendulum.c directly, which is the same code demo.c steps,
 * with double-precision parameters, so the references are exact numbers and
 * not the float values of the sliders. Nothing here compares a native run with
 * a WebAssembly run over time: the double pendulum is chaotic, and sin and cos
 * may round differently on each platform (SPEC 10.1).
 */
#include <math.h>
#include <stdio.h>

#include "demo.h"
#include "pendulum.h"
#include "results.h"

#define PI   3.14159265358979323846
#define DEG  (PI / 180.0)
#define G    9.81
#define DT   (1.0 / 960.0) /* the demo's step for one and two pendulums */

static PendParams params_of(int arms, double l1, double l2, double m1, double m2)
{
    PendParams p;
    p.l1 = l1;
    p.l2 = l2;
    p.m1 = m1;
    p.m2 = m2;
    p.g = G;
    p.damping = 0.0;
    p.arms = arms;
    return p;
}

static PendState state_of(double th1, double th2)
{
    PendState s;
    s.th1 = th1;
    s.th2 = th2;
    s.w1 = 0.0;
    s.w2 = 0.0;
    return s;
}

/* ---- Zero crossings -------------------------------------------------------
 * A period is measured from the times at which th1 crosses zero going down.
 * Between two steps, th1 is interpolated with the cubic Hermite polynomial
 * that matches th1 and its derivative w1 at both ends. That interpolant is
 * accurate to O(h^4), so the crossing times are as good as the integration;
 * a straight line through the two angles would add an O(h^2) error. */

/* Root in [0, 1] of the Hermite cubic through (0, ya) and (1, yb) with slopes
 * da and db per unit u (that is, h times the angular speed). ya > 0 >= yb. */
static double hermite_root(double ya, double da, double yb, double db)
{
    double lo = 0.0, hi = 1.0;
    for (int i = 0; i < 60; i++) { /* bisection: the bracket is guaranteed */
        double u = 0.5 * (lo + hi), u2 = u * u, u3 = u2 * u;
        double v = (2.0 * u3 - 3.0 * u2 + 1.0) * ya + (u3 - 2.0 * u2 + u) * da +
                   (-2.0 * u3 + 3.0 * u2) * yb + (u3 - u2) * db;
        if (v > 0.0) lo = u;
        else hi = u;
    }
    return 0.5 * (lo + hi);
}

/* Step `steps` times from `s` and record the downward zero crossings of th1. */
static int crossings(const PendParams *p, PendState s, double h, long steps, double *t, int max)
{
    int n = 0;
    for (long i = 0; i < steps && n < max; i++) {
        PendState prev = s;
        pend_step_rk4(p, &s, h);
        if (prev.th1 > 0.0 && s.th1 <= 0.0) {
            double u = hermite_root(prev.th1, h * prev.w1, s.th1, h * s.w1);
            t[n++] = ((double)i + u) * h;
        }
    }
    return n;
}

/* Mean period from first to last crossing: errors in single crossings do not
 * add up, they are divided by the number of periods. */
static double mean_period(const double *t, int n)
{
    return n >= 2 ? (t[n - 1] - t[0]) / (double)(n - 1) : NAN;
}

/* ---- Complete elliptic integral of the first kind ---------------------------
 * K(k) = pi / (2 AGM(1, sqrt(1 - k^2))). The arithmetic-geometric mean
 * converges quadratically: about 5 rounds reach double precision. */
static double ellipk(double k)
{
    double a = 1.0, b = sqrt(1.0 - k * k);
    for (int i = 0; i < 32 && fabs(a - b) > 1e-15 * a; i++) {
        double an = 0.5 * (a + b);
        b = sqrt(a * b);
        a = an;
    }
    return PI / (a + b); /* = pi / (2 AGM) */
}

/* ---- Check 1 (headline): energy drift --------------------------------------
 * Double pendulum, 1 kg and 1 m each, released from 120 degrees on both arms,
 * no damping, 60 s at the demo's step. The worst |E - E0| over every step is
 * divided by the fixed scale (m1+m2) g L1 + m2 g L2 = 29.43 J, never by E
 * itself, which can be close to zero (SPEC 10.1). */
static void check_energy(void)
{
    const PendParams p = params_of(2, 1.0, 1.0, 1.0, 1.0);
    PendState s = state_of(120.0 * DEG, 120.0 * DEG);
    const double scale = pend_energy_scale(&p);
    const double e0 = pend_energy(&p, &s);
    const long steps = 60L * 960L;
    double worst = 0.0;
    for (long i = 0; i < steps; i++) {
        pend_step_rk4(&p, &s, DT);
        double d = fabs(pend_energy(&p, &s) - e0);
        if (d > worst) worst = d;
    }
    const double drift = worst / scale * 100.0;
    results_check("Energy drift, double pendulum from 120 deg, 60 s, no damping (of fixed scale)",
                  drift, 0.0, drift, 0.01, "%", drift < 0.01, 1);
}

/* ---- Check 2: period released from 90 degrees --------------------------------
 * The exact period is T = 4 sqrt(L/g) K(sin(theta0 / 2)), so T / T0 = 2K/pi
 * with T0 = 2 pi sqrt(L/g) the small-swing period. For theta0 = 90 degrees
 * that ratio is 1.18034; the first check confirms the AGM gives it. */
static void check_period(void)
{
    const double theta0 = 90.0 * DEG;
    const double ratio_exact = 2.0 * ellipk(sin(0.5 * theta0)) / PI;
    const double agm_error = fabs(ratio_exact - 1.18034);
    results_check("Exact period ratio 2K(sin 45 deg)/pi from the AGM, against 1.18034", ratio_exact,
                  1.18034, agm_error, 5e-6, "absolute", agm_error < 5e-6, 0);

    const PendParams p = params_of(1, 1.0, 1.0, 1.0, 1.0);
    const double t_small = 2.0 * PI * sqrt(p.l1 / p.g);
    const long steps = (long)(25.0 * t_small * ratio_exact / DT); /* about 25 periods */
    double t[64];
    const int n = crossings(&p, state_of(theta0, 0.0), DT, steps, t, 64);
    const double ratio = mean_period(t, n) / t_small;
    const double err = fabs(ratio - ratio_exact) / ratio_exact;
    results_check("Period released from 90 deg, in small-swing periods, against 2K/pi", ratio,
                  ratio_exact, err, 1e-4, "relative", err < 1e-4, 0);
}

/* ---- Check 3: normal modes of small swings ----------------------------------
 * For m1 = m2 and L1 = L2 = L, the linearised equations M a = -K th have
 * M = m L^2 [2 1; 1 1] and K = m g L [2 0; 0 1]. Their modes are
 *   omega^2 = (g/L)(2 - sqrt 2), shape (1, +sqrt 2)   (both arms together)
 *   omega^2 = (g/L)(2 + sqrt 2), shape (1, -sqrt 2)   (arms opposed)
 * Each mode starts from rest in its exact shape at 0.001 rad, where the
 * nonlinear frequency shift (about amp^2/16, 1e-7) is far below the 0.1%
 * tolerance. A pure mode makes th1 a pure sinusoid, so its zero crossings
 * give the mode's period. */
static void check_modes(void)
{
    const double length = 1.0, amp = 1e-3;
    const PendParams p = params_of(2, length, length, 1.0, 1.0);
    for (int mode = 0; mode < 2; mode++) {
        const double sign = mode == 0 ? 1.0 : -1.0;
        const double w2_exact = (G / length) * (2.0 - sign * sqrt(2.0));
        const long steps = (long)(30.0 * 2.0 * PI / sqrt(w2_exact) / DT); /* about 30 periods */
        double t[64];
        const int n = crossings(&p, state_of(amp, sign * sqrt(2.0) * amp), DT, steps, t, 64);
        const double omega = 2.0 * PI / mean_period(t, n);
        const double w2 = omega * omega;
        const double err = fabs(w2 - w2_exact) / w2_exact;
        results_check(mode == 0 ? "Small swings, slow mode: omega^2 against (g/L)(2 - sqrt 2)"
                                : "Small swings, fast mode: omega^2 against (g/L)(2 + sqrt 2)",
                      w2, w2_exact, err, 1e-3, "relative", err < 1e-3, 0);
    }
}

/* ---- Check 4: order of accuracy ----------------------------------------------
 * The 120-degree double pendulum for 2 s at h = 1/240 s and h/2 = 1/480 s (the
 * many-copies step), each compared with a reference run at h/32, whose own
 * error is 32^4 (about a million) times smaller. The error is the largest
 * distance in (th1, th2) over every sample at multiples of 1/240 s; taking
 * the largest over time avoids a lucky sample where the error happens to pass
 * near zero. RK4 is fourth order, so halving h should divide it by about 16.
 *
 * Why these steps and not 1/960 s: the error there is of order 1e-10 rad and
 * the comparison would start to feel rounding noise; at 1/240 s the error is
 * still deep in the asymptotic range (omega h is about 0.03) but thousands of
 * times larger than rounding. Over 2 s the chaos stretches errors by only a
 * modest factor, the same for both runs, so it cancels in the ratio. */
static void check_order(void)
{
    enum { RATE = 240, SECONDS = 2, SAMPLES = RATE * SECONDS, REF = 32 };
    static double ref1[SAMPLES + 1], ref2[SAMPLES + 1];
    const PendParams p = params_of(2, 1.0, 1.0, 1.0, 1.0);
    const PendState s0 = state_of(120.0 * DEG, 120.0 * DEG);

    PendState s = s0;
    ref1[0] = s.th1;
    ref2[0] = s.th2;
    for (int i = 1; i <= SAMPLES; i++) {
        for (int k = 0; k < REF; k++) pend_step_rk4(&p, &s, 1.0 / (RATE * REF));
        ref1[i] = s.th1;
        ref2[i] = s.th2;
    }

    double err[2];
    for (int level = 0; level < 2; level++) {
        const int sub = 1 << level; /* steps per sample: 1 (1/240 s) or 2 (1/480 s) */
        const double h = 1.0 / (RATE * sub);
        double worst = 0.0;
        s = s0;
        for (int i = 1; i <= SAMPLES; i++) {
            for (int k = 0; k < sub; k++) pend_step_rk4(&p, &s, h);
            double e = hypot(s.th1 - ref1[i], s.th2 - ref2[i]);
            if (e > worst) worst = e;
        }
        err[level] = worst;
    }
    printf("     order check: error %.3e rad at 1/240 s, %.3e rad at 1/480 s\n", err[0], err[1]);
    const double ratio = err[0] / err[1];
    results_check("Halving the step (1/240 s to 1/480 s) divides the error by", ratio, 16.0,
                  fabs(ratio - 16.0), 4.0, "times", ratio >= 12.0 && ratio <= 20.0, 0);
}

/* ---- Check 5: the live charts and the live period ------------------------------
 * Through the interface, as the page runs it: every scene for 6 s of 1/30 s
 * frames with the default parameters. Every chart must have points in each
 * series it sends, and every point must be finite. In the single-pendulum
 * scene (90 degrees, at rest) the period metric, measured from zero crossings
 * inside the demo, must match the exact-period metric to the 0.01% of the
 * period check above: the page shows both beside T = 4 sqrt(L/g) K(...). */
static void check_charts(void)
{
    enum { SCENES = 3, FRAMES = 180 };
    long points = 0, bad = 0;
    double period = NAN, period_exact = NAN;
    for (int scene = 0; scene < SCENES; scene++) {
        if (!demo_init(1, scene)) {
            bad++;
            continue;
        }
        for (int i = 0; i < FRAMES; i++) demo_advance(1.0f / 30.0f, 0.0f);
        const DemoFrame *f = demo_frame();
        if (f->chart_count < 2) {
            printf("     charts: scene %d sends %d charts, expected 2\n", scene, (int)f->chart_count);
            bad++;
        }
        for (int c = 0; c < f->chart_count && c < DEMO_MAX_CHARTS; c++) {
            const DemoChart *ch = &f->charts[c];
            if (ch->series_count < 1) bad++;
            for (int k = 0; k < ch->series_count && k < DEMO_MAX_SERIES; k++) {
                const DemoSeries *sr = &ch->series[k];
                if (sr->count < 1 || !sr->data) {
                    printf("     charts: scene %d chart %d series %d is empty\n", scene, c, k);
                    bad++;
                    continue;
                }
                for (int j = 0; j < 2 * sr->count; j++) {
                    points++;
                    if (!isfinite(sr->data[j])) bad++;
                }
            }
        }
        if (scene == 0) {
            period = f->metrics[4];
            period_exact = f->metrics[5];
        }
    }
    results_check("Live charts: every series filled, every point finite (3 scenes, 6 s each)",
                  (double)points, 0.0, (double)bad, 0.0, "bad points", bad == 0 && points > 0, 0);
    const double err = fabs(period - period_exact) / period_exact;
    results_check("Live period metric against the live exact-period metric (from 90 deg)", period,
                  period_exact, err, 1e-4, "relative", err < 1e-4, 0);
}

int main(void)
{
    results_begin("pendulum");
    check_energy();
    check_period();
    check_modes();
    check_order();
    check_charts();
    return results_end();
}
