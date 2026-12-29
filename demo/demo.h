/* Shared between the demo's files. Only main.c, view.c and scenes.c use raylib. */
#ifndef DEMO_H
#define DEMO_H

#include "pe.h"

#define WORLD_W 60.0f
#define WORLD_H 40.0f

/* ---- scenes.c ---- */

#define SCENE_COUNT 8
void scene_load(PeWorld *w, int index);
const char *scene_name(void);
void spawn_burst(PeWorld *w, float x, float y); /* a few random circles */

/* ---- controls.c: what the mouse and keys do, without raylib ---- */

typedef enum Tool { TOOL_HAND, TOOL_WALL, TOOL_ROPE, TOOL_ERASE, TOOL_COUNT } Tool;

#define SNAP 0.5f         /* wall ends snap to the box and to other ends */
#define MIN_WALL 0.5f     /* shorter drags draw nothing */
#define ROPE_RADIUS 0.15f
#define ROPE_STEP 0.35f   /* link length, more than two radii */
#define MIN_ROPE 2        /* circles */
#define MAX_ROPE 200
#define ERASE_RADIUS 0.5f

typedef struct Controls {
    Tool tool;
    bool held;            /* the left button is down on the world */
    float x0, y0, x, y;   /* where it went down, and where it is */

    float gravSize, gravAngle; /* m/s2; radians from straight down */
    float sceneGravity;
    float bounce, friction;    /* added to every material's own value */
    PeMaterial base[PE_MAX_MATERIALS];
} Controls;

void controls_scene(Controls *c, const PeWorld *w); /* call after loading a scene */
void tool_select(Controls *c, PeWorld *w, Tool tool);
void tool_press(Controls *c, PeWorld *w, float x, float y);
void tool_move(Controls *c, PeWorld *w, float x, float y);
void tool_release(Controls *c, PeWorld *w, bool loose); /* loose: don't pin the rope */
void snap_point(const PeWorld *w, float *x, float *y);
int rope_plan(float x0, float y0, float x1, float y1, float *xs, float *ys); /* up to MAX_ROPE */

void gravity_change(Controls *c, PeWorld *w, float dAngle, float dSize);
void gravity_reset(Controls *c, PeWorld *w);
void material_change(Controls *c, PeWorld *w, float dBounce, float dFriction);
void material_reset(Controls *c, PeWorld *w);

/* ---- view.c ---- */

typedef enum ColourMode { COLOUR_MATERIAL, COLOUR_SPEED, COLOUR_PRESSURE, COLOUR_COUNT } ColourMode;

void view_reset(void);                     /* forget the previous scene */
void view_before_step(const PeWorld *w);   /* remember where everything was */
void view_after_step(const PeWorld *w);    /* record pressures */
/* Position between the previous step (alpha 0) and the current one (alpha 1). */
void view_position(const PeWorld *w, int slot, float alpha, float *x, float *y, float *angle);
float view_pressure(int slot);             /* newtons */

void view_init(void);
void view_close(void);
void view_layout(void);                    /* fit the world to the window */
void view_to_world(float sx, float sy, float *x, float *y);
void view_world(const PeWorld *w, ColourMode mode, float alpha);
void view_cursor(const PeWorld *w, const Controls *c, float x, float y);
void view_help(const PeWorld *w, const Controls *c, ColourMode mode, float speed);
void view_legend(ColourMode mode);

int selftest(void); /* selftest.c: drive the controls without a window */

#endif
