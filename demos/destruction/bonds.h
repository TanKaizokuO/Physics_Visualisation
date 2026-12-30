/* bonds.h: bonded circles for the destruction demo, built on the circle
 * engine (engines/circles/include/pe.h) through its public API only.
 *
 * Structures are circles packed in a triangular pattern, rows offset by one
 * radius like bricks, each touching up to six neighbours. Every touching pair
 * is joined by a bond: an engine link of kind PE_LINK_SPRING, stiff (120 Hz)
 * and critically damped. Touching circles also meet through ordinary contacts,
 * which carry compression, so a bond mostly carries tension, like mortar.
 *
 * Breaking. The engine's links have a breakForce of their own, but it is fixed
 * when the link is made, and the demo's strength slider must act on existing
 * bonds. So bonds are made unbreakable in the engine and broken here, after
 * each pe_step, with the engine's own rule: a link's `peak` is the largest
 * impulse it applied in one substep, so peak / h is its force, and it breaks
 * when that passes its breaking force (the same test as break_links() in
 * engines/circles/src/solver.c, peak > breakForce * h).
 */
#ifndef DX_BONDS_H
#define DX_BONDS_H

#include <stdint.h>

#include "pe.h"

#define DX_RADIUS       0.1f   /* m: every bonded circle                         */
#define DX_ROW          (DX_RADIUS * 1.7320508f) /* row spacing: 2 r sin 60 deg   */
#define DX_BOND_HERTZ   120.0f /* spring frequency of a bond                      */
#define DX_BOND_DAMPING 1.0f   /* damping ratio: critical, so struck walls do not ring */
#define DX_BOND_REACH   0.01f  /* m: circles closer than r_a + r_b + this are bonded */
#define DX_SUBSTEPS     8      /* engine substeps per 1/60 s step (default 4)     */

/* The engine holds PE_MAX_LINKS links; leave a few for the wrecking ball's rope
 * and the tests' anchors. */
#define DX_MAX_BONDS  (PE_MAX_LINKS - 32)
#define DX_MAX_PIECES 2048     /* bonded circles in one scene                     */

typedef struct DxBonds {
    int     count;                 /* bonds made since the reset                  */
    int     alive;                 /* still whole                                 */
    int     broken;                /* broken by load since the reset              */
    PeId    link[DX_MAX_BONDS];    /* engine link                                 */
    PeId    a[DX_MAX_BONDS], b[DX_MAX_BONDS]; /* the two circles                  */
    float   breakForce[DX_MAX_BONDS]; /* N; 0 = unbreakable                       */
    float   load[DX_MAX_BONDS];    /* N: force in the last step it was solved     */
    uint8_t live[DX_MAX_BONDS];
} DxBonds;

/* Chooses the circle at lattice cell (i, j): returns its material, or -1 for
 * no circle there. Odd rows have one cell fewer, offset by one radius. */
typedef int (*DxCellFn)(int i, int j, void *ctx);

void dx_bonds_reset(DxBonds *b);

/* Spawns a triangular block. Cell (i, j) has its centre at
 *     x = x0 + 2 r i + (j odd ? r : 0),   y = y0 + j * r * sqrt(3),
 * with `cols` cells in even rows and cols - 1 in odd rows, so neighbours touch
 * exactly. With `cell` NULL every cell gets `material`. Writes the handles to
 * out (up to max) and returns how many circles were made. */
int dx_lattice(PeWorld *w, float x0, float y0, int cols, int rows, float r, int material, DxCellFn cell,
               void *ctx, PeId *out, int max);

/* Bonds every pair of the n circles whose centres are within r_a + r_b +
 * DX_BOND_REACH. breakForce applies to all of them (0 = unbreakable). Returns
 * the number of bonds made; stops early if the engine or `b` is full. */
int dx_bond_all(PeWorld *w, DxBonds *b, const PeId *ids, int n, float breakForce);

/* Engine substep length h, as pe_step uses it. */
float dx_substep(const PeWorld *w);

/* After pe_step: reads each bond's force from the engine. A bond whose two
 * circles both sleep was not solved, so it keeps its last load. */
