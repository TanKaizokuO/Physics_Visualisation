/* bands.h: where the bright bands of two coherent sources lie on this grid.
 * Shared by test.c, whose two-slit check uses the exact positions as its
 * reference, and demo.c, whose live chart draws that same reference.
 *
 * On this grid waves of one frequency are not equally long in every
 * direction (ripple.h, exact dispersion relation), so a band is not where
 * the path difference is m wavelengths, but where the phases gathered along
 * the two paths differ by 2 pi m: the phase along a path of length r in
 * direction g is kappa(g) r, kappa being the far-field phase rate of a point
 * source on the grid (see bands.c). Positions are in cells. Physics only:
 * nothing here knows about the demo interface.
 */
#ifndef RIPPLE_BANDS_H
#define RIPPLE_BANDS_H

/* Wavenumber, rad per cell, of a wave at omega (rad per step) whose crests
 * move in direction theta, from the scheme's dispersion relation. */
double bands_grid_k(double theta, double omega);

/* Phase gathered per cell by the far field of a point source in direction g
 * (stationary phase over the crest directions). */
double bands_phase_rate(double g, double omega);

/* The exact band: y > 0 from the axis, on a line L cells behind two sources
 * d cells apart, where the phases differ by 2 pi m. Bisection with
 * bands_phase_rate at every step: about 3 million sines, tens of
 * milliseconds, so the test uses it and the demo uses the table below. */
double bands_position_exact(double L, double d, int m, double omega);

/* kappa(g) tabulated for fast use in a running demo. The grid's dispersion
 * is the same for every direction related by its eight symmetries, so the
 * table covers 0..45 degrees, every 2.5 degrees, and the rest is folded onto
 * it. Catmull-Rom interpolation with the even symmetry at both ends; its
 * error moves a band by well under 0.01 cells (test.c checks it). Building it
 * costs 19 calls of bands_phase_rate, a few milliseconds. */
#define BANDS_TABLE_N 18

typedef struct BandTable {
    double omega;                    /* the frequency it was built for     */
    double rate[BANDS_TABLE_N + 1];  /* kappa at 0, 2.5, ... 45 degrees    */
} BandTable;

void bands_table_build(BandTable *t, double omega);

/* kappa in direction (dx, dy), any direction. */
double bands_table_rate(const BandTable *t, double dx, double dy);

/* Phase difference at (x, y): kappa r from source a minus kappa r from
 * source b, in radians. */
double bands_phase_diff(const BandTable *t, double ax, double ay, double bx, double by, double x,
                        double y);

/* bands_position_exact by the table: y > 0 from the axis on the line L
 * behind two sources d apart. Returns a negative number if band m does not
 * reach the line within 2L of the axis. */
double bands_position(const BandTable *t, double L, double d, int m);

#endif /* RIPPLE_BANDS_H */
