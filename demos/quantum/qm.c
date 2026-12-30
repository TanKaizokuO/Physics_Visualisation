/* qm.c: the split-step Fourier solver described in qm.h.
 *
 * One step (Strang splitting, second order in dt):
 *
 *     psi <- P * psi,   P = exp(-i V dt/2 - W dt/2)      (real space)
 *     psi <- F^-1 K F psi,   K = exp(-i dt (kx^2 + ky^2)/2)
 *     psi <- P * psi
 *
 * The kinetic factor is exact for every wavenumber the grid holds (|k| <= pi
 * per cell), so a free packet moves and spreads exactly, in every direction;
 * the only error is the splitting, which comes from the commutator of T and V
 * and so only where V varies. With W = 0 every factor has modulus 1 and the
 * FFT pair is unitary, so the norm is kept to rounding.
 *
 * The 2D FFT is done as two passes of a "vector" radix-2 FFT, each one
 * transforming along the row index with whole rows as the elements (the inner
 * loop runs along a row, contiguous in memory, so the compiler vectorises it),
 * with a transpose in between:
 *
 *     forward:  rows of y (decimation in frequency) -> transpose -> rows of x
 *     inverse:  rows of x (decimation in time) -> transpose -> rows of y
 *
 * Decimation in frequency leaves its output in bit-reversed order and
 * decimation in time takes its input in that order, so no bit-reversal pass
 * is needed: the kinetic table is simply stored in the same order, and the
 * Fourier-space array is transposed ([kx][ky]), which no one else sees. The
 * 1 / (nx ny) of the inverse transform is folded into the kinetic table.
 */
#include "qm.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define TWO_PI 6.28318530717958647692

static struct {
    int    nx, ny;
    double dt;
    double ab_width, ab_strength;
} g;

/* Wave function and buffers, all row-major [y][x] except the Fourier space
 * ones, which are [kx][ky] in bit-reversed order. */
static double psi_re[QM_MAX_CELLS], psi_im[QM_MAX_CELLS];
static double scr_re[QM_MAX_CELLS], scr_im[QM_MAX_CELLS]; /* real space, scratch     */
static double fou_re[QM_MAX_CELLS], fou_im[QM_MAX_CELLS]; /* Fourier space           */
static double kin_re[QM_MAX_CELLS], kin_im[QM_MAX_CELLS]; /* K / (nx ny), [kx][ky]    */
static double pot_re[QM_MAX_CELLS], pot_im[QM_MAX_CELLS]; /* P, [y][x]                */
static double pot_v[QM_MAX_CELLS];                        /* V, [y][x]                */

/* Half the squared wavenumber at each bit-reversed position, per axis. */
static double half_kx2[QM_MAX_SIDE], half_ky2[QM_MAX_SIDE];
/* Absorber profiles s^2 per column and per row. */
static double ab_x[QM_MAX_SIDE], ab_y[QM_MAX_SIDE];

/* tw[t] = exp(-2 pi i t / QM_MAX_SIDE). */
static double tw_re[QM_MAX_SIDE / 2], tw_im[QM_MAX_SIDE / 2];
static int    tw_ready;

/* ---- FFT ------------------------------------------------------------------- */

static void twiddles(void)
{
    if (tw_ready) return;
    for (int t = 0; t < QM_MAX_SIDE / 2; t++) {
        const double a = -TWO_PI * (double)t / (double)QM_MAX_SIDE;
        tw_re[t] = cos(a);
        tw_im[t] = sin(a);
    }
    tw_ready = 1;
}

/* Forward FFT (exp(-i ...)) along the row index of an n-row, m-column array:
 * decimation in frequency, output rows in bit-reversed order. */
