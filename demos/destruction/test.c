/* test.c: physics checks for the destruction demo (SPEC 10.5, small version).
 *
 *   1. The Towers scene, run through shared/demo.h, stands for 60 s: no bond
 *      breaks (exact), and its highest circle stays where it settled.
 *   2. Headline: a bonded strip hung from its top row, with a heavy grip at
 *      its bottom, comes apart when the weight below a row of bonds reaches
 *      the sum of their breaking forces, each times the cosine of its angle to
 *      the pull (10%). The weight is raised by slowly raising gravity, which
 *      the engine applies in every substep, so the load grows smoothly.
 *   3. Momentum is conserved through a collision with gravity off (0.1%).
 *
 * Why the strip is the headline: it is the only check that tests breaking
 * itself, the thing this demo is about; the tower check is pass or fail, and
 * momentum conservation is the engine's general property, already shown by
 * the Circles demo.
 *
 * Why this strip gives a clean reference. Rows are horizontal and the pull is
 * vertical, so every bond across a row interface is a diagonal at 30 degrees
 * to the pull (horizontal bonds do not cross it). Even rows hold `cols`
 * circles and odd rows one fewer, so the strip is mirror symmetric. Under a
 * vertical pull, a uniform stretch with every diagonal at the same tension is
 * an exact equilibrium if the even rows keep their length: both diagonals of
 * an even row's end circle pull it inwards, and something along the row must
 * push back without giving. Contacts give (they leave 1 mm of overlap alone)
 * and so do the horizontal bonds, which are springs; left to them, the even
 * rows narrow at their ends, the outermost diagonals go slack by part of
 * their stretch and their neighbours take more. So the even rows' horizontal
 * bonds are rods here (rigid, unbreakable; they cross no interface). Then all
 * bonds of an interface reach their breaking force together, and the
 * interface below the anchored top row, which carries the most weight, opens
 * at weight = sum(F_break cos 30 deg). See README.md for the first run, made
 * without the rods.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bonds.h"
#include "demo.h"
#include "pe.h"
#include "results.h"

#define SCENE_TOWERS  1     /* demo.c's scene list: Wall, Towers, Bridge       */
#define DEMO_STRENGTH 50.0f /* demo.c's default bond strength, N              */
#define BRICK_RADIUS_MAX 0.15f /* bricks are DX_RADIUS; the ball is 0.3 m or more */

static PeId ids[512];
static uint8_t reached[PE_MAX_BODIES];

static int slot_of(PeId id) { return (int)(id & 0xFFFFu); }

/* Height of the highest brick (any body smaller than the ball). */
static float highest_brick(const PeWorld *w)
{
    float top = -INFINITY;
    for (int s = 0; s < w->slotCount; s++)
        if (pe_id_at(w, s) && w->body[s].radius < BRICK_RADIUS_MAX) top = fmaxf(top, w->body[s].y);
    return top;
}

static void check_tower(void)
{
    if (!demo_init(1, SCENE_TOWERS)) {
        results_check("Bonded towers standing for 60 s: bonds lost", NAN, 0.0, NAN, 0.0, "bonds", 0, 0);
        return;
    }
    const PeWorld *w = destruction_world();
    const DxBonds *b = destruction_bonds();
    const int made = b->count;

    /* The first second lets the stack settle onto its bonds and contacts
     * (a few millimetres); "stays up" is measured from there. */
    for (int s = 0; s < 60; s++) demo_advance(PE_DT, 0.0f);
    const float settled = highest_brick(w);
    for (int s = 60; s < 3600; s++) demo_advance(PE_DT, 0.0f);
    const float drop = settled - highest_brick(w);

    const int lost = made - b->alive;
    results_check("Bonded towers standing for 60 s: bonds lost", lost, 0.0, lost, 0.0, "bonds",
                  made > 0 && lost == 0, 0);
    results_check("Bonded towers standing for 60 s: fall of the highest circle", drop, 0.0, fabs(drop), 0.02,
                  "m", fabs(drop) <= 0.02, 0);
}

/* ---- The strip ------------------------------------------------------------------ */

#define STRIP_COLS 6
#define STRIP_ROWS 14
#define STRIP_GRIP 3 /* bottom rows of dense circles: the weight being hung */

