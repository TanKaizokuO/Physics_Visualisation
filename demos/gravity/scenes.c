/* scenes.c: starting conditions for the gravity demo (see scenes.h).
 *
 * Every random number comes from the seeded PCG32 in shared/rng.h, which uses
 * integer arithmetic only, so a seed gives the same scene natively and in
 * WebAssembly. */
#include "scenes.h"

#include <math.h>
#include <stddef.h>

#include "rng.h"

#define PI 3.14159265358979323846

const GravScene grav_scene[GS_COUNT] = {
    /*               eps    heavy  time  sub  view                            vcolor radius */
    [GS_GALAXIES] = { 0.05,  0.25,  0.8,  1,  { -8.0, -4.5, 8.0, 4.5 },        2.0,   0.016 },
    [GS_PLUMMER]  = { 0.05,  0.15,  1.0,  1,  { -5.3333, -3.0, 5.3333, 3.0 },  1.4,   0.012 },
    [GS_SOLAR]    = { 0.001, 0.001, 1.5,  8,  { -8.5333, -4.8, 8.5333, 4.8 },  2.5,   0.05 },
    [GS_FIGURE8]  = { 0.0,   0.02,  1.0,  16, { -1.6, -0.9, 1.6, 0.9 },        1.5,   0.045 },
};

/* ---- Small helpers ------------------------------------------------------------- */

/* Uniform in (0, 1): never 0, so its logarithm is finite. */
static double urand(Rng *r)
{
    return ((double)rng_u32(r) + 0.5) * (1.0 / 4294967296.0);
}

/* One standard normal number (Box-Muller; the second value is discarded so
 * the sequence of draws stays simple to follow). */
static double gauss(Rng *r)
{
    const double u1 = urand(r), u2 = urand(r);
    return sqrt(-2.0 * log(u1)) * cos(2.0 * PI * u2);
}

static void set_body(NbSystem *s, int i, double x, double y, double vx, double vy, double m)
{
    s->x[i] = x;
    s->y[i] = y;
    s->vx[i] = vx;
    s->vy[i] = vy;
    s->m[i] = m;
}

static void tag(NbSystem *s, uint8_t *kind, float *colour, int8_t *planet, int i, int k, float c, int p)
{
    if (s->heavy) s->heavy[i] = (uint8_t)(k == GK_HEAVY || k == GK_SUN);
    if (kind) kind[i] = (uint8_t)k;
    if (colour) colour[i] = c;
    if (planet) planet[i] = (int8_t)p;
}

/* Moves bodies [lo, hi) so that their centre of mass is at (px, py) moving
 * with (pvx, pvy). */
static void place(NbSystem *s, int lo, int hi, double px, double py, double pvx, double pvy)
{
    double m = 0.0, cx = 0.0, cy = 0.0, cu = 0.0, cv = 0.0;
    for (int i = lo; i < hi; i++) {
        m += s->m[i];
        cx += s->m[i] * s->x[i];
        cy += s->m[i] * s->y[i];
        cu += s->m[i] * s->vx[i];
        cv += s->m[i] * s->vy[i];
    }
    if (!(m > 0.0)) return;
    cx /= m;
    cy /= m;
    cu /= m;
    cv /= m;
    for (int i = lo; i < hi; i++) {
        s->x[i] += px - cx;
        s->y[i] += py - cy;
        s->vx[i] += pvx - cu;
        s->vy[i] += pvy - cv;
    }
}

/* A view of bodies [lo, hi) of s as a system of its own, for forces between
 * them only. */
static NbSystem subsystem(const NbSystem *s, int lo, int hi)
{
    NbSystem t = *s;
    t.n = hi - lo;
    t.x = s->x + lo;
    t.y = s->y + lo;
    t.vx = s->vx + lo;
    t.vy = s->vy + lo;
    t.ax = s->ax + lo;
    t.ay = s->ay + lo;
    t.m = s->m + lo;
    t.phi = s->phi + lo;
    t.heavy = s->heavy ? s->heavy + lo : NULL;
    t.attract = 0;
    return t;
}

static int clamp_stars(int stars)
{
    return stars < GRAV_STARS_MIN ? GRAV_STARS_MIN : stars > GRAV_STARS_MAX ? GRAV_STARS_MAX : stars;
}

/* ---- Galaxy collision --------------------------------------------------------------
 * Each galaxy is a heavy core holding half its mass and a disc of equal-mass
 * stars with an exponential surface density between r_min and r_max. Stars
 * start on circular orbits computed from the disc's own forces (the tree,
 * with the scene's softening), plus a 10% random speed that keeps the disc
 * from being perfectly cold. The two galaxies then fall towards each other on
 * a parabolic orbit of pericentre q, both turning the same way as the orbit
 * (prograde), the encounter that throws out the longest tidal tails. */

