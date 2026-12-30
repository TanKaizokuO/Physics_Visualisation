/* blob.h: pressure soft bodies on the circle engine (engines/circles), through
 * its public API only (pe.h).
 *
 * A blob is a closed ring of N circles, each joined to the next by an engine
 * spring link (PE_LINK_SPRING) of rest length L0. The ring holds a 2D ideal
 * gas: its pressure is P = nRT / A, where A is the area of the polygon through
 * the circle centres (shoelace formula). Each edge of length L feels the
 * force P L n (n its outward normal), shared equally by its two circles. That
 * force is the exact gradient of the gas energy -nRT ln A, so it moves no
 * centre of mass and turns no blob: momentum and angular momentum are kept.
 *
 * The engine has no per-body force, so the gas force is given as an impulse
 * through pe_apply_impulse() before every pe_step(). An impulse once per 1/60 s
 * would be far too coarse for a stiff skin, so the engine is run in slow
 * motion: every engine step (PE_DT = 1/60 s of engine time) stands for
 * SB_DT = PE_DT / SB_SLOW of real time, and gravity, velocities and spring
 * frequencies are scaled to match (helpers below). The motion is real time;
 * the gas force is applied 480 times a second. README.md gives the error this
 * splitting leaves (about 0.1% of the skin's stretch).
 *
 * Damping. The springs have a fixed damping ratio. On top of that, each
 * blob's motion relative to its rigid motion (translation plus the rotation
 * that carries its angular momentum) decays at the rate `damping` (1/s), again
 * through impulses; this too keeps momentum and angular momentum.
 *
 * Measured pressure. Besides P = nRT / A (the gas law the model applies),
 * sb_measure() reads the pressure back from every other force on the ring,
 * through the 2D virial theorem: for a closed ring the gas forces satisfy
 * sum q_i . F_gas,i = 2 P A exactly (q from the centre of mass), so in
 * equilibrium, averaged over time,
 *     2 P A = -sum q_i . F_other,i - sum m u_i^2,
 * F_other being the springs' elastic force k (L - L0), the contact impulses the
 * engine applied in the step, and the tool and damping impulses; u the
 * velocities relative to the centre of mass. Gravity drops out, because all
 * circles of a blob have the same mass (a spring's damping force drops out on
 * average, see sb_measure). Friction is read from the last substep only, so
 * the reading is exact for frictionless contacts. This is the "measured"
 * pressure on the page's chart and in the tests: it agrees with nRT / A only
 * if the gas force is right and the blob is in equilibrium.
 */
#ifndef SB_BLOB_H
#define SB_BLOB_H

#include <stdint.h>

#include "pe.h"

/* ---- Time scaling --------------------------------------------------------- */

#define SB_SLOW 8                        /* engine steps per real 1/60 s           */
#define SB_DT   (PE_DT / (float)SB_SLOW) /* real seconds per engine step           */
/* Engine impulse that gives a real force of 1 N over one step: the impulse is
 * F * SB_DT in real units, and real impulses are SB_SLOW times engine ones. */
#define SB_KICK (PE_DT / (float)(SB_SLOW * SB_SLOW))
/* Real velocity <-> engine velocity; real acceleration -> engine acceleration. */
#define SB_V_TO_ENGINE(v)   ((v) / (float)SB_SLOW)
#define SB_V_FROM_ENGINE(v) ((v) * (float)SB_SLOW)
#define SB_A_TO_ENGINE(a)   ((a) / (float)(SB_SLOW * SB_SLOW))

/* ---- Fixed choices -------------------------------------------------------- */

#define SB_RADIUS       0.06f  /* m: every skin circle                                  */
#define SB_EDGE         0.15f  /* m: target rest length of an edge (rings pick N to fit) */
#define SB_DENSITY      4.0f   /* kg/m^2, engine material density: 45 g per circle      */
#define SB_LINK_DAMPING 0.5f   /* damping ratio of the skin springs                      */
#define SB_MIN_AREA     0.1f   /* the gas law uses at least this share of the rest area  */
#define SB_BURST        2.0f   /* an edge stretched to this many rest lengths tears      */
#define SB_MIN_NODES    8
#define SB_MAX_RING     64     /* circles in one blob                                    */
#define SB_MAX_BLOBS    24
#define SB_MAX_NODES    1024   /* circles in all blobs together                          */

typedef struct SbBlob {
    int   first, count;  /* its circles are node[first .. first + count - 1], counter-clockwise */
    float R0, L0, A0;    /* rest circumradius, rest edge length, rest area (regular N-gon) */
    float gas;           /* inflation from the tools, 1 when made                          */
    float nRT;           /* J (N m in 2D): pressure * A0 * gas, set every step              */
    float colour;        /* MATERIAL palette value                                         */
    int   popped;        /* torn: no gas, no area                                          */
    int   tear;          /* edge that tore, or -1                                          */
    /* Measured, after every step */
    float area;          /* m^2, shoelace area of the centres                              */
    float pressure;      /* N/m, nRT / max(area, SB_MIN_AREA * A0): what the gas applies    */
    float cx, cy;        /* centre of mass (all circles weigh the same)                    */
    float gauge;         /* N/m, pressure read from the other forces (virial), this step   */
    float meanEdge;      /* m                                                              */
    float maxStretch;    /* longest edge / L0                                              */
} SbBlob;