static void vfft_dif(double *re, double *im, int n, int m)
{
    for (int len = n >> 1; len >= 1; len >>= 1) {
        const int stride = QM_MAX_SIDE / (2 * len);
        for (int s = 0; s < n; s += 2 * len) {
            for (int j = 0; j < len; j++) {
                double *restrict ar = re + (size_t)(s + j) * (size_t)m;
                double *restrict ai = im + (size_t)(s + j) * (size_t)m;
                double *restrict br = re + (size_t)(s + j + len) * (size_t)m;
                double *restrict bi = im + (size_t)(s + j + len) * (size_t)m;
                if (j == 0) {
                    for (int x = 0; x < m; x++) {
                        const double tr = ar[x] - br[x], ti = ai[x] - bi[x];
                        ar[x] += br[x];
                        ai[x] += bi[x];
                        br[x] = tr;
                        bi[x] = ti;
                    }
                } else {
                    const double wr = tw_re[j * stride], wi = tw_im[j * stride];
                    for (int x = 0; x < m; x++) {
                        const double tr = ar[x] - br[x], ti = ai[x] - bi[x];
                        ar[x] += br[x];
                        ai[x] += bi[x];
                        br[x] = tr * wr - ti * wi;
                        bi[x] = tr * wi + ti * wr;
                    }
                }
            }
        }
    }
}

/* Inverse FFT (exp(+i ...), unscaled) along the row index: decimation in
 * time, input rows in bit-reversed order, output in natural order. */
static void vfft_dit_inv(double *re, double *im, int n, int m)
{
    for (int len = 1; len < n; len <<= 1) {
        const int stride = QM_MAX_SIDE / (2 * len);
        for (int s = 0; s < n; s += 2 * len) {
            for (int j = 0; j < len; j++) {
                double *restrict ar = re + (size_t)(s + j) * (size_t)m;
                double *restrict ai = im + (size_t)(s + j) * (size_t)m;
                double *restrict br = re + (size_t)(s + j + len) * (size_t)m;
                double *restrict bi = im + (size_t)(s + j + len) * (size_t)m;
                if (j == 0) {
                    for (int x = 0; x < m; x++) {
                        const double tr = br[x], ti = bi[x];
                        br[x] = ar[x] - tr;
                        bi[x] = ai[x] - ti;
                        ar[x] += tr;
                        ai[x] += ti;
                    }
                } else {
                    const double wr = tw_re[j * stride], wi = -tw_im[j * stride];
                    for (int x = 0; x < m; x++) {
                        const double tr = br[x] * wr - bi[x] * wi;
                        const double ti = br[x] * wi + bi[x] * wr;
                        br[x] = ar[x] - tr;
                        bi[x] = ai[x] - ti;
                        ar[x] += tr;
                        ai[x] += ti;
                    }
                }
            }
        }
    }
}

/* dst (cols x rows) = transpose of src (rows x cols), in 16 x 16 tiles. */
static void transpose(const double *restrict src, double *restrict dst, int rows, int cols)
{
    enum { TILE = 16 };
    for (int r0 = 0; r0 < rows; r0 += TILE) {
        const int r1 = r0 + TILE < rows ? r0 + TILE : rows;
        for (int c0 = 0; c0 < cols; c0 += TILE) {
            const int c1 = c0 + TILE < cols ? c0 + TILE : cols;
            for (int r = r0; r < r1; r++)
                for (int c = c0; c < c1; c++) dst[(size_t)c * (size_t)rows + (size_t)r] = src[(size_t)r * (size_t)cols + (size_t)c];
        }
    }
}

/* scr (real space, destroyed) -> fou (Fourier space, [kx][ky]). */
static void forward_2d(void)
{
    vfft_dif(scr_re, scr_im, g.ny, g.nx);
    transpose(scr_re, fou_re, g.ny, g.nx);
    transpose(scr_im, fou_im, g.ny, g.nx);
    vfft_dif(fou_re, fou_im, g.nx, g.ny);
}

/* fou (Fourier space, destroyed) -> psi (real space). */
static void inverse_2d(void)
{
    vfft_dit_inv(fou_re, fou_im, g.nx, g.ny);
    transpose(fou_re, psi_re, g.nx, g.ny);
    transpose(fou_im, psi_im, g.nx, g.ny);
    vfft_dit_inv(psi_re, psi_im, g.ny, g.nx);
}

/* ---- Tables ---------------------------------------------------------------------- */

static int log2_exact(int n)
{
    int l = 0;
    while ((1 << l) < n) l++;
    return (1 << l) == n ? l : -1;
}

static int bit_reverse(int v, int bits)
{
    int r = 0;
    for (int b = 0; b < bits; b++) r |= ((v >> b) & 1) << (bits - 1 - b);
    return r;
}

