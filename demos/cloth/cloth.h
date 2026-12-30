/* cloth.h: a small XPBD solver for a 2D sheet of threads, plus a few rigid
 * discs to throw at it. Used by demo.c (scenes, tools, drawing) and test.c
 * (the physics checks). See README.md for the equations.
 *
 * Units are metres, kilograms and seconds, with y pointing up. All state lives
 * in one Cloth struct that callers declare `static`; nothing allocates.
 *
 * Method (Macklin, Mueller and Chentanez 2016; Macklin et al. 2019, "Small
 * steps in physics simulation"): every step of dt is split into `substeps`
 * substeps of h. Each substep predicts positions from velocities and forces,
 * projects every link once (one Gauss-Seidel pass), resolves collisions and
 * derives the new velocities from the change in position. With small h one
 * pass per substep is enough: stiffness comes from the many substeps, not from
 * iterating.
 *
 * Links are distance constraints with a compliance alpha (metres per newton,
 * the inverse of a stiffness). A projection of constraint C changes its
 * Lagrange multiplier by
 *
 *     dlambda = -C / (w_a + w_b + alpha / h^2)
 *
 * where w are inverse masses, and the force the link carries in that substep
 * is lambda / h^2. Threads only resist stretching (C > 0), as real threads do;
 * shear and bend links push and pull.
 */
#ifndef CLOTH_H
#define CLOTH_H

#include <stdint.h>

#define CLOTH_MAX_NODES 1024
#define CLOTH_MAX_LINKS 6144
#define CLOTH_MAX_TRIS  2048
#define CLOTH_MAX_DISCS 24

/* ---- Material, shared by the demo and its tests ------------------------- */

#define CLOTH_SPACING   0.25f  /* m between neighbouring nodes at rest          */
#define CLOTH_NODE_MASS 0.015f /* kg: 0.24 kg/m^2 over one 0.25 m x 0.25 m cell  */

/* Compliances in m/N. A thread is 50 kN/m: a 10 N load stretches a 0.25 m
 * thread by 0.2 mm (0.08%), so threads look inextensible. Shear links (20
 * N/m) and bend links (100 N/m) only keep the weave from folding up in its own
 * plane. They are soft on purpose: real fabric shears easily, and a stiff
 * shear link would turn a flag hanging from its pole into a cantilevered
 * plate whose top threads carry its whole bending moment and tear at once. */
#define CLOTH_THREAD_COMPLIANCE 2e-5f
#define CLOTH_SHEAR_COMPLIANCE  5e-2f
#define CLOTH_BEND_COMPLIANCE   1e-2f

#define CLOTH_SUBSTEPS    16      /* per step; 1/60 s steps give h = 1/960 s   */
#define CLOTH_NODE_RADIUS 0.05f   /* m: collision radius of a node             */
#define CLOTH_MAX_SPEED   40.0f   /* m/s: cap for nodes and discs              */
#define CLOTH_DRAG        0.8f    /* 1/s: air drag, relative to the wind       */
#define CLOTH_DISC_DENSITY 1.0f   /* kg/m^2 of disc area                       */

enum { CLOTH_THREAD = 0, CLOTH_SHEAR = 1, CLOTH_BEND = 2 };

typedef struct ClothLink {
    uint16_t a, b;       /* node indices                                         */
    uint8_t  kind;       /* CLOTH_THREAD ...                                     */
    uint8_t  alive;
    /* Dependencies: link indices, -1 for none. The link survives while at
     * least one of its two paths (dep[0], dep[1]) and (dep[2], dep[3]) is
     * whole. A shear link across a cell lives while either pair of threads
     * around the cell does; a bend link lives while both threads it spans do.
     * A link with no dependencies is never removed this way. */
    int16_t  dep[4];
    float    rest;       /* m                                                    */
    float    compliance; /* m/N                                                  */
    float    breakForce; /* N; 0 = never breaks by force                         */
    double   lambdaSum;  /* sum of lambda over the substeps of this step         */
    float    force;      /* N: mean force over the last step, tension positive   */
} ClothLink;

/* A filled triangle: shown while all three of its links are alive. */
typedef struct ClothTri {
    uint16_t node[3];
    uint16_t link[3];
} ClothTri;

typedef struct ClothDisc {
    double x, y, vx, vy; /* double, like the nodes: see the note on Nodes below  */
    double px, py;       /* position at the start of the substep                */
    double lastX, lastY; /* position at the start of the step, for blending     */
    float r, invMass;
    float tint;          /* MATERIAL palette value                              */
    int   alive;
    uint32_t born;       /* spawn order: the oldest is replaced when all are used */
} ClothDisc;

