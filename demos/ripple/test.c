/* test.c: physics checks for the ripple tank (SPEC 10.2), recorded with
 * shared/results.h (SPEC 12.2).
 *
 * The two-slit check runs the demo's own "Two slits" scene through the
 * interface (demo_set_param, demo_init, demo_advance, demo_frame), so it
 * measures exactly what the page shows. The other checks need tanks the demo
 * has no scene for (a closed box, a channel), so they drive ripple.c, the
 * same solver, directly.
 */
#include <math.h>
#include <stdio.h>

#include "demo.h"
#include "results.h"
#include "ripple.h"
#include "scene.h"

#define PI 3.14159265358979323846
#define NX RIPPLE_NX
#define NY RIPPLE_NY
#define C  RIPPLE_COURANT

/* ---- Check 1 (headline): two-slit bright bands ------------------------------
 * Plane waves of lambda = 12 cells from the left meet a barrier with two slits
 * d = 64 cells apart (centre to centre). Behind it, bright bands lie where the
 * distances to the two slits differ by a whole number of wavelengths:
 *     sqrt(L^2 + (y + d/2)^2) - sqrt(L^2 + (y - d/2)^2) = m lambda.
 * At L = 256 cells that is 49.2 and 104.2 cells from the axis; the textbook
 * far-field formula m lambda L / d would say 48 and 96. The test solves the
 * equation itself rather than trusting those numbers.
 *
 * Measurement: the time-averaged intensity, the mean of h^2, along the line
 * L cells behind the middle of the barrier, over 60 wave periods after 2,400
 * steps of settling (the slowest path, source to slit to the far band, is
 * about 440 cells, 880 steps). The barrier is two cells thick (192 and 193),
 * so its middle is x = 192.5 and the line is x = 448.5, read by averaging
 * columns 448 and 449. Each band's peak is the highest sample within 10 cells
 * of the exact position (bands are about 50 cells apart), refined by a
 * parabola through it and its two neighbours.
 *
 * Expected bias: the intensity envelope (spreading as 1/r and the slit's
 * directivity) falls away from the axis and pulls each peak slightly inwards,
 * by roughly 0.5 cells for band 1 and 1.5 cells for band 2, about 1%. The grid's
 * anisotropy pushes them out further: the source makes waves along x exactly
 * 12 cells long, and waves leaving the slits at an angle are a little longer
 * (0.19% at 17.6 degrees), which by the exact dispersion relation moves band
 * 1 out by 2.2 cells (4.4%) and band 2 by 3.7 cells (3.6%). Band 1 should
 * therefore read about 3 to 4% high, the least margin in this file. The slits
 * are 7 cells wide (8 between wall centres), so their lowest mode propagates
 * at lambda = 12 (cut-off at 16) and both slits pass the same wave. */

/* y > 0 where the path difference equals target, by bisection: the difference
 * rises monotonically from 0 at y = 0 towards d. */
static double band_position(double L, double d, double target)
{
    double lo = 0.0, hi = 20.0 * L;
    for (int i = 0; i < 200; i++) {
        const double y = 0.5 * (lo + hi);
        const double diff = sqrt(L * L + (y + 0.5 * d) * (y + 0.5 * d)) -
                            sqrt(L * L + (y - 0.5 * d) * (y - 0.5 * d));
        if (diff < target) lo = y;
        else hi = y;
    }
    return 0.5 * (lo + hi);
}

/* Sub-cell position of the largest value of v[] within [a, b]. */
static double peak_near(const double *v, int n, int a, int b)
{
    if (a < 1) a = 1;
    if (b > n - 2) b = n - 2;
    int best = a;
    for (int j = a; j <= b; j++)
        if (v[j] > v[best]) best = j;
    const double ym = v[best - 1], y0 = v[best], yp = v[best + 1];
    const double den = ym - 2.0 * y0 + yp;
    const double shift = den < 0.0 ? 0.5 * (ym - yp) / den : 0.0;
    return best + shift;
}

