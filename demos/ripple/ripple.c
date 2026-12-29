/* ripple.c: see ripple.h.
 *
 * Scheme. The standard second-order leapfrog (central differences in time
 * and space), with the damping term centred too:
 *     (1 + s) u+ = 2 u - (1 - s) u- + C^2 L u,     L u = uE + uW + uN + uS - 4u,
 * where u+, u, u- are the heights at steps n+1, n, n-1, C = c dt/dx = 0.5 and
 * s = beta dt is the damping per step (the sponge plus the damping slider).
 * With s = 0 this is the textbook scheme; for s >= 0 it stays stable up to
 * the same limit C <= 1/sqrt 2. u+ overwrites u- in place: each cell's new
 * value needs only its own old value from that grid.
 *
 * Conserved energy. Multiply the undamped scheme by (u+ - u-) and sum over the
 * cells: because L is symmetric (walls and closed edges are cells held at 0),
 *     E = sum (u+ - u)^2 - C^2 sum u+ (L u)
 * is the same after every step, to rounding. It equals
 * (u+ - u)^T (I + C^2 L / 4) (u+ - u) + (C^2/4) (u+ + u)^T (-L) (u+ + u), and
 * -L has eigenvalues below 8, so E >= 0 whenever C^2 <= 1/2: the energy check
 * and the stability limit are the same fact. A naive sum of squared heights
 * and slopes is not conserved by the scheme and would drift by itself.
 *
 * Open edges. Waves must leave the tank without coming back (SPEC 10.2 asks
 * for under 2% of the incoming height). Two parts:
 *  1. A first-order Mur boundary on the outermost cells,
 *        u+[0] = u[1] + (C - 1)/(C + 1) (u+[1] - u[0]),
 *     which lets a wave at normal incidence pass out. Its own reflection is
 *     about (1 - C^2) k^2 / 16 (0.7% at 16 cells, 1.3% at 12), but it grows
 *     at oblique incidence: (cos t - 1)/(cos t + 1), 17% at 45 degrees.
 *  2. A sponge over the 24-cell band in front of it: s = 0.1 depth^3, depth
 *     going from 0 at the inner edge of the band to 1 at the grid edge. A wave
 *     crossing the band and coming back loses a factor exp(-24 * 0.1 / cos t),
 *     0.09 at normal incidence and 0.03 at 45 degrees, which squashes what the
 *     Mur boundary returns. The cubic start keeps the sponge's own reflection,
 *     which comes from the change in damping, small: about s'''/(16 k^3 w)
 *     for a wave of k radians per cell and w radians per step, 0.02% at
 *     16 cells and 0.9% at 40.
 *
 * Walls. A wall cell's height is forced to 0 after every step. With a
 * 5-point stencil even a 1-cell wall passes nothing through, so walls reflect
 * fully (with a change of sign, like a fixed string end).
 */
#include "ripple.h"

#include <math.h>
#include <string.h>

#define NX RIPPLE_NX
#define NY RIPPLE_NY
#define NC (RIPPLE_NX * RIPPLE_NY)
#define C  RIPPLE_COURANT
#define C2 (RIPPLE_COURANT * RIPPLE_COURANT)
#define PI 3.14159265358979323846

#define SPONGE_MAX 0.1 /* s at the grid edge; see the notes above */

static struct {
    float u[2][NC];  /* u[cur] = u^n, u[cur ^ 1] = u^{n-1}            */
    float wall[NC];  /* 1 = wall, 0 = water                            */
    int   cur;
    int   edges;     /* RIPPLE_EDGES_OPEN or RIPPLE_EDGES_CLOSED        */
    float sponge_x[NX], sponge_y[NY]; /* s of the band, by column / row */
    float damping;   /* s everywhere                                    */
} tank;

/* Per-row factors 1/(1+s) and (1-s); scratch for ripple_step. */
static float row_a[NX], row_b[NX];

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* floor(v) or ceil(v) as an int, clamped to [lo, hi] while still a double:
 * converting a huge value (random pointer input) straight to int would be
 * undefined behaviour. */
static int cell_floor(double v, int lo, int hi)
{
    v = floor(v);
    return v < lo ? lo : v > hi ? hi : (int)v;
}

