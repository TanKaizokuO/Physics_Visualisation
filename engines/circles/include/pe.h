/* pe - a small 2D physics engine for circles (C11).
 *
 * Units are metres, kilograms and seconds. The world is a box from (0,0) to
 * (width,height) with y pointing up. Nothing here allocates memory: declare a
 * PeWorld as `static`, call pe_init() once, then pe_step() once per 1/60 s.
 */
#ifndef PE_H
#define PE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PE_DT (1.0f / 60.0f)

#define PE_MAX_BODIES 32768 /* slots are 16-bit, static ones included */
/* Touching circles average at most 3 contacts each; the rest is for predicted ones. */
#define PE_MAX_CONTACTS 114688
#define PE_MAX_CELLS 16384 /* of the finest grid level */
#define PE_GRID_LEVELS 4
#define PE_GRID_CELLS (2 * PE_MAX_CELLS) /* all levels together */
#define PE_MAX_SEGMENTS 256
#define PE_MAX_LINKS 4096
#define PE_MAX_HITS 4096
#define PE_MAX_MATERIALS 16
#define PE_MAX_THREADS 16
#define PE_MAX_ATTRACTORS 16
#define PE_MAX_ZONES 16
#define PE_MAX_MOTORS 256
#define PE_CACHE_BITS 17 /* the cache must stay larger than PE_MAX_CONTACTS */
#define PE_CACHE_SIZE (1 << PE_CACHE_BITS)
#define PE_LANES 8   /* contacts solved together */
#define PE_COLORS 16 /* groups of contacts that share no moving body */
#define PE_MAX_BANDS 16 /* see pe_set_solver_bands() */
/* Band mode solves up to 2 * PE_MAX_BANDS groups of contacts (inner, border, far), each
 * with its own colours. */
#define PE_MAX_GROUPS (2 * PE_MAX_BANDS)
#define PE_BAND_WAKES 256 /* sleepers one band may wake while threads search (see contact.c) */
/* Each colour of each group may end in a part-filled batch. */
#define PE_MAX_BATCHES (PE_MAX_CONTACTS / PE_LANES + (PE_COLORS + 1) * PE_MAX_GROUPS)

#define PE_MIN_RADIUS 0.05f
#define PE_MAX_RADIUS 2.0f
#define PE_MAX_SPEED 30.0f

/* Static geometry lives in extra body slots with zero inverse mass, so the
 * solver treats every contact the same way. */
#define PE_WALL_LEFT (PE_MAX_BODIES + 0)
#define PE_WALL_RIGHT (PE_MAX_BODIES + 1)
#define PE_WALL_FLOOR (PE_MAX_BODIES + 2)
#define PE_WALL_CEILING (PE_MAX_BODIES + 3)
#define PE_FIRST_SEGMENT (PE_MAX_BODIES + 4)
#define PE_SLOTS (PE_FIRST_SEGMENT + PE_MAX_SEGMENTS)

/* Handle: generation in the high 16 bits, slot in the low 16. 0 is "none".
 * A handle to a destroyed body or link is detected and ignored. */
typedef uint32_t PeId;

typedef struct PeBody {
    float x, y, vx, vy;
    float spin; /* rad/s, counter-clockwise */
    float invMass, invInertia; /* both 0 while asleep; see pe_mass() */
    float radius;
} PeBody;

typedef struct PeMaterial {
    float friction, restitution, density;
} PeMaterial;

typedef struct PeBodyDef {
    float x, y, vx, vy, spin, radius;
    uint8_t material;
    uint16_t category, mask; /* A and B collide if each mask has the other's category */
} PeBodyDef;

typedef struct PeContact {
    uint16_t a, b;  /* a may be a static slot; the normal points from a to b */
    float nx, ny;
    float k;        /* separation = dot(pb - pa, n) + k */
    float normalMass, tangentMass, friction;
    float jn, jt;   /* accumulated impulses per substep */
    float surface;  /* belt speed: a's surface along (-ny, nx), minus b's */
    float total;    /* normal impulse over the whole step */
    float approach; /* normal velocity at impact; negative = closing */
} PeContact;

/* Solver's copy of up to 8 contacts, laid out for SIMD. */
typedef struct PeBatch {
    uint16_t a[PE_LANES], b[PE_LANES];
    int32_t contact[PE_LANES]; /* index in PeWorld.contact; -1 for an unused lane */
    float nx[PE_LANES], ny[PE_LANES];
    float k[PE_LANES]; /* the rebound speed during the final bounce passes */
    float normalMass[PE_LANES], tangentMass[PE_LANES], friction[PE_LANES];
    float jn[PE_LANES], jt[PE_LANES], surface[PE_LANES], total[PE_LANES];
} PeBatch;