typedef struct Cloth {
    /* Settings: change freely between steps. */
    float gravity;       /* m/s^2, pulling down                                  */
    float wind;          /* m/s along +x; gusts are added on top                 */
    float drag;          /* 1/s                                                  */
    int   substeps;
    float width, height; /* the box nodes and discs stay inside: (0,0)-(w,h)     */

    /* Read-only for users. */
    double time;         /* simulated seconds                                    */
    int    nodeCount, linkCount, triCount;
    int    threadsAlive; /* threads still whole                                  */
    int    threadsBroken;/* threads broken by force or cut since the reset       */
    float  peakRatio;    /* largest force / breakForce over the threads whole at the
                            end of the last step's substeps, taken before breaking:
                            above 1 when a thread broke in that step               */

    /* Nodes. Positions and velocities are doubles. A substep of 1/960 s moves
     * a node resting under gravity by g h^2 = 11 micrometres, and the force a
     * link reports, lambda / h^2, comes from corrections of that size. In
     * floats a position near 10 m is stored to 1 micrometre (2 near 30 m), so
     * the reported forces would be off by several per cent and threads would
     * break early. Doubles make that rounding negligible. */
    double  x[CLOTH_MAX_NODES], y[CLOTH_MAX_NODES];
    double  vx[CLOTH_MAX_NODES], vy[CLOTH_MAX_NODES];
    double  px[CLOTH_MAX_NODES], py[CLOTH_MAX_NODES];       /* start of substep */
    double  lastX[CLOTH_MAX_NODES], lastY[CLOTH_MAX_NODES]; /* start of step    */
    float   invMass[CLOTH_MAX_NODES];                       /* 0 while pinned   */
    float   fx[CLOTH_MAX_NODES], fy[CLOTH_MAX_NODES];       /* extra force, N   */
    float   windX[CLOTH_MAX_NODES], windY[CLOTH_MAX_NODES]; /* scratch          */
    uint8_t pinned[CLOTH_MAX_NODES];

    ClothLink link[CLOTH_MAX_LINKS];
    ClothTri  tri[CLOTH_MAX_TRIS];
    ClothDisc disc[CLOTH_MAX_DISCS];
    uint32_t  discBorn;  /* discs spawned since the reset                        */

    /* Grab: one node moved by hand. It is kinematic while held. */
    int   grab;          /* node index, or -1                                    */
    float grabGoalX, grabGoalY; /* where the hand is                            */
    double grabX, grabY; /* where the node is driven to this step                */
    float grabMaxSpeed;  /* m/s: the node follows the hand no faster than this   */
    float grabSavedInvMass;
} Cloth;

/* Empties the cloth and sets the defaults: gravity 9.81, no wind, CLOTH_DRAG,
 * CLOTH_SUBSTEPS, and a box of width x height. */
void cloth_reset(Cloth *c, float width, float height);

/* Returns the node index, or -1 if full. mass <= 0 pins the node. */
int  cloth_add_node(Cloth *c, float x, float y, float mass);
void cloth_pin(Cloth *c, int node);

/* rest <= 0 uses the current distance. Returns the link index, or -1. */
int  cloth_add_link(Cloth *c, int a, int b, int kind, float rest, float compliance, float breakForce);
void cloth_link_deps(Cloth *c, int link, int a0, int a1, int b0, int b1);
int  cloth_add_tri(Cloth *c, int n0, int n1, int n2, int l0, int l1, int l2);
int  cloth_tri_alive(const Cloth *c, int t);

/* A rectangular sheet of nx x ny nodes, row 0 at the top, laid out dx and dy
 * apart. Threads join horizontal and vertical neighbours with rest length
 * CLOTH_SPACING (so a sheet laid out closer than that starts slack). Shear
 * links cross every cell both ways and bend links join every second node
 * along each thread; both rest at their laid-out length, and a compliance of
 * 0 leaves them out. With `tris` (which needs shear links) two triangles fill
 * each cell. Node (i, j) gets index first + j * nx + i, where `first` is
 * returned (-1 if the sheet does not fit). No node is pinned. */
typedef struct ClothSheet {
    int   nx, ny;
    float x0, yTop;      /* position of node (0, 0)                              */
    float dx, dy;        /* layout spacing                                       */
    float breakForce;    /* N, for every thread; 0 = unbreakable                 */
    float shearCompliance; /* m/N; 0 = no shear links                            */
    float bendCompliance;  /* m/N; 0 = no bend links                             */
    int   tris;          /* 1: fill the cells with triangles                     */
} ClothSheet;
int  cloth_build_sheet(Cloth *c, const ClothSheet *s);

/* Discs: returns the slot. When all are used, the oldest is replaced. */
int  cloth_add_disc(Cloth *c, float x, float y, float vx, float vy, float r);

/* One step of dt seconds, in c->substeps substeps. */
void cloth_step(Cloth *c, float dt);

/* Breaks every link that crosses the segment (x0,y0)-(x1,y1). Returns the
 * number of threads cut. */
int  cloth_cut(Cloth *c, float x0, float y0, float x1, float y1);

/* Nearest node within maxDist of (x, y), or -1. */
int  cloth_nearest_node(const Cloth *c, float x, float y, float maxDist);

/* Grab a node: it follows cloth_grab_move's target until cloth_release. A
 * pinned node stays pinned where it is let go; any other is free again, with
 * the velocity the hand gave it. */
void cloth_grab(Cloth *c, int node);
void cloth_grab_move(Cloth *c, float x, float y);
void cloth_release(Cloth *c);

/* The catenary parameter a for a chain of length S hung between two pins at
 * the same height, D apart (S > D): the root of 2 a sinh(D / 2a) = S, by
 * bisection. The curve is y = y_pin - a (cosh(D / 2a) - cosh((x - x_mid) / a)).
 * Mathematics only, shared by the Chain scene's chart and test.c. */
double cloth_catenary_a(double D, double S);

/* Defined by demo.c: the cloth the demo runs, so test.c can inspect it. */
Cloth *cloth_demo(void);

#endif /* CLOTH_H */
