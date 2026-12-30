/* bands.c: see bands.h. The first three functions are the two-slit check's
 * reference, moved here unchanged from test.c so the demo's chart can draw
 * exactly the reference the test measures against. */
#include "bands.h"

#include <math.h>

#include "ripple.h"

#define PI 3.14159265358979323846
#define C  RIPPLE_COURANT

/* Wavenumber, radians per cell, of a wave at frequency omega whose crests
 * move in direction theta: the root of the scheme's dispersion relation
 *     sin^2(k cos(theta) / 2) + sin^2(k sin(theta) / 2) = sin^2(omega / 2) / C^2,
 * by bisection (the left side rises with k up to k = pi). */
double bands_grid_k(double theta, double omega)
{
    const double target = sin(0.5 * omega) * sin(0.5 * omega) / (C * C);
    const double cx = cos(theta), cy = sin(theta);
    double lo = 0.0, hi = PI;
    for (int i = 0; i < 100; i++) {
        const double k = 0.5 * (lo + hi);
        const double sx = sin(0.5 * k * cx), sy = sin(0.5 * k * cy);
        if (sx * sx + sy * sy < target) lo = k;
        else hi = k;
    }
    return 0.5 * (lo + hi);
}

/* Phase gathered per cell of distance by the far field of a point source, in
 * direction g. By stationary phase it is the largest k(theta) cos(theta - g)
 * over the crest directions theta: the wave whose energy travels along g.
 * The grid is only slightly anisotropic, so that theta lies within a few
 * hundredths of a radian of g; a golden-section search finds it. */
double bands_phase_rate(double g, double omega)
{
    const double r = 0.5 * (sqrt(5.0) - 1.0);
    double a = g - 0.2, b = g + 0.2;
    double x1 = b - r * (b - a), x2 = a + r * (b - a);
    double f1 = bands_grid_k(x1, omega) * cos(x1 - g), f2 = bands_grid_k(x2, omega) * cos(x2 - g);
    for (int i = 0; i < 80; i++) {
        if (f1 < f2) {
            a = x1;
            x1 = x2;
            f1 = f2;
            x2 = a + r * (b - a);
            f2 = bands_grid_k(x2, omega) * cos(x2 - g);
        } else {
            b = x2;
            x2 = x1;
            f2 = f1;
            x1 = b - r * (b - a);
            f1 = bands_grid_k(x1, omega) * cos(x1 - g);
        }
    }
    return f1 > f2 ? f1 : f2;
}

/* y > 0 where the two paths' phases on this grid differ by 2 pi m, by
 * bisection; the difference rises monotonically with y. */
double bands_position_exact(double L, double d, int m, double omega)
{
    double lo = 0.0, hi = 2.0 * L;
    for (int i = 0; i < 100; i++) {
        const double y = 0.5 * (lo + hi);
        const double yf = y + 0.5 * d, yn = y - 0.5 * d; /* far and near slit */
        const double phase = bands_phase_rate(atan2(yf, L), omega) * hypot(L, yf) -
                             bands_phase_rate(atan2(yn, L), omega) * hypot(L, yn);
        if (phase < 2.0 * PI * m) lo = y;
        else hi = y;
    }
    return 0.5 * (lo + hi);
}

/* ---- The table ------------------------------------------------------------ */

void bands_table_build(BandTable *t, double omega)
{
    t->omega = omega;
    for (int j = 0; j <= BANDS_TABLE_N; j++)
        t->rate[j] = bands_phase_rate(0.25 * PI * j / BANDS_TABLE_N, omega);
}

/* Entry j, reflected at both ends: kappa is even about 0 and about 45
 * degrees, so the points beyond either end mirror those inside. */
static double entry(const BandTable *t, int j)
{
    if (j < 0) j = -j;
    if (j > BANDS_TABLE_N) j = 2 * BANDS_TABLE_N - j;
    return t->rate[j];
}

double bands_table_rate(const BandTable *t, double dx, double dy)
{
    double th = atan2(fabs(dy), fabs(dx)); /* 0 .. 90 degrees */
    if (th > 0.25 * PI) th = 0.5 * PI - th; /* 0 .. 45 */
    const double u = th / (0.25 * PI) * BANDS_TABLE_N;
    int j = (int)floor(u);
    if (j >= BANDS_TABLE_N) j = BANDS_TABLE_N - 1;
    if (j < 0) j = 0;
    const double s = u - j;
    const double p0 = entry(t, j - 1), p1 = entry(t, j), p2 = entry(t, j + 1), p3 = entry(t, j + 2);
    /* Catmull-Rom: the cubic through p1 and p2 with slopes (p2 - p0)/2 and
     * (p3 - p1)/2. */
    return p1 + 0.5 * s * (p2 - p0 + s * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + s * (3.0 * (p1 - p2) + p3 - p0)));
}

double bands_phase_diff(const BandTable *t, double ax, double ay, double bx, double by, double x,
                        double y)
{
    const double adx = x - ax, ady = y - ay, bdx = x - bx, bdy = y - by;
    return bands_table_rate(t, adx, ady) * hypot(adx, ady) - bands_table_rate(t, bdx, bdy) * hypot(bdx, bdy);
}

double bands_position(const BandTable *t, double L, double d, int m)
{
    const double target = 2.0 * PI * m;
    double lo = 0.0, hi = 2.0 * L;
    /* Far source at -d/2, near at +d/2, the line at x = L. */
    if (bands_phase_diff(t, 0.0, -0.5 * d, 0.0, 0.5 * d, L, hi) < target) return -1.0;
    for (int i = 0; i < 60; i++) {
        const double y = 0.5 * (lo + hi);
        if (bands_phase_diff(t, 0.0, -0.5 * d, 0.0, 0.5 * d, L, y) < target) lo = y;
        else hi = y;
    }
    return 0.5 * (lo + hi);
}
