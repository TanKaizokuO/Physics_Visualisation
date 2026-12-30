/* test.c: physics checks for the quantum demo, recorded with shared/results.h
 * (SPEC 12.2).
 *
 * Every check loads one of the demo's own scenes through the interface
 * (demo_set_param, demo_init, demo_advance, demo_frame), so it measures what
 * the page shows: the same grid, time step, walls, absorber and packet. The
 * norm and energy checks then switch the absorber off and step the solver
 * (qm.c) directly, since a box that leaks on purpose conserves neither.
 *
 * Units: hbar = m = 1, lengths in cells, so a packet of wavenumber k has
 * de Broglie wavelength lambda = 2 pi / k and energy k^2 / 2.
 */
#include <math.h>
#include <stdio.h>

#include "demo.h"
#include "qm.h"
#include "results.h"
#include "scene.h"

#define PI     3.14159265358979323846
#define TWO_PI 6.28318530717958647692

/* Load a scene with Repeat off (a relaunch would reset what is measured). */
static int load(int scene)
{
    demo_set_param(P_REPEAT, 0.0f);
    return demo_init(1, scene);
}

/* demo_advance in 1/60 s calls until the frame's time since the launch
 * reaches t; returns the last frame. */
static const DemoFrame *run_until(double t)
{
    const DemoFrame *f = demo_frame();
    while (f->metrics[M_TIME] < t) {
        demo_advance(1.0f / 60.0f, 0.0f);
        f = demo_frame();
    }
    return f;
}

/* ---- Check 1: norm with no absorber ------------------------------------------------
 * The Two slits scene with the absorber switched off: every factor of a step
 * then has modulus 1 and the FFT pair is unitary, so sum |psi|^2 stays 1 up
 * to rounding while the packet hits the walls, splits and wraps round the
 * periodic grid. 1,600 steps (400 units of time, the scene's whole run). The
 * same run gives the energy of check 4. */
static double norm_worst, energy_worst_slits;

static void run_closed_box(int scene, double *norm_dev, double *energy_dev, int steps)
{
    load(scene);
    qm_set_absorber(0.0, 0.0);
    const double n0 = qm_norm(), e0 = qm_energy();
    double wn = 0.0, we = 0.0;
    for (int s = 1; s <= steps; s++) {
        qm_step();
        if (s % 8 == 0) {
            const double dn = fabs(qm_norm() - n0);
            const double de = fabs(qm_energy() - e0) / e0;
            if (dn > wn) wn = dn;
            if (de > we) we = de;
        }
    }
    printf("     closed box, scene %d: E0 = %.6f, %d steps of %.2f\n", scene, e0, steps, SCENE_QDT);
    if (norm_dev) *norm_dev = wn;
    if (energy_dev) *energy_dev = we;
}

static void check_norm(void)
{
    run_closed_box(SCENE_TWO_SLITS, &norm_worst, &energy_worst_slits, 1600);
    results_check("Norm with no absorber, Two slits, 1,600 steps (worst |N - 1|)", norm_worst, 0.0, norm_worst,
                  1e-6, "absolute", norm_worst < 1e-6, 0);
}

/* ---- Check 2: free packet spreading ---------------------------------------------------
 * The Free packet scene: a Gaussian of sigma0 = 6 cells moving at k = 2 pi / 8
 * through empty space. Its |psi|^2 stays Gaussian with
 *     sigma(t) = sigma0 sqrt(1 + (hbar t / (2 m sigma0^2))^2)
 * in both directions, the motion making no difference. Measured from the
 * second moments of |psi|^2 at t = 40, 80 and 120 (sigma grows from 6 to 11.7
 * cells; at t = 120 the packet is still 4 sigma from the absorbing band). The
 * kinetic step is exact for every wavenumber on the grid, so only rounding
 * and the sampling of the Gaussian could move this. Worst of the six. */