/* Half the squared wavenumber of the mode at bit-reversed position p of an
 * n-point FFT: frequency f = bitrev(p), k = 2 pi f / n for f < n/2 and
 * 2 pi (f - n) / n from there (the Nyquist mode, f = n/2, has k^2 = pi^2). */
static void half_k2_table(double *out, int n)
{
    const int bits = log2_exact(n);
    for (int p = 0; p < n; p++) {
        int f = bit_reverse(p, bits);
        if (f >= n / 2) f -= n;
        const double k = TWO_PI * (double)f / (double)n;
        out[p] = 0.5 * k * k;
    }
}

static void build_kinetic(void)
{
    const double scale = 1.0 / ((double)g.nx * (double)g.ny);
    for (int i = 0; i < g.nx; i++) {
        double *kr = kin_re + (size_t)i * (size_t)g.ny, *ki = kin_im + (size_t)i * (size_t)g.ny;
        for (int j = 0; j < g.ny; j++) {
            const double phase = g.dt * (half_kx2[i] + half_ky2[j]);
            kr[j] = cos(phase) * scale;
            ki[j] = -sin(phase) * scale;
        }
    }
}

static void build_potential_rect(int i0, int j0, int i1, int j1)
{
    if (i0 < 0) i0 = 0;
    if (j0 < 0) j0 = 0;
    if (i1 > g.nx - 1) i1 = g.nx - 1;
    if (j1 > g.ny - 1) j1 = g.ny - 1;
    const double hdt = 0.5 * g.dt;
    const double w = g.ab_strength;
    for (int j = j0; j <= j1; j++) {
        for (int i = i0; i <= i1; i++) {
            const size_t k = (size_t)j * (size_t)g.nx + (size_t)i;
            const double damp = w > 0.0 ? exp(-w * (ab_x[i] + ab_y[j]) * hdt) : 1.0;
            const double phase = -pot_v[k] * hdt;
            pot_re[k] = damp * cos(phase);
            pot_im[k] = damp * sin(phase);
        }
    }
}

static void absorber_profile(double *out, int n, double width)
{
    for (int i = 0; i < n; i++) {
        const double c = (double)i + 0.5;
        double s = 0.0;
        if (width > 0.0) {
            if (c < width) s = (width - c) / width;
            else if (c > (double)n - width) s = (c - ((double)n - width)) / width;
        }
        out[i] = s * s;
    }
}

/* ---- Public ------------------------------------------------------------------------ */

int qm_setup(int nx, int ny, double dt)
{
    const int lx = log2_exact(nx), ly = log2_exact(ny);
    if (lx < 0 || ly < 0 || nx < QM_MIN_SIDE || ny < QM_MIN_SIDE || nx > QM_MAX_SIDE || ny > QM_MAX_SIDE) return 0;
    if ((long)nx * (long)ny > QM_MAX_CELLS) return 0;
    if (!isfinite(dt) || dt <= 0.0) return 0;
    twiddles();
    g.nx = nx;
    g.ny = ny;
    g.dt = dt;
    g.ab_width = 0.0;
    g.ab_strength = 0.0;
    const size_t n = (size_t)nx * (size_t)ny;
    memset(psi_re, 0, n * sizeof psi_re[0]);
    memset(psi_im, 0, n * sizeof psi_im[0]);
    memset(pot_v, 0, n * sizeof pot_v[0]);
    half_k2_table(half_kx2, nx);
    half_k2_table(half_ky2, ny);
    absorber_profile(ab_x, nx, 0.0);
    absorber_profile(ab_y, ny, 0.0);
    build_kinetic();
    build_potential_rect(0, 0, nx - 1, ny - 1);
    return 1;
}

int qm_nx(void) { return g.nx; }
int qm_ny(void) { return g.ny; }
double qm_dt(void) { return g.dt; }

void qm_set_dt(double dt)
{
    if (!isfinite(dt) || dt <= 0.0 || g.nx == 0) return;
    g.dt = dt;
    build_kinetic();
    build_potential_rect(0, 0, g.nx - 1, g.ny - 1);
}

double *qm_potential(void) { return pot_v; }

