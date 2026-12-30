/* test.c: physics checks for the gravity demo, recorded with shared/results.h.
 *
 * Every check drives nbody.c and scenes.c directly, the same code demo.c
 * steps, with the demo's own steps, softening and opening angle wherever a
 * scene is involved. N-body units: G = 1.
 *
 *   1. Energy of the Plummer sphere over about 40 dynamical times, at the
 *      demo's default star count, opening angle and step (headline).
 *   2. Total momentum and angular momentum with exact (theta = 0) forces.
 *   3. A two-body orbit's period against Kepler's third law.
 *   4. Barnes-Hut forces at theta = 0.5 against direct summation.
 *   5. The figure-eight orbit returns to its start after one period.
 *   6. The tree at theta = 0 reproduces direct summation (a self-check of 4).
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nbody.h"
#include "results.h"
#include "scenes.h"

#define PI 3.14159265358979323846

static double X[NB_MAX], Y[NB_MAX], VX[NB_MAX], VY[NB_MAX], AX[NB_MAX], AY[NB_MAX], M[NB_MAX], PHI[NB_MAX];
static double RX[NB_MAX], RY[NB_MAX], RP[NB_MAX]; /* reference accelerations */
static uint8_t HEAVY[NB_MAX];
static double ERR[NB_MAX];

/* A system for one of the demo's scenes: its softening for stars and for
 * pairs with a heavy body (galaxy cores, the Sun), and the given theta. */
static NbSystem make_system(int scene, double theta)
{
    NbSystem s;
    memset(&s, 0, sizeof s);
    memset(HEAVY, 0, sizeof HEAVY);
    s.heavy = HEAVY;
    s.eps = grav_scene[scene].eps;
    s.eps_heavy = grav_scene[scene].eps_heavy;
    s.x = X;
    s.y = Y;
    s.vx = VX;
    s.vy = VY;
    s.ax = AX;
    s.ay = AY;
    s.m = M;
    s.phi = PHI;
    s.theta = theta;
    return s;
}

/* The demo's leapfrog step in a scene: 1/60 s of real time times the scene's
 * time scale, split into its substeps (demo.c at speed 1). */
static double scene_step(int scene)
{
    return grav_scene[scene].time_scale / 60.0 / grav_scene[scene].substeps;
}