typedef struct SbSoft {
    /* Settings, real units: change freely between steps (stiffness via sb_set_stiffness). */
    float pressure;      /* N/m: nRT / A0 of a blob with gas = 1                           */
    float stiffness;     /* N/m: spring constant of every skin edge                        */
    float damping;       /* 1/s: decay rate of motion relative to the rigid motion          */
    int   burst;         /* 1: an edge stretched past SB_BURST * L0 tears                   */
    int   material;      /* engine material of the skin circles                            */

    int    blobCount, nodeCount;
    float  mass;         /* kg, one skin circle                                           */
    float  hertz;        /* engine frequency of the springs (engine time)                  */
    SbBlob blob[SB_MAX_BLOBS];
    PeId   node[SB_MAX_NODES];
    PeId   link[SB_MAX_NODES];  /* edge from node i to the next circle of its blob; 0 = torn */
    /* Forces of the last step, real newtons. tool[] is filled by the caller before
     * sb_step() and cleared by it; gas[] and extra[] (tools + damping) are what
     * the step applied. */
    float  toolX[SB_MAX_NODES], toolY[SB_MAX_NODES];
    float  gasX[SB_MAX_NODES], gasY[SB_MAX_NODES];
    float  extraX[SB_MAX_NODES], extraY[SB_MAX_NODES];
    int16_t blobOf[PE_MAX_BODIES]; /* body slot -> blob + 1; 0 for anything else          */
    int16_t nodeOf[PE_MAX_BODIES]; /* body slot -> node index; -1 for anything else        */
    int    stiffnessStale;          /* links get the new stiffness at the next step        */
} SbSoft;

/* Empties `s` for a freshly pe_init()ed world and adds the skin material
 * (restitution 0: a skin circle is pressed into walls by the gas every step and
 * must not bounce off them; blobs bounce through their gas). Keeps settings. */
void sb_reset(SbSoft *s, PeWorld *w, float friction);

/* Rest edge length and rest area of an N-gon of circumradius R0. */
float sb_rest_edge(float R0, int n);
float sb_rest_area(float R0, int n);

/* Circles a ring of rest radius R0 gets: edges as close to SB_EDGE as possible. */
int sb_ring_size(float R0);

/* Equilibrium of a free ring (no gravity, no contact): the regular N-gon whose
 * spring tension k (L - L0) balances the gas, k (L - L0) = 2 nRT / (N L). Returns
 * its edge length L; sb_equilibrium_area gives its area. */
float sb_equilibrium_edge(int n, float L0, float nRT, float k);
double sb_equilibrium_area(int n, float L0, float nRT, float k);

/* Makes a blob of n circles (0: sb_ring_size) centred at (cx, cy), with rest
 * radius R0, spawned already at its free equilibrium size for the current
 * pressure and stiffness, moving at (vx, vy) real m/s. Returns its index, or -1
 * if a limit is reached. */
int sb_add_blob(SbSoft *s, PeWorld *w, float cx, float cy, float R0, int n, float vx, float vy, float colour);

/* Gives every skin spring the stiffness s->stiffness (removes and re-adds the
 * links, in the same slots). sb_step() calls it when stiffnessStale is set. */
void sb_apply_stiffness(SbSoft *s, PeWorld *w);

/* One engine step: gas, damping and the caller's tool forces as impulses,
 * pe_step, then sb_measure. Tears overstretched edges if s->burst. */
void sb_step(SbSoft *s, PeWorld *w);

/* Areas, pressures, centres and edges of every blob (no gauge). */
void sb_update_shapes(SbSoft *s, const PeWorld *w);

/* After pe_step: sb_update_shapes plus each blob's measured pressure (gauge). */
void sb_measure(SbSoft *s, const PeWorld *w);

/* Tears blob b open at edge `edge` (-1: its most stretched edge) and lets its
 * gas out. Returns 1 if it was intact. */
int sb_pop(SbSoft *s, PeWorld *w, int b, int edge);

/* Total momentum of every skin circle, engine units (kg m/s of engine time). */
void sb_momentum(const SbSoft *s, const PeWorld *w, double *px, double *py);

/* Topology of every intact blob: counts rings that are not simple polygons
 * (two edges that are not neighbours cross), rings turned inside out (area <= 0),
 * and centres of other bodies inside a ring. 0 means every circle is where a
 * ring of circles should be. */
typedef struct SbTopology {
    int crossings, inverted, intruders;
} SbTopology;
SbTopology sb_topology(const SbSoft *s, const PeWorld *w);

/* Blob whose polygon contains (x, y), or -1. */
int sb_blob_at(const SbSoft *s, const PeWorld *w, float x, float y);

/* Defined by demo.c: the demo's world and blobs, so test.c can use them. */
PeWorld *softbody_world(void);
SbSoft *softbody_soft(void);

#endif /* SB_BLOB_H */