void qm_potential_changed(int i0, int j0, int i1, int j1)
{
    if (g.nx == 0 || i1 < i0 || j1 < j0) return;
    build_potential_rect(i0, j0, i1, j1);
}

void qm_set_absorber(double width, double strength)
{
    if (g.nx == 0) return;
    if (!(width > 0.0) || !(strength > 0.0) || !isfinite(width) || !isfinite(strength)) {
        width = 0.0;
        strength = 0.0;
    }
    g.ab_width = width;
    g.ab_strength = strength;
    absorber_profile(ab_x, g.nx, width);
    absorber_profile(ab_y, g.ny, width);
    build_potential_rect(0, 0, g.nx - 1, g.ny - 1);
}

double qm_absorber_width(void) { return g.ab_width; }
double qm_absorber_strength(void) { return g.ab_strength; }

void qm_set_packet(double x0, double y0, double s_along, double s_across, double kx, double ky)
{
    if (g.nx == 0) return;
    if (!(s_along > 0.0) || !(s_across > 0.0) || !isfinite(x0 + y0 + s_along + s_across + kx + ky)) {
        qm_clear();
        return;
    }
    const double kk = sqrt(kx * kx + ky * ky);
    const double c = kk > 0.0 ? kx / kk : 1.0, s = kk > 0.0 ? ky / kk : 0.0;
    const double qa = 1.0 / (4.0 * s_along * s_along), qc = 1.0 / (4.0 * s_across * s_across);
    double sum = 0.0;
    for (int j = 0; j < g.ny; j++) {
        double *pr = psi_re + (size_t)j * (size_t)g.nx, *pi = psi_im + (size_t)j * (size_t)g.nx;
        const double dy = (double)j + 0.5 - y0;
        for (int i = 0; i < g.nx; i++) {
            const double dx = (double)i + 0.5 - x0;
            const double u = dx * c + dy * s, v = dy * c - dx * s;
            const double e = u * u * qa + v * v * qc;
            if (e > 700.0) { /* below the smallest double: exactly 0 */
                pr[i] = 0.0;
                pi[i] = 0.0;
                continue;
            }
            const double a = exp(-e), phase = kx * dx + ky * dy;
            pr[i] = a * cos(phase);
            pi[i] = a * sin(phase);
            sum += a * a;
        }
    }
    if (!(sum > 0.0)) {
        qm_clear();
        return;
    }
    const double scale = 1.0 / sqrt(sum);
    const size_t n = (size_t)g.nx * (size_t)g.ny;
    for (size_t k = 0; k < n; k++) {
        psi_re[k] *= scale;
        psi_im[k] *= scale;
    }
}

void qm_clear(void)
{
    const size_t n = (size_t)g.nx * (size_t)g.ny;
    memset(psi_re, 0, n * sizeof psi_re[0]);
    memset(psi_im, 0, n * sizeof psi_im[0]);
}

void qm_step(void)
{
    if (g.nx == 0) return;
    const size_t n = (size_t)g.nx * (size_t)g.ny;
    {
        const double *restrict pr = pot_re, *restrict pi = pot_im;
        const double *restrict xr = psi_re, *restrict xi = psi_im;
        double *restrict sr = scr_re, *restrict si = scr_im;
        for (size_t k = 0; k < n; k++) {
            sr[k] = pr[k] * xr[k] - pi[k] * xi[k];
            si[k] = pr[k] * xi[k] + pi[k] * xr[k];
        }
    }
    forward_2d();
    {
        const double *restrict kr = kin_re, *restrict ki = kin_im;
        double *restrict fr = fou_re, *restrict fi = fou_im;
        for (size_t k = 0; k < n; k++) {
            const double a = fr[k], b = fi[k];
            fr[k] = a * kr[k] - b * ki[k];
            fi[k] = a * ki[k] + b * kr[k];
        }
    }
    inverse_2d();
    {
        const double *restrict pr = pot_re, *restrict pi = pot_im;
        double *restrict xr = psi_re, *restrict xi = psi_im;
        for (size_t k = 0; k < n; k++) {
            const double a = xr[k], b = xi[k];
            xr[k] = pr[k] * a - pi[k] * b;
            xi[k] = pr[k] * b + pi[k] * a;
        }
    }
}