static void check_free_width(void)
{
    if (!load(SCENE_FREE)) {
        results_check("Free packet: scene failed to load", NAN, 0.0, NAN, 0.005, "relative", 0, 0);
        return;
    }
    const double s0 = FREE_SIGMA;
    double worst = 0.0, at = 0.0, meas = 0.0, ref = 0.0;
    for (int k = 1; k <= 3; k++) {
        const DemoFrame *f = run_until(40.0 * k);
        const double t = f->metrics[M_TIME];
        double sx, sy;
        qm_moments(NULL, NULL, &sx, &sy);
        const double r = t / (2.0 * s0 * s0), exact = s0 * sqrt(1.0 + r * r);
        const double ex = fabs(sx - exact) / exact, ey = fabs(sy - exact) / exact;
        printf("     t = %.2f: sigma x %.5f, y %.5f, exact %.5f (%+.4f%%, %+.4f%%)\n", t, sx, sy, exact,
               (sx - exact) / exact * 100.0, (sy - exact) / exact * 100.0);
        if (ex > worst) { worst = ex; at = t; meas = sx; ref = exact; }
        if (ey > worst) { worst = ey; at = t; meas = sy; ref = exact; }
    }
    char name[96];
    snprintf(name, sizeof name, "Free packet width vs exact sigma(t), worst of x and y at t = 40, 80, 120");
    printf("     worst at t = %.1f\n", at);
    results_check(name, meas, ref, worst, 0.005, "relative", worst < 0.005, 0);
}

/* ---- Check 3 (headline): bright bands ---------------------------------------------------
 * The Two slits scene as it opens: lambda = 8 cells (k = 2 pi / 8), slits 6
 * cells wide with centres d = 48 cells apart, in a wall 4 cells thick whose
 * right face is at x = 116; the screen is the line x = 224.5, L = 108.5 cells
 * behind that face. Bright bands lie where the distances to the two slits
 * differ by a whole number of de Broglie wavelengths:
 *     sqrt(L^2 + (y + d/2)^2) - sqrt(L^2 + (y - d/2)^2) = m lambda,
 * solved by bisection (the far-field form, y = L tan(asin(m lambda / d)),
 * is printed for information; at these angles it is up to 3% further out).
 *
 * Measurement: the demo's own record of the probability that crossed the
 * screen, row by row, over the whole run (the exact distribution of the
 * dots, without their noise), after 500 units of time, when the box is
 * empty. Each band's peak is the highest row within 6 cells of the
 * reference (bands are about 18 cells apart), refined by a parabola.
 *
 * Near field. L is measured from the slits' exit face: the wave is guided
 * through the 4-cell channels and spreads from their far end. Measured from
 * the middle of the wall instead, as for a thin screen, the references move
 * out by 2%. What else moves the peaks: the intensity envelope (each slit's
 * own diffraction, the 1/r spreading and the slant of a flat screen) falls
 * away from the axis and pulls each peak towards it, which a Rayleigh-
 * Sommerfeld integral for these slits puts at 0.6%, 0.9% and 1.6% for bands
 * 1 to 3 (computed while building the demo); the packet's spread of
 * wavenumbers (6% here) blurs the bands but moves their peaks far less. */
static double band_position(double L, double d, double target)
{
    double lo = 0.0, hi = 20.0 * L;
    for (int i = 0; i < 200; i++) {
        const double y = 0.5 * (lo + hi);
        const double diff = sqrt(L * L + (y + 0.5 * d) * (y + 0.5 * d)) - sqrt(L * L + (y - 0.5 * d) * (y - 0.5 * d));
        if (diff < target) lo = y;
        else hi = y;
    }
    return 0.5 * (lo + hi);
}

/* Sub-cell position (world y) of the largest value of v[] over rows a..b. */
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
    return best + 0.5 + shift;
}