static int cell_ceil(double v, int lo, int hi)
{
    v = ceil(v);
    return v < lo ? lo : v > hi ? hi : (int)v;
}

static double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* Depth into the band, 0 outside it, 1/24 on its innermost cell, 1 at the
 * outermost one. */
static double band_depth(int i, int n)
{
    if (i < RIPPLE_BAND) return (double)(RIPPLE_BAND - i) / RIPPLE_BAND;
    if (i >= n - RIPPLE_BAND) return (double)(i - (n - RIPPLE_BAND - 1)) / RIPPLE_BAND;
    return 0.0;
}

void ripple_reset(int edges)
{
    memset(tank.u, 0, sizeof tank.u);
    memset(tank.wall, 0, sizeof tank.wall);
    tank.cur = 0;
    tank.edges = edges == RIPPLE_EDGES_CLOSED ? RIPPLE_EDGES_CLOSED : RIPPLE_EDGES_OPEN;
    tank.damping = 0.0f;
    const int open = tank.edges == RIPPLE_EDGES_OPEN;
    for (int x = 0; x < NX; x++) {
        double d = band_depth(x, NX);
        tank.sponge_x[x] = open ? (float)(SPONGE_MAX * d * d * d) : 0.0f;
    }
    for (int y = 0; y < NY; y++) {
        double d = band_depth(y, NY);
        tank.sponge_y[y] = open ? (float)(SPONGE_MAX * d * d * d) : 0.0f;
    }
}

void ripple_set_damping(double sigma)
{
    if (!(sigma >= 0.0)) sigma = 0.0; /* also catches NaN */
    if (sigma > 0.5) sigma = 0.5;
    tank.damping = (float)sigma;
}

/* Mur boundary on the four edges, then the corners from their neighbours. */
static void edges_open(const float *un, float *nx)
{
    const float k = (float)((C - 1.0) / (C + 1.0));
    for (int y = 1; y < NY - 1; y++) {
        const int l = y * NX, r = l + NX - 1;
        nx[l] = un[l + 1] + k * (nx[l + 1] - un[l]);
        nx[r] = un[r - 1] + k * (nx[r - 1] - un[r]);
    }
    for (int x = 1; x < NX - 1; x++) {
        const int b = x, t = (NY - 1) * NX + x;
        nx[b] = un[b + NX] + k * (nx[b + NX] - un[b]);
        nx[t] = un[t - NX] + k * (nx[t - NX] - un[t]);
    }
    const int bl = 0, br = NX - 1, tl = (NY - 1) * NX, tr = NC - 1;
    nx[bl] = 0.5f * (nx[bl + 1] + nx[bl + NX]);
    nx[br] = 0.5f * (nx[br - 1] + nx[br + NX]);
    nx[tl] = 0.5f * (nx[tl + 1] + nx[tl - NX]);
    nx[tr] = 0.5f * (nx[tr - 1] + nx[tr - NX]);

    /* Walls drawn over the edge still hold their cells at 0. */
    for (int x = 0; x < NX; x++) {
        nx[x] *= 1.0f - tank.wall[x];
        nx[tl + x] *= 1.0f - tank.wall[tl + x];
    }
    for (int y = 1; y < NY - 1; y++) {
        nx[y * NX] *= 1.0f - tank.wall[y * NX];
        nx[y * NX + NX - 1] *= 1.0f - tank.wall[y * NX + NX - 1];
    }
}

static void edges_closed(float *nx)
{
    for (int x = 0; x < NX; x++) {
        nx[x] = 0.0f;
        nx[(NY - 1) * NX + x] = 0.0f;
    }
    for (int y = 0; y < NY; y++) {
        nx[y * NX] = 0.0f;
        nx[y * NX + NX - 1] = 0.0f;
    }
}

