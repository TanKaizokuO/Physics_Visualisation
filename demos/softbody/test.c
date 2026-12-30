/* test.c: physics checks for the soft-body demo.
 *
 *   1. Headline: a blob squeezed slowly between two plates keeps P A = nRT,
 *      with P measured from the forces of the skin and the plates (the 2D
 *      virial theorem, blob.h), not from the gas law. 2%.
 *   2. Momentum is conserved when two blobs collide, gravity off, far from the
 *      walls. 0.1%.
 *   3. A free blob, gravity off, settles at the area predicted from its gas and
 *      its spring tension, k (L - L0) = 2 nRT / (N L). Bound below.
 *   4. No circle leaves its ring: in the Pile, Bouncing blobs (with a drag and
 *      a throw) and Squeeze scenes, run through shared/demo.h, every ring stays
 *      a simple polygon, counter-clockwise, with no other circle inside. Exact.
 *
 * Why 2% for the squeeze. The measured pressure agrees with nRT / A only in
 * equilibrium, and the plate moves; and the gas force is applied once per
 * 1/480 s step while springs and contacts act continuously, which shifts the
 * sampled shape by about (w tau)^2 / 12 of the skin's stretch (w the
 * breathing frequency, tau the step), well under 0.1% here. Springs are read
 * from their impulse in the last substep, contacts from the whole step. The
 * first run measured the error printed by this test (see README.md); 2% is a
 * margin over that which still catches any real mistake in the gas force: a
 * missing factor 1/2 would be 100%, the wrong normal a change of sign, a force
 * per circle instead of per edge a factor of 2.
 *
 * Why 0.5% for the free blob. Its sampled edge falls short of the true
 * equilibrium by about F tau^2 / (12 m) (same splitting, F the gas force on a
 * circle, m its mass): 7e-5 m on a radius of 0.55 m, 0.03% of the area. The
 * engine's soft spring reaches exactly k (L - L0) at rest. The bound is ten
 * times the expected error and far below the 10% or more that any mistake in
 * the gas law, the spring constant or the time scaling would cause.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "blob.h"
#include "demo.h"
#include "pe.h"
#include "results.h"

#define SCENE_BOUNCE  0 /* demo.c's scene list */
#define SCENE_SQUEEZE 1
#define SCENE_PILE    2

static PeWorld *W;
static SbSoft *S;

/* A world like the demo's, empty, with sleeping off and no bursting. */
static void setup(float size, float gravity, float friction, float pressure, float stiffness, float damping)
{
    pe_init(W, size, size);
    W->sleeping = false;
    W->gravityY = W->lastGravityY = -SB_A_TO_ENGINE(gravity);
    W->materials[0].friction = friction;
    S->pressure = pressure;
    S->stiffness = stiffness;
    S->damping = damping;
    S->burst = 0;
    sb_reset(S, W, friction);
}

static float free_radius(int n, float R0, float pressure, float stiffness)
{
    float L0 = sb_rest_edge(R0, n);
    float L = sb_equilibrium_edge(n, L0, pressure * sb_rest_area(R0, n), stiffness);
    return L / (2.0f * sinf(3.14159265f / (float)n));
}

/* ---- 1. Quasi-static squeeze ---------------------------------------------------- */

static void check_squeeze(void)
{
    const float R0 = 0.8f, pressure = 50.0f, stiffness = 3000.0f;
    setup(12.0f, 0.0f, 0.0f, pressure, stiffness, 1.5f); /* frictionless: contacts push only */
    const int n = sb_ring_size(R0);
    const float R = free_radius(n, R0, pressure, stiffness);
    const int b = sb_add_blob(S, W, 6.0f, R + SB_RADIUS + 0.005f, R0, n, 0.0f, 0.0f, 0.0f);
    /* The floor is one plate; the other comes down from just above the blob. */
    float top = 2.0f * (R + SB_RADIUS) + 0.02f;
    const float start = top, bottom = 0.36f * start;
    const int plate = pe_add_segment(W, 3.0f, top, 9.0f, top, 0);
    for (int s = 0; s < 480; s++) sb_step(S, W);
    const float A0 = S->blob[b].area;

    /* 4 cm/s; every 10 cm, P A averaged over the next 0.1 s (48 steps). */
    const float speed = 0.04f, every = 0.1f;
    double worst = 0.0, worstMeasured = NAN, nRT = S->blob[b].nRT, lastArea = A0;
    int checkpoints = 0;
    float next = start - every;
    while (top > bottom) {
        top -= speed * SB_DT;
        W->segment[plate].ay = W->segment[plate].by = top;
        pe_wake_all(W);
        sb_step(S, W);
        if (top > next) continue;
        next -= every;
        double sum = 0.0;
        for (int s = 0; s < 48; s++) {
            top -= speed * SB_DT;
            W->segment[plate].ay = W->segment[plate].by = top;
            pe_wake_all(W);
            sb_step(S, W);
            sum += (double)S->blob[b].gauge * S->blob[b].area;
        }
        const double pa = sum / 48.0, err = fabs(pa - nRT) / nRT;
        printf("     plate %.3f m  area %.4f m^2 (%.1f%% of free)  measured P %.3f N/m  P A %.4f J  nRT %.4f J  "
               "error %.3f%%\n",
               top, S->blob[b].area, 100.0 * S->blob[b].area / A0, S->blob[b].gauge, pa, nRT, 100.0 * err);
        if (err > worst || checkpoints == 0) {
            worst = err;
            worstMeasured = pa;
        }
        lastArea = S->blob[b].area;
        checkpoints++;
    }
    /* Meaningless unless the squeeze really changed the area. */
    const int squeezed = lastArea < 0.75 * A0 && checkpoints >= 8;
    if (!squeezed) printf("     (area went only from %.4f to %.4f m^2)\n", A0, lastArea);
    results_check("Slow squeeze: measured P A against nRT, worst of the checkpoints", worstMeasured, nRT, worst,
                  0.02, "J", squeezed && worst <= 0.02, 1);
}