static void check_bands(void)
{
    if (!load(SCENE_TWO_SLITS)) {
        results_check("Two slits: scene failed to load", NAN, 0.0, NAN, 0.05, "relative", 1, 1);
        return;
    }
    const DemoFrame *f = run_until(500.0);
    const double lambda = f->metrics[M_WAVELENGTH];
    int count;
    double centre[2], w;
    quantum_slit_layout(&count, centre, &w);
    const double d = centre[1] - centre[0], axis = 0.5 * (centre[0] + centre[1]);
    const double L = SCENE_SCREEN_COL + 0.5 - (SCENE_BARRIER_X + SCENE_BARRIER_T);
    const double *flux = quantum_screen_flux();
    double total = 0.0;
    for (int j = 0; j < SCENE_N; j++) total += flux[j];
    printf("     lambda %.3f cells, d %.1f, slit width %.1f, L %.1f; %.2f%% of the probability crossed the "
           "screen; %.2e left in the box\n",
           lambda, d, w, L, 100.0 * total, qm_norm());

    double worst = 0.0, worst_meas = 0.0, worst_ref = 0.0;
    for (int m = 1; m <= 3; m++) {
        const double exact = band_position(L, d, m * lambda);
        const double far = L * tan(asin(m * lambda / d));
        for (int side = 1; side >= -1; side -= 2) {
            const double target = axis + side * exact;
            const int a = (int)floor(target - 0.5 - 6.0), b = (int)ceil(target - 0.5 + 6.0);
            const double measured = fabs(peak_near(flux, SCENE_N, a, b) - axis);
            const double err = fabs(measured - exact) / exact;
            char name[96];
            snprintf(name, sizeof name, "Bright band %d, %s side, cells from the axis (L = 108.5, d = 48)", m,
                     side > 0 ? "upper" : "lower");
            results_check(name, measured, exact, err, 0.05, "relative", err < 0.05, 0);
            printf("     (path difference %.2f cells, measured %+.2f%%; far-field formula %.2f)\n", exact,
                   (measured - exact) / exact * 100.0, far);
            if (err > worst) {
                worst = err;
                worst_meas = measured;
                worst_ref = exact;
            }
        }
    }
    results_check("Bright bands 1-3 vs the exact path difference with lambda = 2 pi / k (worst of six)", worst_meas,
                  worst_ref, worst, 0.05, "relative", worst < 0.05, 1);
}

/* ---- Check 4: energy ---------------------------------------------------------------------
 * <H> = <T> + <V> with the kinetic part in Fourier space, in a closed box
 * (absorber off). Strang splitting does not conserve <H> exactly: it
 * conserves a nearby energy that differs by terms of order dt^2 times
 * commutators of T and V, which are large only where V changes fast. So the
 * error shows while the packet is at a wall and goes away after. Worst
 * |E - E0| / E0 over the run, sampled every 8 steps:
 *  - Two slits (walls of 6 E with soft faces), the run of check 1;
 *  - Tunnelling (a sharp barrier of 1.25 E), 3,200 steps. */
static void check_energy(void)
{
    results_check("Energy in a closed box, Two slits, 1,600 steps (worst |E - E0| / E0)", energy_worst_slits * 100.0,
                  0.0, energy_worst_slits * 100.0, 0.1, "%", energy_worst_slits * 100.0 < 0.1, 0);
    double we;
    run_closed_box(SCENE_TUNNEL, NULL, &we, 3200);
    results_check("Energy in a closed box, Tunnelling, 3,200 steps (worst |E - E0| / E0)", we * 100.0, 0.0,
                  we * 100.0, 0.1, "%", we * 100.0 < 0.1, 0);
}

