/* ripple.h: the ripple tank's solver (SPEC 10.2). The 2D wave equation
 *     u_tt + 2 beta u_t = c^2 (u_xx + u_yy)
 * on one fixed 512 x 288 grid, with absorbing edges and reflecting walls.
 * Physics only: nothing here knows about the demo interface, so demo.c (the
 * adapter) and test.c (the checks) share it.
 *
 * Units are grid cells and steps: the wave speed is RIPPLE_COURANT cells per
 * step (0.5, under the 2D stability limit 1/sqrt 2). Cell (x, y) is stored at
 * index y * RIPPLE_NX + x, row 0 at the bottom, which is exactly the layout of
 * a DEMO_FIELD layer, so the frame can point straight at the heights. Positions
 * passed to these functions are in cell indices: the centre of cell (x, y) is
 * at (x, y). The demo's world has the cell covering [x, x+1), so the adapter
 * subtracts half a cell.
 *
 * There is one tank, in static storage (3 grids of floats, 1.7 MB).
 */
#ifndef RIPPLE_H
#define RIPPLE_H

#define RIPPLE_NX      512
#define RIPPLE_NY      288
#define RIPPLE_BAND    24   /* absorbing band at every edge, cells          */
#define RIPPLE_COURANT 0.5  /* c dt / dx                                     */

enum {
    RIPPLE_EDGES_OPEN   = 0, /* sponge band plus a Mur boundary: waves leave */
    RIPPLE_EDGES_CLOSED = 1  /* edge cells held at 0, no sponge: a closed box */
};

/* Flat water, no walls, no damping. */
void ripple_reset(int edges);

/* Damping everywhere, as sigma = beta * dt per step (added to the sponge). */
void ripple_set_damping(double sigma);

/* One leapfrog step: u^{n+1} from u^n and u^{n-1}. */
void ripple_step(void);

/* Heights now (u^n) and one step earlier (u^{n-1}); valid until the next step. */
const float *ripple_height(void);
const float *ripple_previous(void);

/* Walls: 1 = wall (height held at 0, so waves reflect), 0 = water. */
const float *ripple_walls(void);

/* The scheme's exactly conserved energy (see ripple.c). It is constant only
 * in a closed tank with no damping. */
double ripple_energy(void);

/* Still water everywhere / no walls anywhere. */
void ripple_calm(void);
void ripple_clear_walls(void);

/* Set one cell's height now and one step earlier (tests: exact initial
 * conditions). Wall cells and cells outside the grid are ignored. */
void ripple_set_cell(int x, int y, float now, float before);

/* A Gaussian bump released at rest: amp * exp(-r^2 / (2 width^2)). With width
 * 6 cells, less than 1% of its amplitude lies at wavelengths of 12 cells, the
 * shortest the grid is allowed to carry. */
void ripple_add_drop(double cx, double cy, double amp, double width);

/* Walls: a disc, a stroke of discs, a rectangle (inclusive). on = 1 builds,
 * 0 removes. Either way the cells' heights become 0. */
void ripple_wall_disc(double cx, double cy, double r, int on);
void ripple_wall_segment(double xa, double ya, double xb, double yb, double r, int on);
void ripple_wall_rect(int xa, int ya, int xb, int yb, int on);

/* Where the slits of a barrier are: nslits (1 or 2) openings of `width` cells,
 * centred on yc (one slit) or on yc -/+ gap/2 (two). first[k] is the lowest
 * open row of slit k and centre[k] the centre of its open rows (a half-integer
 * when width is even). Returns the number of slits. */
int ripple_slit_layout(double yc, double gap, int width, int nslits, int first[2], double centre[2]);

/* A full-height barrier in columns x0 .. x0+thickness-1 with those slits. */
void ripple_barrier(int x0, int thickness, double yc, double gap, int width, int nslits);

/* Sources: add `value` to the current heights of one column or one cell.
 * Called after ripple_step, this is a forcing term in the equation. */
void ripple_drive_column(int x, float value);
void ripple_drive_cell(int x, int y, float value);

/* Angular frequency, rad per step, of a wave `wavelength` cells long running
 * along a grid axis, from the scheme's exact dispersion relation
 * sin(omega/2) = C sin(k/2). Driving at this frequency makes the waves on the
 * grid exactly that long, rather than about 0.9% shorter at 12 cells. */
double ripple_omega(double wavelength);

/* Forcing per step that makes a full column radiate plane waves of height 1:
 * 2 C^2 sin k (from the discrete 1D Green's function). */
double ripple_line_gain(double wavelength);

/* Forcing per step that makes one cell radiate circular waves of height 1 at
 * `distance` cells (2D far field: |u| = F / (4 C^2) sqrt(2 / (pi k r))). */
double ripple_point_gain(double wavelength, double distance);

#endif /* RIPPLE_H */
