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
    CIRCLES_LAYERS
};

/* The adapter's world, for test.c: WebAssembly memory has a fixed size (MEM-1), and a
 * second 15 MiB world in the test build would only waste it. */
PeWorld *circles_world(void);

#endif