static void check_two_slits(void)
{
    const double lambda = 12.0, gap = 64.0, L = 256.0;
    const int width = 7;
    static double intensity[NY];

    demo_set_param(P_WAVELENGTH, (float)lambda);
    demo_set_param(P_GAP, (float)gap);
    demo_set_param(P_WIDTH, (float)width);
    demo_set_param(P_DAMPING, 0.0f);
    demo_set_param(P_SOURCES, 1.0f);
    if (!demo_init(1, SCENE_TWO_SLITS)) {
        results_check("Two slits: scene failed to load", NAN, 0.0, NAN, 0.05, "relative", 0, 1);
        return;
    }

    /* The slits the scene really built, and the line L behind them. */
    int first[2];
    double centre[2];
    ripple_slit_layout(SCENE_CENTRE_Y, gap, width, 2, first, centre);
    const double axis = 0.5 * (centre[0] + centre[1]);
    const double d = centre[1] - centre[0];
    const double screen = SCENE_BARRIER_X + 0.5 * (SCENE_BARRIER_T - 1) + L;
    const int xa = (int)floor(screen);
    const double wb = screen - xa, wa = 1.0 - wb;

    const double period = 2.0 * PI / ripple_omega(lambda); /* steps */
    const int settle = 2400;
    const int average = (int)floor(60.0 * period + 0.5);
    /* One step per call. (float)(1/360) is a hair above the step, so each
     * call runs exactly one step and the leftover stays tiny; the Steps
     * metric confirms it. */
    const float one_step = (float)SCENE_DT;
    int bad_calls = 0;
    for (int n = 0; n < settle + average; n++) {
        demo_advance(one_step, 0.0f);
        const DemoFrame *f = demo_frame();
        if (f->metrics[M_STEPS] != 1.0f) bad_calls++;
        if (n < settle) continue;
        const float *h = f->layers[0].data;
        for (int y = 0; y < NY; y++) {
            const double v = wa * h[y * NX + xa] + wb * h[y * NX + xa + 1];
            intensity[y] += v * v;
        }
    }
    if (bad_calls) printf("     two slits: %d calls did not run exactly one step\n", bad_calls);

    double band2_sum = 0.0;
    for (int m = 1; m <= 2; m++) {
        const double exact = band_position(L, d, m * lambda);
        for (int side = 1; side >= -1; side -= 2) {
            const double target = axis + side * exact;
            const int a = (int)floor(target - 10.0), b = (int)ceil(target + 10.0);
            const double measured = fabs(peak_near(intensity, NY, a, b) - axis);
            const double err = fabs(measured - exact) / exact;
            char name[96];
            snprintf(name, sizeof name, "Bright band %d, %s side, cells from the axis (L = 256, d = 64)",
                     m, side > 0 ? "upper" : "lower");
            results_check(name, measured, exact, err, 0.05, "relative",
                          err < 0.05 && bad_calls == 0, 0);
            if (m == 2) band2_sum += measured;
        }
    }
    const double exact2 = band_position(L, d, 2.0 * lambda);
    const double mean2 = 0.5 * band2_sum;
    const double err2 = fabs(mean2 - exact2) / exact2;
    results_check("Second bright band against the exact path difference (mean of both sides)", mean2,
                  exact2, err2, 0.05, "relative", err2 < 0.05 && bad_calls == 0, 1);
}