void ripple_step(void)
{
    const float *restrict un = tank.u[tank.cur];
    float *restrict nx = tank.u[tank.cur ^ 1]; /* holds u^{n-1}, becomes u^{n+1} */
    const float *restrict wall = tank.wall;
    const float c2 = (float)C2;

    /* The damping of a cell is max(sponge of its column, sponge of its row)
     * plus the global damping. Rows outside the top and bottom bands all share
     * one table, so the divisions are done for about 50 rows, not 288. */
    float row_s = -1.0f;
    for (int y = 1; y < NY - 1; y++) {
        const float sy = tank.sponge_y[y];
        if (sy != row_s) {
            row_s = sy;
            for (int x = 0; x < NX; x++) {
                const float s = (tank.sponge_x[x] > sy ? tank.sponge_x[x] : sy) + tank.damping;
                row_a[x] = 1.0f / (1.0f + s);
                row_b[x] = 1.0f - s;
            }
        }
        const int row = y * NX;
        for (int x = 1; x < NX - 1; x++) {
            const int i = row + x;
            const float lap = un[i - 1] + un[i + 1] + un[i - NX] + un[i + NX] - 4.0f * un[i];
            const float v = (2.0f * un[i] - row_b[x] * nx[i] + c2 * lap) * row_a[x];
            nx[i] = v * (1.0f - wall[i]); /* a wall cell stays at 0 */
        }
    }

    if (tank.edges == RIPPLE_EDGES_OPEN) edges_open(un, nx);
    else edges_closed(nx);

    tank.cur ^= 1;
}

const float *ripple_height(void)
{
    return tank.u[tank.cur];
}

const float *ripple_previous(void)
{
    return tank.u[tank.cur ^ 1];
}

const float *ripple_walls(void)
{
    return tank.wall;
}

double ripple_energy(void)
{
    const float *u1 = tank.u[tank.cur];     /* u^{n+1} of the last step */
    const float *u0 = tank.u[tank.cur ^ 1]; /* u^n                      */
    double e = 0.0;
    for (int y = 1; y < NY - 1; y++) {
        for (int x = 1; x < NX - 1; x++) {
            const int i = y * NX + x;
            const double d = (double)u1[i] - (double)u0[i];
            const double lap = (double)u0[i - 1] + (double)u0[i + 1] + (double)u0[i - NX] +
                               (double)u0[i + NX] - 4.0 * (double)u0[i];
            e += d * d - C2 * (double)u1[i] * lap;
        }
    }
    return e;
}

void ripple_calm(void)
{
    memset(tank.u, 0, sizeof tank.u);
}

void ripple_clear_walls(void)
{
    memset(tank.wall, 0, sizeof tank.wall);
}

void ripple_set_cell(int x, int y, float now, float before)
{
    if (x < 0 || x >= NX || y < 0 || y >= NY) return;
    const int i = y * NX + x;
    if (tank.wall[i] != 0.0f) return;
    tank.u[tank.cur][i] = now;
    tank.u[tank.cur ^ 1][i] = before;
}

void ripple_add_drop(double cx, double cy, double amp, double width)
{
    if (!(width > 0.0) || !isfinite(cx) || !isfinite(cy) || !isfinite(amp)) return;
    const double reach = 4.0 * width; /* exp(-8): nothing visible is cut off */
    const int xa = cell_floor(cx - reach, 1, NX - 2);
    const int xb = cell_ceil(cx + reach, 1, NX - 2);
    const int ya = cell_floor(cy - reach, 1, NY - 2);
    const int yb = cell_ceil(cy + reach, 1, NY - 2);
    const double k = 1.0 / (2.0 * width * width);
    for (int y = ya; y <= yb; y++) {
        for (int x = xa; x <= xb; x++) {
            const double dx = x - cx, dy = y - cy, r2 = dx * dx + dy * dy;
            if (r2 > reach * reach) continue;
            const int i = y * NX + x;
            if (tank.wall[i] != 0.0f) continue;
            const float v = (float)(amp * exp(-r2 * k));
            tank.u[0][i] += v; /* the same bump at both times: released at rest */
            tank.u[1][i] += v;
        }
    }
}

void ripple_wall_disc(double cx, double cy, double r, int on)
{
    if (!(r >= 0.0) || !isfinite(cx) || !isfinite(cy)) return;
    const int xa = cell_floor(cx - r, 0, NX - 1);
    const int xb = cell_ceil(cx + r, 0, NX - 1);
    const int ya = cell_floor(cy - r, 0, NY - 1);
    const int yb = cell_ceil(cy + r, 0, NY - 1);
    const float w = on ? 1.0f : 0.0f;
    for (int y = ya; y <= yb; y++) {
        for (int x = xa; x <= xb; x++) {
            const double dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy > r * r) continue;
            const int i = y * NX + x;
            tank.wall[i] = w;
            tank.u[0][i] = 0.0f;
            tank.u[1][i] = 0.0f;
        }
    }
}