/* The encounter: pericentre, eccentricity and where on the orbit the
 * galaxies start (degrees of true anomaly before pericentre), the turn of
 * the whole picture, and the two discs' inner radius, scale length and outer
 * radius. Chosen by watching runs: first passage after about 6 time units,
 * long tails, a merger after about 30. */
#define GAL_PERI      1.3
#define GAL_ECC       0.6
#define GAL_START_DEG 150.0
#define GAL_TILT_DEG  12.0
#define GAL_RMIN1     0.22
#define GAL_RD1       0.45
#define GAL_RMAX1     1.7
#define GAL_RMIN2     0.2
#define GAL_RD2       0.37
#define GAL_RMAX2     1.35

typedef struct Disc {
    double m_core, m_disc, r_min, r_d, r_max;
} Disc;

static void make_disc(NbSystem *s, int lo, int stars, double mstar, const Disc *d, Rng *rng, uint8_t *kind,
                      float *colour, int8_t *planet)
{
    set_body(s, lo, 0.0, 0.0, 0.0, 0.0, d->m_core);
    tag(s, kind, colour, planet, lo, GK_HEAVY, 11.0f / 15.0f, -1);
    for (int k = 1; k <= stars; k++) {
        double r;
        do { /* R e^(-R/r_d): the sum of two exponential variates */
            r = -d->r_d * log(urand(rng) * urand(rng));
        } while (r < d->r_min || r > d->r_max);
        const double a = 2.0 * PI * urand(rng);
        set_body(s, lo + k, r * cos(a), r * sin(a), 0.0, 0.0, mstar);
        tag(s, kind, colour, planet, lo + k, GK_STAR, 0.0f, -1);
    }
    NbSystem g = subsystem(s, lo, lo + stars + 1);
    nb_accel(&g);
    for (int k = 1; k <= stars; k++) {
        const double x = g.x[k], y = g.y[k];
        const double r = sqrt(x * x + y * y);
        const double gr = -(g.ax[k] * x + g.ay[k] * y) / r; /* inward pull */
        const double vc = gr > 0.0 ? sqrt(gr * r) : 0.0;
        const double sig = 0.1 * vc;
        g.vx[k] = -vc * y / r + sig * gauss(rng);
        g.vy[k] = vc * x / r + sig * gauss(rng);
    }
    place(s, lo, lo + stars + 1, 0.0, 0.0, 0.0, 0.0);
}

int grav_build_galaxies(NbSystem *s, int stars, uint32_t seed, uint8_t *kind, float *colour, int8_t *planet)
{
    Rng rng;
    rng_seed(&rng, (uint64_t)seed * 4u + 1u);
    stars = clamp_stars(stars);
    const Disc d1 = { 0.5, 0.5, GAL_RMIN1, GAL_RD1, GAL_RMAX1 };
    const Disc d2 = { 0.35, 0.35, GAL_RMIN2, GAL_RD2, GAL_RMAX2 };
    const double mstar = (d1.m_disc + d2.m_disc) / stars;
    const int n1 = (int)floor(stars * d1.m_disc / (d1.m_disc + d2.m_disc) + 0.5);
    const int n2 = stars - n1;
    make_disc(s, 0, n1, mstar, &d1, &rng, kind, colour, planet);
    make_disc(s, n1 + 1, n2, mstar, &d2, &rng, kind, colour, planet);
    const int n = stars + 2;

    /* A bound relative orbit of pericentre q and eccentricity e, starting on
     * the way in from apocentre, so the galaxies pass, fall back and merge. */
    const double m1 = d1.m_core + d1.m_disc, m2 = d2.m_core + d2.m_disc, mu = m1 + m2;
    const double q = GAL_PERI, e = GAL_ECC, p = q * (1.0 + e);
    const double f0 = -GAL_START_DEG * PI / 180.0;
    const double r0 = p / (1.0 + e * cos(f0));
    const double rx = r0 * cos(f0), ry = r0 * sin(f0);
    const double vr = sqrt(mu / p) * e * sin(f0), vt = sqrt(mu / p) * (1.0 + e * cos(f0));
    const double ux = vr * cos(f0) - vt * sin(f0), uy = vr * sin(f0) + vt * cos(f0);
    /* Turn the orbit so that the second galaxy starts to the right of the
     * first, a little below it. */
    const double turn = -f0 - GAL_TILT_DEG * PI / 180.0, c = cos(turn), sn = sin(turn);
    const double Rx = c * rx - sn * ry, Ry = sn * rx + c * ry;
    const double Ux = c * ux - sn * uy, Uy = sn * ux + c * uy;
    place(s, 0, n1 + 1, -m2 / mu * Rx, -m2 / mu * Ry, -m2 / mu * Ux, -m2 / mu * Uy);
    place(s, n1 + 1, n, m1 / mu * Rx, m1 / mu * Ry, m1 / mu * Ux, m1 / mu * Uy);

    s->n = n;
    place(s, 0, n, 0.0, 0.0, 0.0, 0.0);
    nb_accel(s);
    return n;
}