/* ---- Check 2: wave speed --------------------------------------------------------
 * A standing wave sin(kx x) sin(ky y) in a closed tank (edges held at 0 at
 * x = 0, 511 and y = 0, 287) is an exact mode of the discrete scheme, with
 * kx = m pi / 511 and ky = pi / 287. It oscillates at the scheme's frequency
 * omega; its phase speed is omega / |k|. omega is measured from the zero
 * crossings of the mode's amplitude (the field projected onto the mode shape,
 * which ignores rounding noise in other modes) over about 30 periods.
 *
 * Two runs:
 *  - m = 21, a wavelength of 48.7 cells, nearly along x (ky / kx = 0.08).
 *    Compared with the set speed, 0.5 cells per step. The grid's own
 *    dispersion at this length is 0.05%, far inside the 1% tolerance: this is
 *    the "long wavelength" form of the check.
 *  - m = 85, 12.0 cells, the shortest wavelength allowed. Here the grid slows
 *    waves by 0.86%, so the reference is the scheme's exact dispersion
 *    relation sin(omega/2) = C sqrt(sin^2(kx/2) + sin^2(ky/2)): this checks the
 *    solver, not the scheme. */
static double measure_mode_speed(int m, double *exact_speed)
{
    static float shape_x[NX], shape_y[NY];
    const double kx = m * PI / (NX - 1), ky = PI / (NY - 1);
    for (int x = 0; x < NX; x++) shape_x[x] = (float)sin(kx * x);
    for (int y = 0; y < NY; y++) shape_y[y] = (float)sin(ky * y);

    ripple_reset(RIPPLE_EDGES_CLOSED);
    double norm = 0.0;
    for (int y = 1; y < NY - 1; y++)
        for (int x = 1; x < NX - 1; x++) {
            const float v = shape_x[x] * shape_y[y];
            ripple_set_cell(x, y, v, v); /* at rest */
            norm += (double)v * v;
        }

    const double kk = sqrt(kx * kx + ky * ky);
    const double sx = sin(0.5 * kx), sy = sin(0.5 * ky);
    const double omega_exact = 2.0 * asin(C * sqrt(sx * sx + sy * sy));
    *exact_speed = omega_exact / kk;

    const int steps = (int)(30.5 * 2.0 * PI / omega_exact);
    double t[64];
    int n = 0;
    double prev = 1.0; /* the amplitude starts at its maximum */
    for (int i = 1; i <= steps && n < 64; i++) {
        ripple_step();
        const float *h = ripple_height();
        double a = 0.0;
        for (int y = 1; y < NY - 1; y++) {
            const float *row = h + y * NX;
            double s = 0.0;
            for (int x = 1; x < NX - 1; x++) s += (double)row[x] * shape_x[x];
            a += s * shape_y[y];
        }
        a /= norm;
        /* Downward crossing between steps i-1 and i, by linear interpolation:
         * with 24 or more samples per period its error is a few thousandths of
         * a step, and it does not add up over the run. */
        if (prev > 0.0 && a <= 0.0) t[n++] = (i - 1) + prev / (prev - a);
        prev = a;
    }
    if (n < 2) return NAN;
    const double period = (t[n - 1] - t[0]) / (n - 1);
    return 2.0 * PI / period / kk; /* cells per step */
}

static void check_wave_speed(void)
{
    double exact;
    const double v_long = measure_mode_speed(21, &exact);
    const double err_long = fabs(v_long - C) / C;
    printf("     wave speed at 48.7 cells: dispersion relation predicts %.6f cells/step\n", exact);
    results_check("Wave speed along x, wavelength 48.7 cells, against the set speed", v_long, C,
                  err_long, 0.01, "relative", err_long < 0.01, 0);

    const double v_short = measure_mode_speed(85, &exact);
    const double err_short = fabs(v_short - exact) / exact;
    printf("     wave speed at 12.0 cells: %.6f cells/step, %.3f%% below the set speed\n", v_short,
           (C - v_short) / C * 100.0);
    results_check("Wave speed along x, wavelength 12.0 cells, against the exact grid dispersion",
                  v_short, exact, err_short, 0.01, "relative", err_short < 0.01, 0);
}

/* ---- Check 3: energy in a closed tank ----------------------------------------
 * Two drops in a closed tank with no damping, 3,600 steps (10 s). The quantity
 * is the scheme's discrete energy E = sum (u+ - u)^2 - C^2 sum u+ (L u), which
 * the leapfrog scheme conserves exactly (see ripple.c); only float rounding
 * moves it. The worst |E - E0| / E0 over the run is the result. */