void ripple_wall_segment(double xa, double ya, double xb, double yb, double r, int on)
{
    if (!isfinite(xa) || !isfinite(ya) || !isfinite(xb) || !isfinite(yb) || !(r >= 0.0)) return;
    /* Keep both ends just outside the grid at most, so a wild pointer cannot
     * ask for billions of discs; nothing beyond the grid could be drawn anyway. */
    const double m = r + 1.0;
    xa = clampd(xa, -m, NX - 1 + m);
    xb = clampd(xb, -m, NX - 1 + m);
    ya = clampd(ya, -m, NY - 1 + m);
    yb = clampd(yb, -m, NY - 1 + m);
    const double len = hypot(xb - xa, yb - ya);
    const int n = (int)ceil(len / 0.5); /* a disc every half cell: no gaps */
    for (int k = 0; k <= n; k++) {
        const double t = n > 0 ? (double)k / n : 0.0;
        ripple_wall_disc(xa + t * (xb - xa), ya + t * (yb - ya), r, on);
    }
}

void ripple_wall_rect(int xa, int ya, int xb, int yb, int on)
{
    xa = clampi(xa, 0, NX - 1);
    xb = clampi(xb, 0, NX - 1);
    ya = clampi(ya, 0, NY - 1);
    yb = clampi(yb, 0, NY - 1);
    const float w = on ? 1.0f : 0.0f;
    for (int y = ya; y <= yb; y++) {
        for (int x = xa; x <= xb; x++) {
            const int i = y * NX + x;
            tank.wall[i] = w;
            tank.u[0][i] = 0.0f;
            tank.u[1][i] = 0.0f;
        }
    }
}

int ripple_slit_layout(double yc, double gap, int width, int nslits, int first[2], double centre[2])
{
    if (nslits < 1 || width < 1) return 0;
    if (nslits > 2) nslits = 2;
    for (int k = 0; k < nslits; k++) {
        const double ys = nslits == 1 ? yc : yc + (k == 0 ? -0.5 : 0.5) * gap;
        first[k] = (int)floor(ys - 0.5 * (width - 1) + 0.5);
        centre[k] = first[k] + 0.5 * (width - 1);
    }
    return nslits;
}

void ripple_barrier(int x0, int thickness, double yc, double gap, int width, int nslits)
{
    int first[2] = { 0, 0 };
    double centre[2];
    const int n = ripple_slit_layout(yc, gap, width, nslits, first, centre);
    for (int x = x0; x < x0 + thickness; x++) {
        if (x < 0 || x >= NX) continue;
        for (int y = 0; y < NY; y++) {
            int open = 0;
            for (int k = 0; k < n; k++)
                if (y >= first[k] && y < first[k] + width) open = 1;
            const int i = y * NX + x;
            tank.wall[i] = open ? 0.0f : 1.0f;
            tank.u[0][i] = 0.0f;
            tank.u[1][i] = 0.0f;
        }
    }
}

void ripple_drive_column(int x, float value)
{
    if (x < 0 || x >= NX) return;
    float *u = tank.u[tank.cur];
    for (int y = 0; y < NY; y++) {
        const int i = y * NX + x;
        u[i] += value * (1.0f - tank.wall[i]);
    }
}

void ripple_drive_cell(int x, int y, float value)
{
    if (x < 0 || x >= NX || y < 0 || y >= NY) return;
    const int i = y * NX + x;
    tank.u[tank.cur][i] += value * (1.0f - tank.wall[i]);
}

double ripple_omega(double wavelength)
{
    return 2.0 * asin(C * sin(PI / wavelength));
}

double ripple_line_gain(double wavelength)
{
    return 2.0 * C2 * sin(2.0 * PI / wavelength);
}

double ripple_point_gain(double wavelength, double distance)
{
    const double k = 2.0 * PI / wavelength;
    return 4.0 * C2 * sqrt(PI * k * distance / 2.0);
}
