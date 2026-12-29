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

/* Defined by demo.c: the demo's world and bonds, so test.c can use them. */
PeWorld *destruction_world(void);
DxBonds *destruction_bonds(void);

#endif /* DX_BONDS_H */