static void check_energy(void)
{
    ripple_reset(RIPPLE_EDGES_CLOSED);
    ripple_add_drop(200.0, 150.0, 1.0, 6.0);
    ripple_add_drop(330.0, 110.0, -0.7, 6.0);
    const double e0 = ripple_energy();
    double worst = 0.0;
    for (int i = 1; i <= 3600; i++) {
        ripple_step();
        if (i % 10 == 0) {
            const double d = fabs(ripple_energy() - e0) / e0;
            if (d > worst) worst = d;
        }
    }
    results_check("Energy drift in a closed tank, no damping, 10 s (scheme's discrete energy)",
                  worst * 100.0, 0.0, worst * 100.0, 0.5, "%", worst * 100.0 < 0.5, 0);
}

/* ---- Check 4: reflection from the absorbing edge -------------------------------
 * A wave packet runs right along a channel and into the right-hand band. The
 * channel (walls on rows 40 and 248, the full length of the tank) keeps the
 * packet a single guided mode, sin(pi (y - 40) / 208) across, so nothing
 * diffracts off the top and bottom bands into the measurement; the mode is two
 * plane waves only 2.2 degrees off the normal. Carrier 16 cells, the default
 * wavelength; Gaussian envelope sigma 24 cells, centred at x = 200.
 *
 * The packet starts moving right: u at step -1 is the same packet moved back
 * by the group velocity, with the carrier's phase moved back by omega, both
 * from the exact discrete dispersion relation. At the probe (x = 360, middle
 * of the channel) the incoming peak passes around step 325 and anything sent
 * back by the band arrives between about 700 and 1,100. The result is the
 * largest |u| after step 600 divided by the largest before it. */
static void check_reflection(void)
{
    enum { YA = 40, YB = 248, X0 = 200, XP = 360, SPLIT = 600, END = 1400 };
    const double lambda = 16.0, sigma = 24.0;
    const double kx = 2.0 * PI / lambda, ky = PI / (YB - YA);
    const double sx = sin(0.5 * kx), sy = sin(0.5 * ky);
    const double omega = 2.0 * asin(C * sqrt(sx * sx + sy * sy));
    const double vg = C * C * sin(kx) / sin(omega); /* d omega / d kx */

    ripple_reset(RIPPLE_EDGES_OPEN);
    ripple_wall_rect(0, YA, NX - 1, YA, 1);
    ripple_wall_rect(0, YB, NX - 1, YB, 1);
    for (int y = YA + 1; y < YB; y++) {
        const double across = sin(ky * (y - YA));
        for (int x = 1; x < NX - 1; x++) {
            const double dx = x - X0, back = dx + vg;
            const double now = exp(-dx * dx / (2.0 * sigma * sigma)) * cos(kx * dx);
            const double before = exp(-back * back / (2.0 * sigma * sigma)) * cos(kx * dx + omega);
            ripple_set_cell(x, y, (float)(now * across), (float)(before * across));
        }
    }

    const int probe = ((YA + YB) / 2) * NX + XP;
    double incoming = 0.0, returned = 0.0;
    for (int i = 1; i <= END; i++) {
        ripple_step();
        const double v = fabs((double)ripple_height()[probe]);
        if (i < SPLIT) {
            if (v > incoming) incoming = v;
        } else if (v > returned) {
            returned = v;
        }
    }
    const double ratio = returned / incoming;
    printf("     reflection: incoming peak %.4f, returned peak %.6f\n", incoming, returned);
    results_check("Reflection from the absorbing edge, wavelength 16 cells (of incoming height)",
                  ratio * 100.0, 0.0, ratio * 100.0, 2.0, "%", ratio * 100.0 < 2.0, 0);
}

int main(void)
{
    results_begin("ripple");
    check_two_slits();
    check_wave_speed();
    check_energy();
    check_reflection();
    return results_end();
}