typedef struct StripMats { int light, heavy; } StripMats;

static int strip_cell(int i, int j, void *ctx)
{
    (void)i;
    const StripMats *m = ctx;
    return j < STRIP_GRIP ? m->heavy : m->light;
}

static int row_of(float y, float y0)
{
    return (int)floorf((y - y0) / DX_ROW + 0.5f);
}

/* 1 if some circle of the grip can still be reached from the anchored top row
 * through whole bonds. Contacts cannot pull, so bonds alone hold the strip. */
static int grip_attached(const PeWorld *w, const DxBonds *b, int n, float y0)
{
    memset(reached, 0, sizeof reached);
    for (int k = 0; k < n; k++) {
        const PeBody *p = pe_get(w, ids[k]);
        if (p && row_of(p->y, y0) >= STRIP_ROWS - 1) reached[slot_of(ids[k])] = 1;
    }
    for (int changed = 1; changed;) {
        changed = 0;
        for (int k = 0; k < b->count; k++) {
            if (!b->live[k]) continue;
            int sa = slot_of(b->a[k]), sb = slot_of(b->b[k]);
            if (reached[sa] != reached[sb]) {
                reached[sa] = reached[sb] = 1;
                changed = 1;
            }
        }
    }
    for (int k = 0; k < n; k++)
        if (reached[slot_of(ids[k])] == 0) {
            const PeBody *p = pe_get(w, ids[k]);
            if (p && row_of(p->y, y0) < STRIP_GRIP) return 0;
        }
    return 1;
}

/* Turns bond k into a rod of its current length that never breaks. It stays in
 * the bond table, so grip_attached() still follows it. */
static void hold_length(PeWorld *w, DxBonds *b, int k)
{
    pe_remove_link(w, b->link[k]);
    PeLinkDef rod = {.a = b->a[k], .b = b->b[k], .length = 0.0f, .kind = PE_LINK_ROD, .breakForce = 0.0f};
    b->link[k] = pe_add_link(w, &rod);
    b->breakForce[k] = 0.0f;
}

static void check_strip(void)
{
    PeWorld *w = destruction_world();
    DxBonds *b = destruction_bonds();
    const float x0 = 9.5f, y0 = 4.0f;
    pe_init(w, 20.0f, 20.0f);
    w->substeps = DX_SUBSTEPS;
    w->gravityY = w->lastGravityY = 0.0f;
    w->sleeping = false;
    StripMats m;
    m.light = pe_add_material(w, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = 1.0f});
    m.heavy = pe_add_material(w, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = 40.0f});
    dx_bonds_reset(b);
    const int n = dx_lattice(w, x0, y0, STRIP_COLS, STRIP_ROWS, DX_RADIUS, 0, strip_cell, &m, ids, 512);
    dx_bond_all(w, b, ids, n, DEMO_STRENGTH);

    /* Bonds inside the grip never break: the grip is the clamp, not the
     * specimen. Even rows keep their length (see the top of this file). The
     * reference is the interface under the top row. */
    double reference = 0.0;
    for (int k = 0; k < b->count; k++) {
        const PeBody *A = pe_get(w, b->a[k]), *B = pe_get(w, b->b[k]);
        const int ra = row_of(A->y, y0), rb = row_of(B->y, y0);
        if (ra < STRIP_GRIP && rb < STRIP_GRIP) b->breakForce[k] = 0.0f;
        if (ra == rb && ra % 2 == 0) hold_length(w, b, k);
        const int lo = ra < rb ? ra : rb, hi = ra < rb ? rb : ra;
        if (lo == STRIP_ROWS - 2 && hi == STRIP_ROWS - 1) {
            const double dx = B->x - A->x, dy = B->y - A->y;
            reference += b->breakForce[k] * fabs(dy) / sqrt(dx * dx + dy * dy);
        }
    }

    /* Hang the top row from fixed points: two rods per circle, in a V, so it
     * cannot swing. These are ordinary engine links, not bonds. */
    double hung = 0.0;
    for (int k = 0; k < n; k++) {
        const PeBody *p = pe_get(w, ids[k]);
        if (row_of(p->y, y0) < STRIP_ROWS - 1) {
            hung += pe_mass(w, ids[k]);
            continue;
        }
        for (int side = -1; side <= 1; side += 2) {
            PeLinkDef rod = {.a = 0, .b = ids[k], .anchorX = p->x + 0.2f * (float)side, .anchorY = p->y + 0.3f,
                             .length = 0.0f, .kind = PE_LINK_ROD, .breakForce = 0.0f};
            pe_add_link(w, &rod);
        }
    }

    /* Raise gravity from 0, reaching the predicted breaking value after
     * about 12 s: slow next to the strip's own sway (about 2 Hz). */
    const double gPredicted = reference / hung, rate = gPredicted / 12.0;
    double measured = NAN;
    for (int s = 1; s <= 30 * 60; s++) {
        const float gNow = (float)(rate * s * PE_DT);
        w->gravityY = -gNow;
        pe_step(w);
        dx_measure(w, b);
        if (dx_break(w, b) == 0 || grip_attached(w, b, n, y0)) continue;
        /* The load that opened it: the weight of everything now cut off. */
        double below = 0.0;
        for (int k = 0; k < n; k++)
            if (!reached[slot_of(ids[k])]) below += pe_mass(w, ids[k]);
        measured = gNow * below;
        break;
    }
    const double err = fabs(measured - reference) / reference;
    results_check("Load that pulls a bonded strip apart vs sum of F_break cos(angle)", measured, reference, err,
                  0.10, "N", err <= 0.10, 1);
}