void dx_measure(const PeWorld *w, DxBonds *b);

/* Removes every bond whose load passed its breaking force. Returns how many. */
int dx_break(PeWorld *w, DxBonds *b);

/* Sets the breaking force of every breakable bond. */
void dx_set_strength(DxBonds *b, float breakForce);

/* ---- The strip test ----------------------------------------------------------------
 * A strip of bonded circles hung from its top row, with a heavy grip at the
 * bottom, built the same way for test.c's headline check and for the demo's
 * Strip test scene (see test.c for why this set-up gives a clean reference):
 *   - DX_STRIP_COLS x DX_STRIP_ROWS lattice; the bottom DX_STRIP_GRIP rows use
 *     the heavy material (the weight), the rest the light one;
 *   - bonds inside the grip never break (the grip is the clamp, not the
 *     specimen);
 *   - the horizontal bonds of even rows become rods of their length that never
 *     break, so the rows keep their length (they cross no row interface);
 *   - each top-row circle hangs from two fixed points by rods, in a V, so the
 *     strip cannot swing.
 * The caller sets up the world (size, substeps, gravity 0, sleeping off) and
 * raises gravity itself. */

#define DX_STRIP_COLS 6
#define DX_STRIP_ROWS 14
#define DX_STRIP_GRIP 3       /* bottom rows of dense circles: the weight being hung */
#define DX_STRIP_GRIP_DENSITY 40.0f /* the light rows have density 1         */
#define DX_STRIP_MAX  (DX_STRIP_COLS * DX_STRIP_ROWS)
#define DX_STRIP_TOP_MAX (2 * DX_STRIP_COLS) /* bonds across one row interface  */

typedef struct DxStrip {
    int     n;                         /* circles                                  */
    PeId    ids[DX_STRIP_MAX];
    uint8_t row[DX_STRIP_MAX];         /* lattice row of each, 0 at the bottom     */
    int     topCount;                  /* bonds across the interface under the top row */
    int     top[DX_STRIP_TOP_MAX];     /* their indexes in DxBonds                 */
    double  topDy[DX_STRIP_TOP_MAX];   /* |vertical extent| of each, as built, m   */
    double  topLen[DX_STRIP_TOP_MAX];  /* its length as built, m: |cos| = topDy / topLen */
    double  hung;                      /* kg: everything below the top row         */
    uint8_t reached[PE_MAX_BODIES];    /* by slot: last result of dx_strip_attached */
} DxStrip;

/* Builds the strip with cell (0, 0) at (x0, y0), breakable bonds at
 * breakForce, and the grip in material `heavy`. Resets `b` first. Returns the
 * number of circles (0 if the world is full). */
int dx_strip_build(PeWorld *w, DxBonds *b, DxStrip *s, float x0, float y0, int light, int heavy,
                   float breakForce);

/* Predicted breaking load: the sum over the bonds across the top interface of
 * breakForce * |cos(angle to the vertical)|, angles as built, breaking forces
 * as they are now (so it follows dx_set_strength). */
double dx_strip_reference(const DxBonds *b, const DxStrip *s);

/* Vertical force the top interface carries now: the sum over its live bonds
 * of load * |cos(angle to the vertical)|, angles from the current positions. */
double dx_strip_top_force(const PeWorld *w, const DxBonds *b, const DxStrip *s);

/* 1 if some circle of the grip can still be reached from the top row through
 * live bonds (contacts cannot pull, so bonds alone hold the strip). Fills
 * s->reached. */
int dx_strip_attached(const DxBonds *b, DxStrip *s);

/* Mass of the strip's circles below the top row whose s->reached is
 * `reached` (0 or 1), from the last dx_strip_attached. */
double dx_strip_mass(const PeWorld *w, const DxStrip *s, int reached);

/* Defined by demo.c: the demo's world and bonds, so test.c can use them. */
PeWorld *destruction_world(void);
DxBonds *destruction_bonds(void);
/* The autoplay keyframes of demo_info, as `count` groups of t, x, y, buttons,
 * and the loop length in seconds, so test.c can play them. */
const float *destruction_autoplay(int *count, float *loop_s);

#endif /* DX_BONDS_H */