/* ---- Plummer sphere -------------------------------------------------------------------
 * The bodies move in a plane, so the scene is the Plummer model seen in
 * projection: surface density Sigma(R) proportional to (1 + R^2/a^2)^-2, mass
 * within R equal to M R^2 / (R^2 + a^2), cut at 95% of the mass. Velocities are
 * isotropic and Gaussian, with the dispersion from the planar Jeans equation
 * d(Sigma sigma^2)/dR = -Sigma g, where g(R) is the measured inward pull of
 * the stars themselves in radial bins. A last scaling makes 2K = -W exactly
 * (virial equilibrium with the tree's potential), so the cluster stays put. */
#define PLUMMER_CUT  0.95
#define PLUMMER_BINS 40

int grav_build_plummer(NbSystem *s, int stars, uint32_t seed, uint8_t *kind, float *colour, int8_t *planet)
{
    Rng rng;
    rng_seed(&rng, (uint64_t)seed * 4u + 2u);
    const int n = clamp_stars(stars);
    const double a = GRAV_PLUMMER_A, mstar = GRAV_PLUMMER_M / n;
    const double rmax = a * sqrt(PLUMMER_CUT / (1.0 - PLUMMER_CUT));
    for (int i = 0; i < n; i++) {
        const double u = PLUMMER_CUT * urand(&rng);
        const double r = a * sqrt(u / (1.0 - u));
        const double t = 2.0 * PI * urand(&rng);
        set_body(s, i, r * cos(t), r * sin(t), 0.0, 0.0, mstar);
        tag(s, kind, colour, planet, i, GK_STAR, 0.0f, -1);
    }
    s->n = n;
    place(s, 0, n, 0.0, 0.0, 0.0, 0.0);
    nb_accel(s);

    /* Mean inward pull in each radial bin. */
    double gsum[PLUMMER_BINS] = { 0 }, sig2[PLUMMER_BINS];
    int    gcnt[PLUMMER_BINS] = { 0 };
    const double dr = rmax / PLUMMER_BINS;
    for (int i = 0; i < n; i++) {
        const double r = sqrt(s->x[i] * s->x[i] + s->y[i] * s->y[i]);
        if (!(r > 0.0)) continue;
        int b = (int)(r / dr);
        if (b >= PLUMMER_BINS) b = PLUMMER_BINS - 1;
        gsum[b] += -(s->ax[i] * s->x[i] + s->ay[i] * s->y[i]) / r;
        gcnt[b]++;
    }
    double g[PLUMMER_BINS];
    for (int b = 0; b < PLUMMER_BINS; b++) {
        const double rc = (b + 0.5) * dr;
        if (gcnt[b] > 0) g[b] = gsum[b] / gcnt[b];
        else if (b > 0) g[b] = g[b - 1] * ((b - 0.5) * dr / rc) * ((b - 0.5) * dr / rc);
        else g[b] = 0.0;
        if (g[b] < 0.0) g[b] = 0.0;
    }
    /* Sigma sigma^2 at the middle of bin b = integral of Sigma g from there
     * to the edge (midpoint rule; Sigma up to a constant, which cancels). */
    double outer = 0.0;
    for (int b = PLUMMER_BINS - 1; b >= 0; b--) {
        const double rc = (b + 0.5) * dr;
        const double sd = 1.0 / ((a * a + rc * rc) * (a * a + rc * rc));
        const double here = sd * g[b] * dr;
        sig2[b] = (outer + 0.5 * here) / sd;
        outer += here;
    }
    for (int i = 0; i < n; i++) {
        const double r = sqrt(s->x[i] * s->x[i] + s->y[i] * s->y[i]);
        int b = (int)(r / dr);
        if (b >= PLUMMER_BINS) b = PLUMMER_BINS - 1;
        const double sg = sqrt(sig2[b]);
        s->vx[i] = sg * gauss(&rng);
        s->vy[i] = sg * gauss(&rng);
    }
    place(s, 0, n, 0.0, 0.0, 0.0, 0.0);

    const double k = nb_kinetic(s), w = nb_potential(s);
    if (k > 0.0 && w < 0.0) {
        const double f = sqrt(-w / (2.0 * k));
        for (int i = 0; i < n; i++) {
            s->vx[i] *= f;
            s->vy[i] *= f;
        }
    }
    return n; /* positions unchanged since nb_accel: accelerations are current */
}

