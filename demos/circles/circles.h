/* circles.h: what demo.c shares with test.c, beyond the interface in shared/demo.h.
 * The page never sees any of this. */
#ifndef CIRCLES_H
#define CIRCLES_H

#include "pe.h"

/* Scene ids, in the order of "scenes" in demo_info. */
enum {
    CIRCLES_FUNNEL,
    CIRCLES_ROPES,
    CIRCLES_ATTRACTION,
    CIRCLES_BELTS,
    CIRCLES_BIG_PILE,
    CIRCLES_MOMENTUM, /* test.c's momentum check as a scene: two blocks collide, gravity off */
    CIRCLES_SCENES
};

/* Parameter ids, in the order of "params" in demo_info. */
enum {
    CIRCLES_P_TOOL,      /* choice: TOOL_HAND, TOOL_WALL, TOOL_ROPE, TOOL_ERASE */
    CIRCLES_P_WORLD,     /* choice: CIRCLES_LARGE, CIRCLES_SMALL; restart */
    CIRCLES_P_GRAVITY,   /* m/s2; each scene sets it */
    CIRCLES_P_DIRECTION, /* degrees from straight down, positive towards +x; each scene sets it */
    CIRCLES_P_BOUNCE,    /* restitution of the default material; others move with it */
    CIRCLES_P_FRICTION,  /* friction of the default material; others move with it */
    CIRCLES_P_COLOUR,    /* choice: COLOUR_MATERIAL, COLOUR_SPEED, COLOUR_PRESSURE */
    CIRCLES_P_CONTACTS,  /* toggle, "Inside view": contacts coloured by solver group */
    CIRCLES_PARAMS
};

enum { CIRCLES_LARGE, CIRCLES_SMALL };

enum { CIRCLES_A_EXPLODE, CIRCLES_A_DROP, CIRCLES_ACTIONS };

/* Layer order in the frame. Every frame has all of them, some possibly empty, so a
 * renderer can keep one buffer per layer. */
enum {
    CIRCLES_L_WALLS,  /* lines: segments, belts, zone outlines (dashed) */
    CIRCLES_L_LINKS,  /* lines: ropes and rods; springs dashed */
    CIRCLES_L_LOADS,  /* lines: breakable links, coloured by load against their limit */
    CIRCLES_L_BODIES, /* points: the circles */
    CIRCLES_L_MARKS,  /* points: belt markers, attractors and motors */
    CIRCLES_L_GHOST_LINES,  /* lines: tool previews */
    CIRCLES_L_GHOST_POINTS, /* points: tool previews */
    CIRCLES_L_CONTACTS, /* lines: the inside view, empty unless CIRCLES_P_CONTACTS is on */
    CIRCLES_LAYERS
};

/* Metrics, in the order of "metrics" in demo_info. */
enum {
    CIRCLES_M_CIRCLES,
    CIRCLES_M_AWAKE,
    CIRCLES_M_CONTACTS,
    CIRCLES_M_PHYSICS,
    CIRCLES_M_STEPS,   /* engine steps since demo_init                                    */
    CIRCLES_M_HASH0,   /* pe_hash in four 16-bit pieces, least significant first (unit    */
    CIRCLES_M_HASH1,   /* "hash", shared/demo.h): the live state until CIRCLES_PARITY_STEPS, */
    CIRCLES_M_HASH2,   /* then held at the value after exactly that many steps            */
    CIRCLES_M_HASH3,
    CIRCLES_M_ENERGY,  /* kJ: pe_energy, kinetic (with spin) plus potential in gravity    */
    CIRCLES_M_MOMENTUM, /* %: change of total momentum since the start (Momentum test)    */
    CIRCLES_METRICS
};

/* Charts, in the order of "charts" in demo_info (DemoChart.info). */
enum { CIRCLES_C_ENERGY, CIRCLES_C_MOMENTUM, CIRCLES_C_KINETIC, CIRCLES_CHARTS };

/* The step at which the hash metrics stop following the state: test.c records pe_hash
 * after this many steps of the first scene (large world, seed 1) in
 * results/circles-<build>.json, and the page compares. */
#define CIRCLES_PARITY_STEPS 3600

/* The adapter's world, for test.c: WebAssembly memory has a fixed size (MEM-1), and a
 * second 15 MiB world in the test build would only waste it. */
PeWorld *circles_world(void);

#endif