typedef struct PeSegment {
    float ax, ay, bx, by;
    bool active;
} PeSegment;

typedef enum PeLinkKind {
    PE_LINK_ROD,   /* keeps the exact length */
    PE_LINK_ROPE,  /* only limits the maximum length */
    PE_LINK_SPRING /* pulls towards the length; uses hertz and damping */
} PeLinkKind;

typedef struct PeLinkDef {
    PeId a, b;              /* a == 0 anchors the link at (anchorX, anchorY) */
    float anchorX, anchorY;
    float length;           /* centre to centre; <= 0 uses the current distance */
    PeLinkKind kind;
    float hertz, damping;   /* springs only */
    float breakForce;       /* newtons; 0 = unbreakable */
} PeLinkDef;

typedef struct PeLink {
    uint16_t a, b, gen;
    uint8_t kind;
    bool active;
    float ox, oy, length, hertz, damping, breakForce;
    float mass, j, peak;
} PeLink;

typedef struct PeHit {
    PeId a, b;       /* a == 0 when the hit is against static geometry */
    int staticSlot;  /* PE_WALL_* or PE_FIRST_SEGMENT + index; -1 if none */
    float x, y, speed;
} PeHit;

typedef struct PeRayHit {
    PeId body;    /* 0 if a segment was hit */
    int segment;  /* -1 if a body was hit */
    float x, y, nx, ny, fraction;
} PeRayHit;

/* ---- extra forces (src/forces.c) ---- */

/* Pulls every awake body with acceleration strength / distance^2, softened
 * inside `softening` metres. Negative strength repels. */
typedef struct PeAttractor {
    float x, y;      /* ignored when attached to a body */
    float strength;  /* m^3/s^2 */
    float softening; /* m, at least PE_MIN_RADIUS */
    PeId body;       /* 0 = fixed point; else the body feels the reaction */
} PeAttractor;

typedef enum PeZoneKind {
    PE_ZONE_WIND, /* drags bodies whose centre is inside towards (vx, vy) */
    PE_ZONE_FLUID /* buoyancy and drag; y1 is the surface */
} PeZoneKind;

typedef struct PeZone {
    PeZoneKind kind;
    float x0, y0, x1, y1;
    float vx, vy;  /* wind, or current in the fluid */
    float drag;    /* 1/s */
    float density; /* fluid only, kg/m^2, same scale as materials */
} PeZone;

typedef struct PeMotor {
    PeId body;
    float spin, maxTorque; /* rad/s, newton metres */
} PeMotor;

typedef struct PeStats {
    int contacts, sleepingContacts, awake;
    int droppedContacts; /* contacts lost because the array was full */
    float gridMs, contactMs, solveMs, sleepMs, totalMs;
} PeStats;

typedef struct PeGridItem {
    float x, y, r, vx, vy;
} PeGridItem;

/* One uniform grid for the bodies up to maxRadius that are too big for the level
 * before it. Its cells are numbered from `first`, row by row. */
typedef struct PeGridLevel {
    float cell, invCell, maxRadius;
    int cols, rows, first, count;
} PeGridLevel;

