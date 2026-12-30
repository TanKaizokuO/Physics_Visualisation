/* boxes.h: what test.c uses from demo.c besides shared/demo.h: the scene and
 * parameter numbers, and the world the demo steps. */
#ifndef BOXES_H
#define BOXES_H

#include "rb.h"

enum {
    BOXES_SCENE_PYRAMID,
    BOXES_SCENE_STACK,
    BOXES_SCENE_DOMINO,
    BOXES_SCENE_WALL,
    BOXES_SCENE_SLOPE,
    BOXES_SCENE_COUNT
};

enum {
    BOXES_P_TOOL,
    BOXES_P_GRAVITY,
    BOXES_P_FRICTION,
    BOXES_P_RESTITUTION,
    BOXES_P_SUBSTEPS,
    BOXES_P_ITERATIONS,
    BOXES_P_SLEEPING,
    BOXES_P_STRENGTH,
    BOXES_P_SLOPE,
    BOXES_P_SHOW_CONTACTS,
    BOXES_P_SHOW_JOINTS,
    BOXES_P_COUNT
};

enum { BOXES_TOOL_DRAG, BOXES_TOOL_THROW, BOXES_TOOL_CUT, BOXES_TOOL_EXPLODE };

/* Body tags the scenes give (RbBody.tag). */
#define BOXES_TAG_STACK   1           /* the Tall stack scene's boxes         */
#define BOXES_TAG_WEIGHT  2           /* the Breakable wall's swinging weight */
#define BOXES_TAG_DOMINO  100         /* 100 + index along the run            */
#define BOXES_TAG_SLOPE   200         /* 200 + k, k = 0..3 from the bottom    */
#define BOXES_TAG_THROWN  1000000     /* 1000000 + serial number              */

RbWorld *boxes_world(void);

#endif /* BOXES_H */