const double *qm_re(void) { return psi_re; }
const double *qm_im(void) { return psi_im; }

double qm_norm(void)
{
    const size_t n = (size_t)g.nx * (size_t)g.ny;
    double s = 0.0;
    for (size_t k = 0; k < n; k++) s += psi_re[k] * psi_re[k] + psi_im[k] * psi_im[k];
    return s;
}

double qm_energy(void)
{
    if (g.nx == 0) return 0.0;
    const size_t n = (size_t)g.nx * (size_t)g.ny;
    double norm = 0.0, pot = 0.0;
    for (size_t k = 0; k < n; k++) {
        const double p = psi_re[k] * psi_re[k] + psi_im[k] * psi_im[k];
        norm += p;
        pot += p * pot_v[k];
    }
    if (!(norm > 0.0)) return 0.0;
    memcpy(scr_re, psi_re, n * sizeof scr_re[0]);
    memcpy(scr_im, psi_im, n * sizeof scr_im[0]);
    forward_2d();
    double kin = 0.0, total = 0.0;
    for (int i = 0; i < g.nx; i++) {
        const double *fr = fou_re + (size_t)i * (size_t)g.ny, *fi = fou_im + (size_t)i * (size_t)g.ny;
        for (int j = 0; j < g.ny; j++) {
            const double p = fr[j] * fr[j] + fi[j] * fi[j];
            total += p;
            kin += p * (half_kx2[i] + half_ky2[j]);
        }
    }
    return (total > 0.0 ? kin / total : 0.0) + pot / norm;
}

void qm_moments(double *mx, double *my, double *sx, double *sy)
{
    double s = 0.0, ax = 0.0, ay = 0.0;
    for (int j = 0; j < g.ny; j++) {
        const double *pr = psi_re + (size_t)j * (size_t)g.nx, *pi = psi_im + (size_t)j * (size_t)g.nx;
        double row = 0.0, rx = 0.0;
        for (int i = 0; i < g.nx; i++) {
            const double p = pr[i] * pr[i] + pi[i] * pi[i];
            row += p;
            rx += p * ((double)i + 0.5);
        }
        s += row;
        ax += rx;
        ay += row * ((double)j + 0.5);
    }
    double vx = 0.0, vy = 0.0;
    if (s > 0.0) {
        ax /= s;
        ay /= s;
        for (int j = 0; j < g.ny; j++) {
            const double *pr = psi_re + (size_t)j * (size_t)g.nx, *pi = psi_im + (size_t)j * (size_t)g.nx;
            const double dy = (double)j + 0.5 - ay;
            double row = 0.0, rxx = 0.0;
            for (int i = 0; i < g.nx; i++) {
                const double p = pr[i] * pr[i] + pi[i] * pi[i];
                const double dx = (double)i + 0.5 - ax;
                row += p;
                rxx += p * dx * dx;
            }
            vx += rxx;
            vy += row * dy * dy;
        }
        vx /= s;
        vy /= s;
    } else {
        ax = ay = 0.0;
    }
    if (mx) *mx = ax;
    if (my) *my = ay;
    if (sx) *sx = sqrt(vx);
    if (sy) *sy = sqrt(vy);
}

double qm_flux_x(int i, double *row_flux)
{
    static const double c[4] = { 4.0 / 5.0, -1.0 / 5.0, 4.0 / 105.0, -1.0 / 280.0 };
    double total = 0.0;
    const int ok = g.nx > 0 && i >= 4 && i < g.nx - 4;
    for (int j = 0; j < g.ny; j++) {
        double f = 0.0;
        if (ok) {
            const double *pr = psi_re + (size_t)j * (size_t)g.nx, *pi = psi_im + (size_t)j * (size_t)g.nx;
            double dr = 0.0, di = 0.0;
            for (int m = 1; m <= 4; m++) {
                dr += c[m - 1] * (pr[i + m] - pr[i - m]);
                di += c[m - 1] * (pi[i + m] - pi[i - m]);
            }
            f = pr[i] * di - pi[i] * dr;
        }
        if (row_flux) row_flux[j] = f;
        total += f;
    }
    return total;
}