typedef struct PeWorld {
    /* Settings: change freely between steps. After editing a material or moving a
     * segment directly, call pe_wake_all(). */
    float gravityX, gravityY;
    float angularDamping; /* 1/s; stops circles rolling for ever */
    float linearDamping;  /* 1/s; 0 by default, useful for swinging ropes */
    float hitSpeed;       /* slowest impact that produces a PeHit, m/s */
    int substeps;
    bool sleeping;

    /* Read-only for users. */
    float width, height;
    float lastGravityX, lastGravityY;
    uint32_t stepCount;
    int bodyCount, slotCount, awakeCount, segmentCount, linkSlots;
    int hitCount;
    PeStats stats;

    /* Bodies */
    _Alignas(64) PeBody body[PE_SLOTS];
    float angle[PE_MAX_BODIES];
    uint8_t material[PE_SLOTS];
    uint8_t flags[PE_MAX_BODIES];
    uint8_t restSteps[PE_MAX_BODIES];
    uint16_t gen[PE_MAX_BODIES];
    uint16_t category[PE_MAX_BODIES], mask[PE_MAX_BODIES];
    uint16_t island[PE_MAX_BODIES];
    uint16_t freeSlot[PE_MAX_BODIES];
    uint16_t awake[PE_MAX_BODIES];
    uint8_t wakeIsland[PE_MAX_BODIES];
    int freeCount;
    bool wakePending;

    PeMaterial materials[PE_MAX_MATERIALS];
    int materialCount;
    PeSegment segment[PE_MAX_SEGMENTS];
    PeLink link[PE_MAX_LINKS];

    /* Extra forces. Change them only through the functions below, which wake
     * whatever is affected. */
    int attractorSlots, zoneSlots, motorCount;
    PeAttractor attractor[PE_MAX_ATTRACTORS];
    bool attractorOn[PE_MAX_ATTRACTORS], zoneOn[PE_MAX_ZONES];
    /* reaction acceleration of an attached body; source position at last wake */
    struct { float ax, ay, x, y; } pull[PE_MAX_ATTRACTORS];
    PeZone zone[PE_MAX_ZONES];
    PeMotor motor[PE_MAX_MOTORS];
    float belt[PE_MAX_SEGMENTS];
    float pushX[PE_MAX_BODIES], pushY[PE_MAX_BODIES]; /* scratch for sleeping */

    /* Layered uniform grid, rebuilt by one counting sort over all levels */
    PeGridLevel level[PE_GRID_LEVELS];
    bool gridStale;
    float topSpeed2; /* squared speed of the fastest body */
    uint16_t cellStart[PE_GRID_CELLS + 1];
    uint8_t cellAwake[PE_GRID_CELLS];
    uint16_t cellOf[PE_MAX_BODIES];
    uint16_t gridId[PE_MAX_BODIES];
    PeGridItem gridItem[PE_MAX_BODIES];

    /* Live contacts fill the array from the front. Contacts inside sleeping
     * piles are parked at the back so piles wake without a jolt. */
    int contactCount, parkedCount;
    PeContact contact[PE_MAX_CONTACTS];
    uint32_t cacheKey[PE_CACHE_SIZE]; /* 0 = empty */
    struct { float jn, jt; } cacheVal[PE_CACHE_SIZE];

    /* Contacts grouped by colour, rebuilt by every solve. Colour c is batches
     * colorStart[c] to colorStart[c + 1]. The last group holds the leftovers, which
     * may share bodies and so are solved one at a time. */
    int colorCount[PE_COLORS + 1]; /* contacts */
    int colorStart[PE_COLORS + 2]; /* batches */
    int colorPart[PE_COLORS][PE_MAX_THREADS + 1]; /* where each thread's batches start */
    uint8_t colorOf[PE_MAX_CONTACTS];
    uint32_t colorsUsed[PE_MAX_BODIES];
    union {
        _Alignas(64) PeBatch batch[PE_MAX_BATCHES];
        /* Band mode only: pair finding writes each band's contacts here first. The
         * batches are rebuilt from the contacts afterwards, so the memory is free. */
        PeContact found[PE_MAX_BATCHES * sizeof(PeBatch) / sizeof(PeContact)];
    };
    bool scalarSolve, reverseSolve; /* for tests: no SIMD; colours back to front */
    int threads;    /* set with pe_set_threads(); 0 and 1 both mean no extra ones */
    bool usingPool; /* only true inside pe_step() */

    PeHit hit[PE_MAX_HITS]; /* impacts from the last pe_step() */

    struct { bool active; uint16_t slot; float tx, ty, jx, jy; } drag;

    /* Band mode (pe_set_solver_bands; src/bands.c). Rebuilt by every step. */
    int bands;       /* 0 = off */
    bool bandsReady; /* everything below matches the current contacts */
    int bandColumn[PE_GRID_LEVELS][PE_MAX_BANDS + 1]; /* first grid column of each band */
    int bandBodyStart[PE_MAX_BANDS + 1]; /* band b's awake bodies: bandBody[start[b]..start[b + 1]) */
    int bandPart[PE_MAX_THREADS + 1];    /* first band of each thread */
    int bodyPart[PE_MAX_THREADS + 1];    /* where each thread's bodies start in bandBody */
    int groupPart[PE_MAX_THREADS + 1];   /* first group of each thread, for work any split will do */
    /* Contacts sorted by group: group g is contact[groupStart[g]..groupStart[g + 1]). Group
     * b < bands holds the contacts that move bodies of band b only, bands + k those that join
     * bands k and k + 1, and 2 * bands - 1 the rest. Colours as in colorStart, per group. */
    int groupStart[PE_MAX_GROUPS + 1];
    int groupColorCount[PE_MAX_GROUPS][PE_COLORS + 1];
    int groupColorStart[PE_MAX_GROUPS][PE_COLORS + 2];
    /* Each band's search: its stretch of `found`, how many it found and where they belong */
    int foundStart[PE_MAX_BANDS], foundRoom[PE_MAX_BANDS], foundCount[PE_MAX_BANDS];
    int foundGroups[PE_MAX_BANDS][PE_MAX_GROUPS];
    int foundWakes[PE_MAX_BANDS];
    bool foundFailed[PE_MAX_BANDS];
    uint16_t foundWake[PE_MAX_BANDS][PE_BAND_WAKES];
    uint16_t bandBody[PE_MAX_BODIES];
    uint8_t bandOf[PE_MAX_BODIES];       /* band of each awake body */
    uint8_t columnBand[PE_MAX_CELLS];    /* band of each column of the finest grid level */
    uint16_t columnBodies[PE_MAX_CELLS]; /* awake bodies per column, for placing the cuts */
} PeWorld;

