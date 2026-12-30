/* rb.h: a small 2D rigid-body engine for convex polygons (boxes, and the
 * pieces cut from them), written for the boxes demo (SPEC 10.5, full version).
 *
 * Method, in one place:
 *   - Collision: separating axis test between two convex polygons, then the
 *     incident edge is clipped against the reference face's side planes, which
 *     gives a manifold of up to two points (the Box2D method). Contacts are
 *     speculative: they start before the shapes touch, so fast boxes cannot
 *     sink into each other.
 *   - Solver: sequential impulses with warm starting (impulses carried from
 *     one substep to the next by contact feature ids), Coulomb friction with
 *     a friction cone per point, restitution above 1 m/s.
 *   - Position correction: split impulses. Overlap beyond a 5 mm slop is
 *     removed through separate "pseudo" velocities that move positions only,
 *     so the correction never adds momentum or energy.
 *   - Each step of `dt` runs `substeps` substeps; each substep detects
 *     collisions afresh and solves with `iterations` passes.
 *   - Revolute joints (a pin), with an optional breaking force: a joint breaks
 *     when the impulse it applied in one substep, divided by the substep,
 *     passes it.
 *   - Sleeping by islands (bodies joined by touching contacts or joints): an
 *     island sleeps when all its bodies have been slow for 0.5 s.
 *   - Cutting: a body is split along a line into two convex bodies with the
 *     same total mass (exactly), centroid and momentum.
 *
 * Everything is double precision and static; nothing is allocated. Bodies are
 * slots in a fixed array; a body's index is its handle. Units: metres,
 * kilograms (masses are per metre of depth: densities are kg/m^2), seconds,
 * radians; y points up.
 */
#ifndef RB_H
#define RB_H

#include <stdint.h>

#define RB_MAX_BODIES   512
#define RB_MAX_VERTS    8     /* a piece with more vertices is never made     */
#define RB_MAX_ARBITERS 4096  /* touching (or nearly touching) pairs          */
#define RB_MAX_JOINTS   1024
#define RB_HASH_BITS    13    /* pair lookup table: 8192 slots                */

#define RB_LINEAR_SLOP    0.005 /* m: overlap left alone by position correction */
#define RB_BAUMGARTE      0.2   /* share of the overlap beyond the slop removed per substep */
#define RB_MAX_CORRECTION 0.05  /* m: largest position correction per substep  */
#define RB_SPECULATIVE    0.02  /* m: contacts start this far apart, plus the motion of a substep */
#define RB_RESTITUTION_THRESHOLD 1.0 /* m/s: slower impacts do not bounce       */
#define RB_IMPACT_SPEED   1.0   /* m/s: a pair meeting this fast counts in RbWorld.impacts */
#define RB_SLEEP_LINEAR   0.01  /* m/s                                          */
#define RB_SLEEP_ANGULAR  0.035 /* rad/s (2 degrees per second)                 */
#define RB_SLEEP_TIME     0.5   /* s                                            */
#define RB_MASS_BITS      40    /* masses are whole multiples of 2^-40 kg ...   */
#define RB_MASS_LIMIT     8192.0 /* ... below 2^13 kg in all, so sums are exact */

/* Smallest piece the cutter makes: area, and 2 * area / perimeter (about
 * half the thickness of a thin sliver). */
#define RB_CUT_MIN_AREA  0.004
#define RB_CUT_MIN_WIDTH 0.015

enum { RB_DYNAMIC = 0, RB_STATIC = 1 };