/* ---- Check 5: tunnelling ----------------------------------------------------------------
 * The Tunnelling scene as it opens: a packet of lambda = 16 cells (E = k^2/2)
 * against a rectangular barrier of height V0 = 1.25 E and width a = 6 cells
 * that fills the height of the box. Barrier and packet both separate into x
 * and y, so the motion across x is exactly one-dimensional: a quasi-1D
 * setup on the 2D solver. The exact transmission at energy E is
 *     T(E) = 1 / (1 + V0^2 sinh^2(kappa a) / (4 E (V0 - E))),  kappa = sqrt(2 (V0 - E)),
 * (with sin and E - V0 above the barrier). A packet carries a spread of
 * energies, so the reference is T averaged over its distribution of kx, a
 * Gaussian of mean k and standard deviation 1 / (2 sigma_along) (sigma_along
 * = 14 cells, so 9% of k), by Simpson's rule here, independently of the
 * demo's own figure. Measured: the probability that crossed the screen line
 * behind the barrier over the whole run (1,400 units of time, until the box
 * is empty), from the demo's record.
 *
 * Grid. A sharp step on the grid is not quite the continuum's: the measured
 * transmission comes out low by a part that falls as the square of the cell
 * size per wavelength: in this scene about 2% at 16 cells per wavelength,
 * 4% at 12 and 9% at 8 (measured while building this demo). That is why the
 * scene uses 16. */
static double barrier_t(double e, double v0, double a)
{
    if (e <= 0.0) return 0.0;
    if (e < v0) {
        const double kap = sqrt(2.0 * (v0 - e)), s = sinh(kap * a);
        return 1.0 / (1.0 + v0 * v0 * s * s / (4.0 * e * (v0 - e)));
    }
    if (e > v0) {
        const double q = sqrt(2.0 * (e - v0)), s = sin(q * a);
        return 1.0 / (1.0 + v0 * v0 * s * s / (4.0 * e * (e - v0)));
    }
    return 1.0 / (1.0 + 0.5 * e * a * a);
}

static void check_tunnel(void)
{
    if (!load(SCENE_TUNNEL)) {
        results_check("Tunnelling: scene failed to load", NAN, 0.0, NAN, 0.05, "relative", 0, 0);
        return;
    }
    const double lambda = demo_frame()->metrics[M_WAVELENGTH];
    const double k = TWO_PI / lambda, e0 = 0.5 * k * k;
    const double v0 = demo_get_param(P_BARRIER) * e0, a = SCENE_TUNNEL_A;
    const double sk = 1.0 / (2.0 * TUNNEL_ALONG);
    enum { STEPS = 2000 };
    const double lo = k - 8.0 * sk, h = 16.0 * sk / STEPS;
    double num = 0.0, den = 0.0;
    for (int s = 0; s <= STEPS; s++) {
        const double kx = lo + s * h, u = (kx - k) / sk;
        const double wgt = (s == 0 || s == STEPS ? 1.0 : (s & 1) ? 4.0 : 2.0) * exp(-0.5 * u * u);
        den += wgt;
        if (kx > 0.0) num += wgt * barrier_t(0.5 * kx * kx, v0, a);
    }
    const double exact = num / den;

    const DemoFrame *f = run_until(1400.0);
    const double *flux = quantum_screen_flux();
    double measured = 0.0;
    for (int j = 0; j < SCENE_N; j++) measured += flux[j];
    printf("     lambda %.2f, E %.5f, V0 %.5f (%.2f E), a %.0f; T at the mean energy %.4f, averaged %.4f; "
           "demo's figure %.4f; %.2e left in the box\n",
           lambda, e0, v0, v0 / e0, a, barrier_t(e0, v0, a), exact, f->metrics[M_EXACT_T] / 100.0, qm_norm());
    const double err = fabs(measured - exact) / exact;
    results_check("Tunnelling through a rectangular barrier vs the exact 1D formula (quasi-1D)", measured, exact, err,
                  0.05, "relative", err < 0.05, 0);
}

int main(void)
{
    results_begin("quantum");
    check_norm();
    check_free_width();
    check_bands();
    check_energy();
    check_tunnel();
    return results_end();
}