/* ---- Solar system ----------------------------------------------------------------------
 * A Sun of mass 1 and six planets with roughly the solar system's mass ratios
 * on orbits squeezed inwards to fit the screen, and a comet on an eccentric
 * orbit that crosses the outer planets'. Phases are random. */

static const struct {
    double a, e, m;
    int    colour; /* material palette index */
} PLANETS[GRAV_PLANETS] = {
    { 0.50, 0.17, 1.7e-7, 0 },  /* steel                       */
    { 0.80, 0.01, 2.4e-6, 14 }, /* sand                        */
    { 1.10, 0.02, 3.0e-6, 7 },  /* blue                        */
    { 1.60, 0.09, 3.2e-7, 12 }, /* brick                       */
    { 2.80, 0.05, 9.5e-4, 10 }, /* copper: the Jupiter of this system */
    { 4.00, 0.06, 2.9e-4, 6 },  /* yellow                      */
    { 2.30, 0.85, 1e-10, 5 },   /* pale cyan: the comet        */
};

int grav_build_solar(NbSystem *s, uint32_t seed, uint8_t *kind, float *colour, int8_t *planet)
{
    Rng rng;
    rng_seed(&rng, (uint64_t)seed * 4u + 3u);
    set_body(s, 0, 0.0, 0.0, 0.0, 0.0, 1.0);
    tag(s, kind, colour, planet, 0, GK_SUN, 6.0f / 15.0f, -1);
    for (int k = 0; k < GRAV_PLANETS; k++) {
        const double a = PLANETS[k].a, e = PLANETS[k].e, m = PLANETS[k].m;
        const double mu = 1.0 + m, p = a * (1.0 - e * e);
        const double w = 2.0 * PI * urand(&rng); /* argument of pericentre */
        const double f = 2.0 * PI * urand(&rng); /* true anomaly           */
        const double r = p / (1.0 + e * cos(f));
        const double vr = sqrt(mu / p) * e * sin(f), vt = sqrt(mu / p) * (1.0 + e * cos(f));
        const double ang = w + f;
        set_body(s, k + 1, r * cos(ang), r * sin(ang), vr * cos(ang) - vt * sin(ang),
                 vr * sin(ang) + vt * cos(ang), m);
        tag(s, kind, colour, planet, k + 1, GK_PLANET, (float)PLANETS[k].colour / 15.0f, k);
    }
    s->n = GRAV_PLANETS + 1;
    place(s, 0, s->n, 0.0, 0.0, 0.0, 0.0);
    nb_accel(s);
    return s->n;
}

/* ---- Figure eight ------------------------------------------------------------------------ */

int grav_build_figure8(NbSystem *s, uint8_t *kind, float *colour, int8_t *planet)
{
    /* Names avoid x1/y1: some math.h headers declare Bessel functions y0, y1. */
    const double px = 0.97000436, py = -0.24308753;
    const double vx3 = -0.93240737, vy3 = -0.86473146;
    set_body(s, 0, px, py, -0.5 * vx3, -0.5 * vy3, 1.0);
    set_body(s, 1, -px, -py, -0.5 * vx3, -0.5 * vy3, 1.0);
    set_body(s, 2, 0.0, 0.0, vx3, vy3, 1.0);
    tag(s, kind, colour, planet, 0, GK_PLANET, 2.0f / 15.0f, 0);
    tag(s, kind, colour, planet, 1, GK_PLANET, 1.0f / 15.0f, 1);
    tag(s, kind, colour, planet, 2, GK_PLANET, 3.0f / 15.0f, 2);
    s->n = 3;
    nb_accel(s);
    return 3;
}

/* ---- Two bodies (tests) --------------------------------------------------------------------- */

int grav_build_two_body(NbSystem *s, double m1, double m2, double a, double e)
{
    const double mu = m1 + m2, q = a * (1.0 - e);
    const double vp = sqrt(mu * (1.0 + e) / q); /* relative speed at pericentre */
    set_body(s, 0, -m2 / mu * q, 0.0, 0.0, -m2 / mu * vp, m1);
    set_body(s, 1, m1 / mu * q, 0.0, 0.0, m1 / mu * vp, m2);
    if (s->heavy) s->heavy[0] = s->heavy[1] = 0;
    s->n = 2;
    nb_accel(s);
    return 2;
}
