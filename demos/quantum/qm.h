/* qm.h: a solver for the two-dimensional time-dependent Schrodinger equation
 *
 *     i dpsi/dt = -1/2 (d2/dx2 + d2/dy2) psi + V psi
 *
 * in units where hbar = m = 1 and lengths are grid cells, by the split-step
 * Fourier method (Strang splitting): half a step of the potential in real
 * space, a whole step of the kinetic energy in Fourier space, half a step of
 * the potential again. The FFT is written here (radix 2, no allocation).
 *
 * The grid is periodic, nx by ny cells, both powers of two. Cell (i, j)
 * covers [i, i+1) x [j, j+1), so its centre is (i + 0.5, j + 0.5); arrays are
 * row-major with row 0 at the bottom, like a DEMO_FIELD. A complex absorbing
 * potential at the four edges (optional) removes waves before they wrap
 * around. All state is static (MEM-2); one grid exists at a time.
 *
 * Solver only: no scenes, no drawing, no demo interface.
 */
#ifndef QM_H
#define QM_H

#define QM_MAX_CELLS 65536 /* nx * ny                                         */
#define QM_MAX_SIDE  4096  /* largest nx or ny                                */
#define QM_MIN_SIDE  4     /* smallest nx or ny                               */

/* Start a grid of nx by ny cells (powers of two, QM_MIN_SIDE..QM_MAX_SIDE,
 * nx * ny <= QM_MAX_CELLS) with time step dt. psi and V become 0 and the
 * absorber is off. Returns 1 on success, 0 (and changes nothing) if a size is
 * not allowed or dt is not finite and positive. */
int qm_setup(int nx, int ny, double dt);

int    qm_nx(void);
int    qm_ny(void);
double qm_dt(void);

/* A new time step: rebuilds the kinetic and potential tables. Ignored if dt
 * is not finite and positive. */
void qm_set_dt(double dt);

/* The real potential V, nx * ny doubles. Write into it, then call
 * qm_potential_changed for the cells written (an inclusive rectangle of cell
 * indices, clamped to the grid) so the half-step table follows. */
double *qm_potential(void);
void    qm_potential_changed(int i0, int j0, int i1, int j1);

/* Complex absorbing potential -i W with W = strength * (s_x^2 + s_y^2), where
 * s is how far a cell centre lies into a band `width` cells wide at each edge,
 * from 0 at the inner side of the band to 1 at the edge. strength <= 0 or
 * width <= 0 turns it off. Rebuilds the potential table. */
void   qm_set_absorber(double width, double strength);
double qm_absorber_width(void);
double qm_absorber_strength(void);

/* psi = a Gaussian packet moving with wave vector (kx, ky), sampled at cell
 * centres and normalised so that the sum of |psi|^2 over the grid is 1:
 *     psi = exp(-u^2 / (4 s_along^2) - v^2 / (4 s_across^2) + i k.(r - r0)),
 * where u and v are the distances from (x0, y0) along k and across it (along
 * x if k = 0). |psi|^2 then has standard deviations s_along and s_across. The
 * packet is not wrapped: keep it away from the edges. */
void qm_set_packet(double x0, double y0, double s_along, double s_across, double kx, double ky);

/* psi = 0 everywhere. */
void qm_clear(void);

/* One time step of length dt. */
void qm_step(void);

/* The wave function, nx * ny doubles each, valid until the next qm_ call. */
const double *qm_re(void);
const double *qm_im(void);

/* Sum of |psi|^2 over the grid (the probability in the box). */
double qm_norm(void);

/* <psi|H|psi> / <psi|psi>, H = T + V (the real potential, not the absorber).
 * The kinetic part is taken in Fourier space, exactly as the solver sees it.
 * Uses scratch buffers; psi is not changed. 0 if psi is 0. */
double qm_energy(void);

/* Means and standard deviations of |psi|^2 in x and y (cell centres, no
 * wrapping). All 0 if psi is 0. Any pointer may be NULL. */
void qm_moments(double *mx, double *my, double *sx, double *sy);

/* Probability current j_x = Im(conj(psi) dpsi/dx) through the vertical line
 * x = i + 0.5 (the centres of column i), with an 8th-order central
 * difference; i must be at least 4 cells from either side. Returns the total
 * over all rows; row_flux (ny doubles, may be NULL) receives each row's. */
double qm_flux_x(int i, double *row_flux);

#endif /* QM_H */