/* ---- Momentum ------------------------------------------------------------------- */

static void momentum(const PeWorld *w, double *px, double *py)
{
    *px = *py = 0.0;
    for (int s = 0; s < w->slotCount; s++) {
        PeId id = pe_id_at(w, s);
        if (!id) continue;
        double m = pe_mass(w, id);
        *px += m * w->body[s].vx;
        *py += m * w->body[s].vy;
    }
}

static void check_momentum(void)
{
    PeWorld *w = destruction_world();
    DxBonds *b = destruction_bonds();
    /* A big empty world: nothing reaches a wall within the second simulated. */
    pe_init(w, 48.0f, 48.0f);
    w->substeps = DX_SUBSTEPS;
    w->gravityY = w->lastGravityY = 0.0f;
    w->sleeping = false; /* a sleeper has no inverse mass and would soak up momentum */
    int brick = pe_add_material(w, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = 1.0f});
    int heavy = pe_add_material(w, (PeMaterial){.friction = 0.4f, .restitution = 0.1f, .density = 5.0f});
    dx_bonds_reset(b);
    int n = dx_lattice(w, 23.0f, 23.0f, 8, 8, DX_RADIUS, brick, NULL, NULL, ids, 512);
    dx_bond_all(w, b, ids, n, DEMO_STRENGTH);

    /* The demo's wrecking ball, 0.3 m from the block, a little above its
     * middle so the block spins as well as breaks. */
    PeBodyDef d = pe_body_def(22.9f - 0.3f - 0.6f, 23.75f, 0.6f);
    d.vx = 6.0f;
    d.material = (uint8_t)heavy;
    PeId ball = pe_spawn(w, &d);

    double p0x, p0y, p1x, p1y;
    momentum(w, &p0x, &p0y);
    for (int s = 0; s < 60; s++) {
        pe_step(w);
        dx_measure(w, b);
        dx_break(w, b);
    }
    momentum(w, &p1x, &p1y);
    const double p0 = hypot(p0x, p0y), change = hypot(p1x - p0x, p1y - p0y);
    const double err = change / p0;
    /* The check means nothing unless the ball really hit the block. */
    const PeBody *bb = pe_get(w, ball);
    const double given = bb ? 1.0 - pe_mass(w, ball) * bb->vx / p0x : 0.0;
    results_check("Momentum through a collision, gravity off (error = change / start)", hypot(p1x, p1y), p0, err,
                  0.001, "kg m/s", err <= 0.001 && given > 0.05, 0);
    if (!(given > 0.05)) printf("     (the ball passed on only %.1f%% of its momentum)\n", 100.0 * given);
}

int main(void)
{
    results_begin("destruction");
    check_tower();
    check_strip();
    check_momentum();
    return results_end();
}
