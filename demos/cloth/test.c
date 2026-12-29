/* test.c: physics checks for the cloth demo (SPEC 10.3), against references
 * that do not come from the solver itself.
 *
 *   1. A chain hung between two pins settles on the catenary of its length
 *      (headline). The catenary parameter is solved numerically.
 *   2. The tension at the top of a chain hanging from one pin equals the
 *      weight below it.
 *   3. A thread breaks when the load on it reaches its breaking force.
 *   4. The demo's curtain, hanging under its own weight, stretches its longest
 *      thread by less than 5%.
 *
 * Checks 1 to 3 use the same solver and material as the demo (cloth.c,
 * cloth.h) in a separate Cloth; check 4 runs the demo itself through
 * shared/demo.h. Drag only damps motion, so the tests raise it to settle
 * faster: it changes no static shape or force.
 */
#include <math.h>
#include <stdio.h>

#include "cloth.h"
#include "demo.h"
#include "results.h"

#define DT          (1.0f / 60.0f)
#define TEST_DRAG   3.0f  /* 1/s */
#define TEST_BOX    40.0f /* m: a box large enough that no wall is ever touched */

static Cloth chain;

/* The catenary through two pins at the same height, D apart, for a chain of
 * length S > D: y = y_pin - a (cosh(D / 2a) - cosh((x - x_mid) / a)), where a
 * solves 2 a sinh(D / 2a) = S. The left side falls from infinity to D as a
 * grows, so bisection on a always finds the root. */
static double catenary_a(double D, double S)
{
    double lo = D / 400.0, hi = 1e6;
    for (int i = 0; i < 300; i++) {
        double mid = 0.5 * (lo + hi);
        if (2.0 * mid * sinh(D / (2.0 * mid)) > S) lo = mid; /* too long: a must grow */
        else hi = mid;
    }
    return 0.5 * (lo + hi);
}

/* A vertical chain of n links hanging from a pin at (x, top): node 0 is the
 * pin, node k hangs k rest lengths below it. */
static void hang_chain(int n, float x, float top, float breakForce)
{
    cloth_reset(&chain, TEST_BOX, TEST_BOX);
    chain.drag = TEST_DRAG;
    for (int k = 0; k <= n; k++)
        cloth_add_node(&chain, x, top - (float)k * CLOTH_SPACING, k == 0 ? 0.0f : CLOTH_NODE_MASS);
    for (int k = 0; k < n; k++)
        cloth_add_link(&chain, k, k + 1, CLOTH_THREAD, CLOTH_SPACING, CLOTH_THREAD_COMPLIANCE, breakForce);
}

static void check_catenary(void)
{
    const int n = 30;                    /* links                                  */
    const double S = n * CLOTH_SPACING;  /* 7.5 m of chain                         */
    const float xa = 17.0f, xb = 23.0f, yp = 30.0f;
    const double D = xb - xa, xm = 0.5 * (xa + xb);

    /* Start on the straight line between the pins: 0.2 m apart, so every
     * thread is slack and the chain falls into shape on its own. */
    cloth_reset(&chain, TEST_BOX, TEST_BOX);
    chain.drag = TEST_DRAG;
    for (int k = 0; k <= n; k++) {
        float x = xa + (xb - xa) * (float)k / (float)n;
        cloth_add_node(&chain, x, yp, (k == 0 || k == n) ? 0.0f : CLOTH_NODE_MASS);
    }
    for (int k = 0; k < n; k++)
        cloth_add_link(&chain, k, k + 1, CLOTH_THREAD, CLOTH_SPACING, CLOTH_THREAD_COMPLIANCE, 0.0f);
    for (int s = 0; s < 40 * 60; s++) cloth_step(&chain, DT);

    const double a = catenary_a(D, S);
    double gap = 0.0, lowest = yp;
    for (int k = 1; k < n; k++) {
        double y = yp - a * (cosh(D / (2.0 * a)) - cosh((chain.x[k] - xm) / a));
        gap = fmax(gap, fabs(chain.y[k] - y));
        lowest = fmin(lowest, chain.y[k]);
    }
    const double sag = yp - lowest, sagRef = a * (cosh(D / (2.0 * a)) - 1.0);
    const double err = gap / D;
    results_check("Hanging chain vs catenary: sag (error = largest gap / span)", sag, sagRef, err, 0.01,
                  "m", err <= 0.01, 1);
}

static void check_top_tension(void)
{
    const int n = 20;
    hang_chain(n, 20.0f, 30.0f, 0.0f);
    for (int s = 0; s < 15 * 60; s++) cloth_step(&chain, DT);
    const double weight = n * (double)CLOTH_NODE_MASS * chain.gravity;
    const double tension = chain.link[0].force;
    const double err = fabs(tension - weight) / weight;
    results_check("Tension at the top of a hanging chain vs weight below it", tension, weight, err, 0.05,
                  "N", err <= 0.05, 0);
}

static void check_breaking_load(void)
{
    const int n = 10;
    const float breakForce = 5.0f; /* N, every link                            */
    const float rate = 0.25f;      /* N/s: slow, so the chain stays in balance */
    hang_chain(n, 20.0f, 30.0f, breakForce);

    /* Pull the bottom node down harder and harder. The top link carries the
     * pull plus the weight of every node, so it is the one that goes. */
    const double weight = n * (double)CLOTH_NODE_MASS * chain.gravity;
    double load = NAN;
    int top = 0;
    for (int s = 0; s < 60 * 60; s++) {
        const float pull = rate * (float)s * DT;
        chain.fy[n] = -pull;
        cloth_step(&chain, DT);
        if (chain.threadsBroken > 0) {
            load = pull + weight;
            top = !chain.link[0].alive;
            break;
        }
    }
    const double err = fabs(load - breakForce) / breakForce;
    results_check("Load that breaks a thread vs its breaking force", load, breakForce, err, 0.05, "N",
                  top && err <= 0.05, 0);
    if (!top) printf("     (the first thread to break was not the top one)\n");
}

static void check_sheet_stretch(void)
{
    const int nx = 40, ny = 25; /* the demo's sheet (SPEC 10.3)                */
    if (!demo_init(1, 0)) {     /* scene 0: the curtain, pinned along its top */
        results_check("Longest thread in a hanging sheet: stretch", NAN, 0.0, NAN, 0.05, "", 0, 0);
        return;
    }
    for (int s = 0; s < 10 * 60; s++) demo_advance(DT, 0.0f);

    const Cloth *c = cloth_demo();
    double worst = NAN;
    if (c->nodeCount == nx * ny && c->threadsBroken == 0) {
        /* A thread here is a whole column, from the rod to the hem. */
        const double rest = (ny - 1) * (double)CLOTH_SPACING;
        worst = 0.0;
        for (int i = 0; i < nx; i++) {
            double len = 0.0;
            for (int j = 0; j + 1 < ny; j++) {
                int a = j * nx + i, b = a + nx;
                len += hypot(c->x[b] - c->x[a], c->y[b] - c->y[a]);
            }
            worst = fmax(worst, len / rest - 1.0);
        }
    } else {
        printf("     (the curtain lost threads while hanging, or is not 40 x 25)\n");
    }
    results_check("Longest thread in a hanging sheet: stretch", worst, 0.0, worst, 0.05, "of rest length",
                  worst <= 0.05, 0);
}

int main(void)
{
    results_begin("cloth");
    check_catenary();
    check_top_tension();
    check_breaking_load();
    check_sheet_stretch();
    return results_end();
}