typedef struct RbBody {
    int    alive;
    int    type;        /* RB_DYNAMIC or RB_STATIC                           */
    int    asleep;
    int    n;           /* vertices                                          */
    int    color;       /* free for the user: the demo's palette index       */
    int    tag;         /* free for the user: scene roles                    */
    double x, y, a;     /* centroid and angle (not wrapped)                  */
    double vx, vy, w;   /* velocity of the centroid, angular velocity        */
    double px, py, pa;  /* pose at the start of the last step (blending)     */
    double fx, fy;      /* external force, applied every substep until changed */
    double m, im;       /* mass and its inverse (0 for static bodies)        */
    double I, iI;       /* moment of inertia about the centroid, inverse     */
    double area;
    double friction, restitution;
    double radius;      /* largest distance from the centroid to a vertex    */
    double sleep_time;
    /* local shape: vertices counter-clockwise around the centroid, and the
     * outward normal of edge i (from vertex i to vertex i + 1) */
    double lx[RB_MAX_VERTS], ly[RB_MAX_VERTS];
    double lnx[RB_MAX_VERTS], lny[RB_MAX_VERTS];
    /* derived, refreshed every substep */
    double c, s;        /* cos a, sin a                                      */
    double wx[RB_MAX_VERTS], wy[RB_MAX_VERTS];
    double wnx[RB_MAX_VERTS], wny[RB_MAX_VERTS];
    double minx, miny, maxx, maxy; /* bounds, widened by the speculative margin */
    double margin;      /* that margin: half the base distance plus this substep's motion */
    double ime, iie;    /* inverse mass and inertia in the solver (0 if not moving) */
    double pvx, pvy, pw; /* pseudo velocities of the split-impulse correction */
} RbBody;

typedef struct RbContact {
    double   x, y;        /* world point, halfway between the two surfaces   */
    double   sep;         /* separation along the normal (< 0: overlap)      */
    double   rax, ray, rbx, rby;
    double   nmass, tmass;
    double   pn, pt;      /* accumulated normal and tangent impulses         */
    double   pb;          /* accumulated pseudo impulse                      */
    double   target;      /* least relative normal velocity allowed          */
    double   bias;        /* pseudo velocity wanted (overlap removal)        */
    uint32_t id;          /* feature id, for warm starting                   */
} RbContact;

typedef struct RbArbiter {
    uint32_t  key;        /* a << 16 | b, a < b                              */
    int       a, b;       /* body indices                                    */
    int       count;      /* points, 1 or 2                                  */
    int       active;     /* solved in this substep                          */
    double    nx, ny;     /* unit normal, from a to b                        */
    double    friction, restitution;
    RbContact c[2];
} RbArbiter;

typedef struct RbJoint {
    int    alive;
    int    a, b;          /* body indices; either may be static              */
    int    tag;
    double lax, lay;      /* anchor in a's frame, relative to its centroid   */
    double lbx, lby;      /* anchor in b's frame                             */
    double break_force;   /* N; 0 = unbreakable                              */
    double load;          /* force in the last substep, N                    */
    double px, py;        /* accumulated impulse                             */
    /* solver scratch */
    double rax, ray, rbx, rby;
    double m11, m12, m22; /* inverse of the 2x2 effective mass matrix        */
    double bx, by;        /* pseudo velocity wanted                          */
} RbJoint;

/* The mouse spring of the Drag tool: a soft constraint pulling one point of a
 * body towards a target (Box2D's mouse joint). */
typedef struct RbDrag {
    int    active, body;
    double lx, ly;        /* anchor in the body's frame                      */
    double tx, ty;        /* target                                          */
    double px, py;        /* accumulated impulse                             */
    double hertz, damping, max_force_per_kg;
    /* solver scratch */
    double rx, ry, m11, m12, m22, gamma_, cx, cy;
} RbDrag;

typedef struct RbHashSlot {
    uint32_t key;
    int32_t  index;
    uint32_t stamp;
} RbHashSlot;

typedef struct RbWorld {
    RbBody    body[RB_MAX_BODIES];
    int       body_count;   /* slots in use, alive or not                     */
    int       alive_count;
    RbArbiter arb[2][RB_MAX_ARBITERS];
    int       arb_count[2];
    int       cur;          /* arb[cur] is the current contact list           */
    int       arb_dropped;  /* pairs not stored because the list was full     */
    RbHashSlot hash[1 << RB_HASH_BITS];
    uint32_t  stamp;
    RbJoint   joint[RB_MAX_JOINTS];
    int       joint_count;  /* slots in use                                   */
    int       joints_alive;
    int       joints_broken;
    int       order[RB_MAX_BODIES]; /* alive bodies sorted by minx (sweep)    */
    int       order_count;
    int       order_dirty;
    int       parent[RB_MAX_BODIES]; /* islands (union-find)                  */
    double    island_min[RB_MAX_BODIES];
    RbDrag    drag;
    double    gx, gy;       /* gravity                                        */
    double    dt;           /* step                                           */
    int       substeps;
    int       iterations;
    int       sleeping;     /* 1: islands may sleep                           */
    int       warm;         /* 1: warm starting                               */
    double    sim_time;
    long      steps;
    double    deepest;      /* deepest overlap any new contact had; reset it at will */
    uint32_t  impacts;      /* running count, for the user only (the solver never reads
                               it): pairs whose surfaces met within a substep while closing
                               at RB_IMPACT_SPEED or faster, once per pair and substep   */
} RbWorld;