/* ---- 2. Momentum ----------------------------------------------------------------- */

static void check_momentum(void)
{
    /* A big empty world: nothing reaches a wall within the 2 s simulated. */
    setup(48.0f, 0.0f, 0.5f, 70.0f, 1500.0f, 1.5f);
    const int a = sb_add_blob(S, W, 21.6f, 24.0f, 0.5f, 0, 2.0f, 0.3f, 0.0f);
    sb_add_blob(S, W, 25.0f, 24.25f, 0.6f, 0, -1.0f, 0.0f, 0.0f);
    double p0x, p0y, p1x, p1y, a0x = 0.0;
    sb_momentum(S, W, &p0x, &p0y);
    for (int i = 0; i < S->blob[a].count; i++) a0x += pe_mass(W, S->node[S->blob[a].first + i]) *
                                                     pe_get(W, S->node[S->blob[a].first + i])->vx;
    for (int s = 0; s < 960; s++) sb_step(S, W);
    sb_momentum(S, W, &p1x, &p1y);
    double a1x = 0.0;
    for (int i = 0; i < S->blob[a].count; i++) a1x += pe_mass(W, S->node[S->blob[a].first + i]) *
                                                     pe_get(W, S->node[S->blob[a].first + i])->vx;
    const double p0 = hypot(p0x, p0y), err = hypot(p1x - p0x, p1y - p0y) / p0;
    /* The check means nothing unless the blobs really hit each other. */
    const double given = (a0x - a1x) / p0;
    results_check("Momentum through a collision of two blobs, gravity off (error = change / start)",
                  SB_V_FROM_ENGINE(hypot(p1x, p1y)), SB_V_FROM_ENGINE(p0), err, 0.001, "kg m/s",
                  err <= 0.001 && given > 0.05, 0);
    if (!(given > 0.05)) printf("     (the first blob passed on only %.1f%% of the momentum)\n", 100.0 * given);
}

/* ---- 3. Free blob at rest -------------------------------------------------------- */

static void check_rest(const char *name, float pressure, float stiffness)
{
    const float R0 = 0.5f;
    /* Spawned with no gas, at its rest size; the gas then inflates it. */
    setup(12.0f, 0.0f, 0.5f, 0.0f, stiffness, 1.5f);
    const int b = sb_add_blob(S, W, 6.0f, 6.0f, R0, 0, 0.0f, 0.0f, 0.0f);
    const float start = S->blob[b].area;
    S->pressure = pressure;
    for (int s = 0; s < 480 * 6; s++) sb_step(S, W);
    const SbBlob *B = &S->blob[b];
    const double predicted = sb_equilibrium_area(B->count, B->L0, B->nRT, stiffness);
    const double err = fabs(B->area - predicted) / predicted;
    char label[96];
    snprintf(label, sizeof label, "Free blob at rest: area vs predicted equilibrium, %s", name);
    results_check(label, B->area, predicted, err, 0.005, "m^2", err <= 0.005 && B->area > 1.05f * start, 0);
}

/* ---- 4. Topology ----------------------------------------------------------------- */

static long violations, frames, pops;

static void watch(int scene, int seconds, int drag)
{
    demo_init(1, scene);
    const SbSoft *s = softbody_soft();
    for (int f = 0; f < 60 * seconds; f++) {
        if (drag) {
            /* The demo's first autoplay grab: press on the resting blob, pull it
             * up and to the right, let go at speed. */
            const double t = f / 60.0;
            if (t >= 1.3 && t < 2.55) {
                double u = (t - 1.3) / 1.25;
                demo_pointer(0, (float)(5.6 + 1.8 * u), (float)(0.7 + 3.9 * u), DEMO_BUTTON_PRIMARY);
            } else if (t >= 2.55 && t < 2.6) {
                demo_pointer(0, 7.4f, 4.6f, DEMO_BUTTON_NONE);
            }
        }
        demo_advance(1.0f / 60.0f, 0.0f);
        SbTopology t = sb_topology(s, softbody_world());
        violations += t.crossings + t.inverted + t.intruders;
        frames++;
    }
    for (int k = 0; k < s->blobCount; k++) pops += s->blob[k].popped;
}

static void check_topology(void)
{
    watch(SCENE_PILE, 20, 0);
    watch(SCENE_BOUNCE, 10, 1);
    watch(SCENE_SQUEEZE, 15, 0);
    printf("     %ld frames checked, %ld blobs popped\n", frames, pops);
    results_check("No circle leaves its ring: crossings, inversions, intruders in 45 s of three scenes",
                  (double)violations, 0.0, (double)violations, 0.0, "", violations == 0 && pops == 0, 0);
}

int main(void)
{
    W = softbody_world();
    S = softbody_soft();
    results_begin("softbody");
    check_squeeze();
    check_momentum();
    check_rest("p 70 N/m, k 1500 N/m", 70.0f, 1500.0f);
    check_rest("p 250 N/m, k 600 N/m", 250.0f, 600.0f);
    check_topology();
    return results_end();
}