/* World. pe_init returns false if the box needs more than PE_MAX_CELLS cells. */
bool pe_init(PeWorld *w, float width, float height);
void pe_step(PeWorld *w);
/* Use up to `count` threads, the caller's included, and return how many it will
 * be. Not worth it yet: measured at 10,000 circles, one thread is the fastest
 * (see CLAUDE.md). Results are the same for any count. pe_init() goes back to one. Worlds may
 * be stepped at the same time from different threads, but share the workers. */
int pe_set_threads(PeWorld *w, int count);
/* Band mode, off (0) by default and after pe_init(). Cuts the world into `bands` upright
 * strips holding about the same number of awake bodies (piles are wider than tall). Each
 * thread finds the pairs of, and solves, whole bands without waiting for the others; the
 * contacts that cross from one band into another are solved after them, in a fixed order.
 * Results are the same for every thread count, 1 included, but differ from band mode off
 * and between band counts. Pick a count that your thread counts divide, such as 12.
 * Returns the count in use, clamped to [0, PE_MAX_BANDS]. Speedup not yet measured. */
int pe_set_solver_bands(PeWorld *w, int bands);
uint64_t pe_hash(const PeWorld *w); /* fingerprint of the full motion state */
double pe_energy(const PeWorld *w); /* kinetic + gravitational, joules */

/* Bodies. Radius is clamped to [PE_MIN_RADIUS, PE_MAX_RADIUS]. */
PeBodyDef pe_body_def(float x, float y, float radius);
PeId pe_spawn(PeWorld *w, const PeBodyDef *def); /* 0 if full */
bool pe_destroy(PeWorld *w, PeId id);
const PeBody *pe_get(const PeWorld *w, PeId id); /* NULL if the handle is stale */
PeId pe_id_at(const PeWorld *w, int slot);       /* 0 if the slot is empty */
float pe_mass(const PeWorld *w, PeId id);
bool pe_is_asleep(const PeWorld *w, PeId id);
void pe_set_velocity(PeWorld *w, PeId id, float vx, float vy);
void pe_apply_impulse(PeWorld *w, PeId id, float jx, float jy);
void pe_wake_all(PeWorld *w);

/* Materials. Index 0 is the default and also used by the walls. */
int pe_add_material(PeWorld *w, PeMaterial m); /* -1 if full */

/* Static line segments, solid from both sides. */
int pe_add_segment(PeWorld *w, float ax, float ay, float bx, float by, uint8_t material);
void pe_remove_segment(PeWorld *w, int index);

/* Links between centres. Keep length >= the sum of the radii. */
PeId pe_add_link(PeWorld *w, const PeLinkDef *def);
bool pe_remove_link(PeWorld *w, PeId link);
const PeLink *pe_get_link(const PeWorld *w, PeId link);

/* Queries */
PeId pe_pick(PeWorld *w, float x, float y); /* body under a point, or 0 */
int pe_query_circle(PeWorld *w, float x, float y, float r, PeId *out, int max);
bool pe_raycast(PeWorld *w, float x0, float y0, float x1, float y1, PeRayHit *hit);
void pe_explode(PeWorld *w, float x, float y, float r, float speed);

/* Mouse-style dragging: a capped spring pulls one body to a target. */
bool pe_drag_begin(PeWorld *w, PeId id, float tx, float ty);
void pe_drag_move(PeWorld *w, float tx, float ty);
void pe_drag_end(PeWorld *w); /* the body keeps its velocity: a throw */

/* Attractors and zones return an index, or -1 if full or invalid. An attractor
 * goes away with the body it is attached to. */
int pe_add_attractor(PeWorld *w, const PeAttractor *a);
bool pe_set_attractor(PeWorld *w, int index, const PeAttractor *a);
bool pe_remove_attractor(PeWorld *w, int index);
int pe_add_zone(PeWorld *w, const PeZone *z);
bool pe_set_zone(PeWorld *w, int index, const PeZone *z);
bool pe_remove_zone(PeWorld *w, int index);
/* Turns a body towards `spin` using at most maxTorque; maxTorque <= 0 removes
 * the motor. False if the handle is stale or there are too many motors. */
bool pe_set_motor(PeWorld *w, PeId body, float spin, float maxTorque);
/* Conveyor: the segment's surface moves at `speed` m/s from a towards b, so
 * things are carried that way whichever side they touch. */
bool pe_set_belt(PeWorld *w, int segment, float speed);

#endif