/* An empty world: gravity -9.81, dt 1/60 s, 4 substeps, 8 iterations,
 * sleeping and warm starting on. */
void rb_world_init(RbWorld *w);

/* Adds a convex polygon. `xy` holds n points (x, y, x, y ...) in the body's
 * frame, any winding; (x, y, angle) place that frame in the world. The body's
 * position becomes its centroid. Returns the body index, or -1 if the world is
 * full or the polygon is degenerate. Mass = density * area (dynamic only). */
int rb_add_polygon(RbWorld *w, int type, const double *xy, int n, double x, double y, double angle,
                   double density, double friction, double restitution);
int rb_add_box(RbWorld *w, int type, double x, double y, double half_w, double half_h, double angle,
               double density, double friction, double restitution);
/* A regular polygon of n sides (3..RB_MAX_VERTS) with the given circumradius. */
int rb_add_regular(RbWorld *w, int type, double x, double y, double radius, int n, double angle, double density,
                   double friction, double restitution);

/* Removes a body, its joints and its contacts; bodies that touched it wake. */
void rb_remove_body(RbWorld *w, int i);

/* A revolute joint between a and b at a world point (both bodies as they are
 * now). break_force 0: unbreakable. Returns the joint index or -1. */
int rb_add_joint(RbWorld *w, int a, int b, double x, double y, double break_force);

/* One step of w->dt. */
void rb_step(RbWorld *w);

void rb_wake(RbWorld *w, int i);
void rb_wake_all(RbWorld *w);

/* Refreshes a body's world vertices from its pose (rb_step does this; call it
 * after moving a body by hand). */
void rb_update_pose(RbBody *b);

int rb_point_inside(const RbBody *b, double x, double y);
/* The dynamic body under (x, y), or the nearest one whose surface is within
 * `reach`; -1 if none. */
int rb_pick(const RbWorld *w, double x, double y, double reach);

void rb_drag_begin(RbWorld *w, int body, double x, double y);
void rb_drag_move(RbWorld *w, double x, double y);
void rb_drag_end(RbWorld *w);

/* Splits body i along the line through (x0, y0) and (x1, y1). The piece on
 * the left of the direction keeps index i; returns the index of the other
 * piece, or -1 if the line misses, a piece would be too small or have more
 * than RB_MAX_VERTS vertices, or the world is full. Total mass is unchanged
 * exactly; centroid, momentum, angular momentum and kinetic energy are
 * unchanged up to rounding. Joints follow the side their anchor is on. */
int rb_cut(RbWorld *w, int i, double x0, double y0, double x1, double y1);

/* Cuts every dynamic body that the segment from (x0, y0) to (x1, y1) crosses
 * from side to side (both ends outside it), at most max_cuts of them.
 * Returns the number of cuts made. */
int rb_cut_segment(RbWorld *w, double x0, double y0, double x1, double y1, int max_cuts);

/* Pushes dynamic bodies within `radius` of (x, y) outwards, by `speed` at the
 * centre falling to 0 at the edge. */
void rb_explode(RbWorld *w, double x, double y, double radius, double speed);

/* Sums over dynamic bodies. */
double rb_total_mass(const RbWorld *w);
void   rb_momentum(const RbWorld *w, double *px, double *py);
double rb_angular_momentum(const RbWorld *w); /* about the origin */
double rb_kinetic_energy(const RbWorld *w);
double rb_energy(const RbWorld *w);           /* kinetic plus potential in gravity */
int    rb_contact_points(const RbWorld *w);   /* points in the current contact list */
int    rb_asleep_count(const RbWorld *w);
int    rb_dynamic_count(const RbWorld *w);
/* Deepest overlap (as a positive depth) over the current contact list. */
double rb_max_overlap(const RbWorld *w);

/* Current contact list. */
static inline const RbArbiter *rb_arbiters(const RbWorld *w, int *count)
{
    *count = w->arb_count[w->cur];
    return w->arb[w->cur];
}

#endif /* RB_H */