static int cmp_double(const void *a, const void *b)
{
    const double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double median(double *v, int n)
{
    qsort(v, (size_t)n, sizeof v[0], cmp_double);
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

/* ---- Check 1 (headline): energy of the Plummer sphere ------------------------------
 * Default star count and opening angle, softening 0.05 and the demo's step
 * of 1/60 time units, for 30 time units: 42 dynamical times
 * t_dyn = sqrt(a^3 / (G M)) = 0.716 for the half-mass radius a = 0.8. The
 * energy is measured exactly (direct sums for the potential) every 90 steps
 * and the worst |E - E0| / |E0| is compared with 0.1%.
 *
 * Why 0.1%: the leapfrog's own error is a bounded oscillation of relative
 * size about (h omega)^2 / 8 with omega = 1 / t_dyn at the centre, so about
 * 7e-5 here, and it does not grow. The tree's forces are not exactly the
 * gradient of one potential, so energy also wanders, by an amount set by the
 * force error (about 0.03% median with quadrupole cells). Both are well under
 * 0.1%, while real defects are well over it: a wrong sign or a missing half
 * kick costs 1-10% within a few dynamical times, and cells with their mass
 * only (no quadrupole) at theta 0.6 drifted 0.18% over this run. */
static void check_energy(void)
{
    const int scene = GS_PLUMMER;
    NbSystem s = make_system(scene, GRAV_THETA_DEFAULT);
    grav_build_plummer(&s, GRAV_STARS_DEFAULT, 1u, NULL, NULL, NULL);
    const double h = scene_step(scene);
    const double t_end = 30.0;
    const long steps = (long)floor(t_end / h + 0.5);
    const double e0 = nb_kinetic(&s) + nb_potential_direct(&s);
    double worst = 0.0;
    for (long k = 1; k <= steps; k++) {
        nb_step(&s, h);
        if (k % 90 == 0 || k == steps) {
            const double e = nb_kinetic(&s) + nb_potential_direct(&s);
            const double d = fabs(e - e0) / fabs(e0);
            if (d > worst) worst = d;
        }
    }
    const double t_dyn = sqrt(GRAV_PLUMMER_A * GRAV_PLUMMER_A * GRAV_PLUMMER_A / GRAV_PLUMMER_M);
    char name[96];
    snprintf(name, sizeof name, "Energy error, Plummer sphere, %d stars, theta %.1f, %.0f dynamical times",
             GRAV_STARS_DEFAULT, GRAV_THETA_DEFAULT, t_end / t_dyn);
    results_check(name, worst * 100.0, 0.0, worst * 100.0, 0.1, "%", worst * 100.0 < 0.1, 1);
}

/* ---- Check 2: momentum and angular momentum ------------------------------------------
 * With theta = 0 every pair is summed directly and the pull of j on i is the
 * exact negative of the pull of i on j, and the leapfrog's kicks and drifts
 * conserve total momentum and angular momentum exactly in exact arithmetic.
 * What is left is rounding, so 1e-6 relative is a loose bound. The scales are
 * sum m|v| and sum m|r x v|, since the totals themselves start near zero.
 * The run is the galaxy collision, so the heavy cores' pairs (their own
 * softening, summed outside the tree) are checked as well. */
static void check_momentum(void)
{
    const int scene = GS_GALAXIES;
    NbSystem s = make_system(scene, 0.0);
    grav_build_galaxies(&s, 512, 7u, NULL, NULL, NULL);
    double p0x, p0y, pscale = 0.0, lscale = 0.0;
    nb_momentum(&s, &p0x, &p0y);
    const double l0 = nb_angular_momentum(&s);
    for (int i = 0; i < s.n; i++) {
        pscale += s.m[i] * sqrt(s.vx[i] * s.vx[i] + s.vy[i] * s.vy[i]);
        lscale += s.m[i] * fabs(s.x[i] * s.vy[i] - s.y[i] * s.vx[i]);
    }
    const double h = scene_step(scene);
    for (int k = 0; k < 600; k++) nb_step(&s, h);
    double px, py;
    nb_momentum(&s, &px, &py);
    const double l = nb_angular_momentum(&s);
    const double dp = sqrt((px - p0x) * (px - p0x) + (py - p0y) * (py - p0y)) / pscale;
    const double dl = fabs(l - l0) / lscale;
    results_check("Momentum change, galaxies of 512 stars, theta 0, 600 steps (of sum m|v|)", dp, 0.0, dp, 1e-6, "relative",
                  dp < 1e-6, 0);
    results_check("Angular momentum change, same run (of sum m|r x v|)", dl, 0.0, dl, 1e-6, "relative", dl < 1e-6, 0);
}

/* ---- Check 3: Kepler's third law -------------------------------------------------------
 * Masses 0.8 and 0.2 (so the law's m1 + m2 matters), semi-major axis 1,
 * eccentricity 0.5, no softening, at the solar-system scene's step. The
 * period is T = 2 pi sqrt(a^3 / (G (m1 + m2))) = 2 pi. The angle of the
 * separation is followed through ten turns; each crossing of a multiple of
 * 2 pi is placed between steps by linear interpolation of the angle. The
 * leapfrog's period error is of order (h / T)^2, far below the 0.1% bound. */
static void check_kepler(void)
{
    NbSystem s = make_system(GS_SOLAR, GRAV_THETA_DEFAULT);
    s.eps = 0.0; /* point masses: the law is for them */
    const double m1 = 0.8, m2 = 0.2, a = 1.0, e = 0.5;
    grav_build_two_body(&s, m1, m2, a, e);
    const double t_ref = 2.0 * PI * sqrt(a * a * a / (m1 + m2));
    const double h = scene_step(GS_SOLAR);
    const int turns = 10;
    double angle = 0.0, prev = atan2(s.y[1] - s.y[0], s.x[1] - s.x[0]), t = 0.0, t_last = 0.0;
    int done = 0;
    const long max_steps = (long)(1.5 * turns * t_ref / h);
    for (long k = 0; k < max_steps && done < turns; k++) {
        nb_step(&s, h);
        t += h;
        const double now = atan2(s.y[1] - s.y[0], s.x[1] - s.x[0]);
        double d = now - prev;
        if (d > PI) d -= 2.0 * PI;
        if (d < -PI) d += 2.0 * PI;
        prev = now;
        const double before = angle;
        angle += d;
        const double target = 2.0 * PI * (done + 1);
        if (before < target && angle >= target) {
            t_last = t - h + h * (target - before) / (angle - before);
            done++;
        }
    }
    const double period = done == turns ? t_last / turns : NAN;
    const double err = fabs(period - t_ref) / t_ref;
    results_check("Two-body period (m 0.8 + 0.2, a 1, e 0.5) against Kepler's third law", period, t_ref, err, 1e-3,
                  "relative", err < 1e-3, 0);
}

/* ---- Checks 4 and 6: Barnes-Hut forces against direct summation ---------------------
 * For every star, |a_tree - a_direct| / |a_direct|. The median at theta = 0.5
 * must be under 1% (monopole cells with the bmax opening rule typically give
 * 0.1-0.3%). At theta = 0 the tree opens every cell, so it must agree with the
 * direct sum to rounding: the worst relative difference under 1e-12. */
static double force_errors(NbSystem *s, int use_max)
{
    nb_accel_direct(s, RX, RY, RP);
    nb_accel(s);
    double worst = 0.0;
    for (int i = 0; i < s->n; i++) {
        const double dx = s->ax[i] - RX[i], dy = s->ay[i] - RY[i];
        const double ref = sqrt(RX[i] * RX[i] + RY[i] * RY[i]);
        ERR[i] = ref > 0.0 ? sqrt(dx * dx + dy * dy) / ref : 0.0;
        if (ERR[i] > worst) worst = ERR[i];
    }
    return use_max ? worst : median(ERR, s->n);
}

static void check_tree_forces(void)
{
    NbSystem s = make_system(GS_PLUMMER, 0.5);
    grav_build_plummer(&s, GRAV_STARS_DEFAULT, 3u, NULL, NULL, NULL);
    double med = force_errors(&s, 0);
    char name[96];
    snprintf(name, sizeof name, "Median force error, theta 0.5, Plummer sphere of %d stars, against direct sums",
             GRAV_STARS_DEFAULT);
    results_check(name, med * 100.0, 0.0, med * 100.0, 1.0, "%", med * 100.0 < 1.0, 0);

    s = make_system(GS_GALAXIES, 0.5);
    grav_build_galaxies(&s, GRAV_STARS_DEFAULT, 3u, NULL, NULL, NULL);
    med = force_errors(&s, 0);
    snprintf(name, sizeof name, "Median force error, theta 0.5, two galaxies of %d stars, against direct sums",
             GRAV_STARS_DEFAULT);
    results_check(name, med * 100.0, 0.0, med * 100.0, 1.0, "%", med * 100.0 < 1.0, 0);

    s = make_system(GS_PLUMMER, 0.0);
    grav_build_plummer(&s, 1024, 5u, NULL, NULL, NULL);
    const double worst = force_errors(&s, 1);
    results_check("Tree at theta 0 against direct sums, worst relative difference, 1024 stars", worst, 0.0, worst,
                  1e-12, "relative", worst < 1e-12, 0);
}

/* ---- Check 5: the figure-eight orbit ----------------------------------------------------
 * Three equal masses from Simo's initial conditions (given to 8 digits), no
 * softening, at the scene's step of 1/960 time units, for one period
 * T = 6.32591398 (the last step shortened to land on T exactly). The worst
 * distance of a body from where it started must be under 1e-3, 0.05% of the
 * orbit's width of 2.16: the leapfrog's error at this step is of order
 * (h / T)^2 times the orbit, and the 8-digit initial conditions add 1e-7. */
static void check_figure8(void)
{
    NbSystem s = make_system(GS_FIGURE8, GRAV_THETA_DEFAULT);
    grav_build_figure8(&s, NULL, NULL, NULL);
    double x0[3], y0[3];
    for (int i = 0; i < 3; i++) {
        x0[i] = s.x[i];
        y0[i] = s.y[i];
    }
    const double h = scene_step(GS_FIGURE8);
    const long whole = (long)floor(GRAV_FIGURE8_PERIOD / h);
    for (long k = 0; k < whole; k++) nb_step(&s, h);
    const double rest = GRAV_FIGURE8_PERIOD - (double)whole * h;
    if (rest > 0.0) nb_step(&s, rest);
    double worst = 0.0;
    for (int i = 0; i < 3; i++) {
        const double d = sqrt((s.x[i] - x0[i]) * (s.x[i] - x0[i]) + (s.y[i] - y0[i]) * (s.y[i] - y0[i]));
        if (d > worst) worst = d;
    }
    results_check("Figure-eight orbit: worst distance from the start after one period", worst, 0.0, worst, 1e-3,
                  "length", worst < 1e-3, 0);
}

int main(void)
{
    results_begin("gravity");
    check_energy();
    check_momentum();
    check_kepler();
    check_tree_forces();
    check_figure8();
    return results_end();
}
