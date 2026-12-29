/* Shared between the demo's files. Only main.c and view.c use raylib: scenes.c, controls.c
 * and track.c are plain C11, so the web adapter in demos/circles builds them too.
 *
 * Called pe_demo.h, not demo.h, because the repo's shared/demo.h (the web interface) uses
 * that name, and the adapter includes both. */
#ifndef PE_DEMO_H
#define PE_DEMO_H

#include "pe.h"

#define WORLD_W 60.0f /* the native demo's world, which every scene layout was drawn for */
#define WORLD_H 40.0f

/* ---- scenes.c ---- */

enum {
    SCENE_PILE,
    SCENE_FUNNEL,
    SCENE_LINKS,
    SCENE_GAS,
    SCENE_EMPTY,
    SCENE_PLANETS,
    SCENE_WATER,
    SCENE_MACHINES,
    SCENE_COUNT
};

/* How to build a scene (UP-4). In a world other than 60 x 40 m, positions scale with the
 * world but circles keep their size, so a smaller world shows fewer, larger circles. */
typedef struct SceneConfig {
    float width, height; /* metres */
    int circles;         /* loose circles; 0 = the 60 x 40 m count, scaled by area */
    uint32_t seed;       /* the same seed builds the same scene, on every platform */
} SceneConfig;

SceneConfig scene_native(uint32_t seed); /* 60 x 40 m with the native demo's counts */
/* False if the world is too big for the grid (pe_init) or the index is unknown. */
bool scene_load(PeWorld *w, int index, const SceneConfig *cfg);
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
    /* Hand: if no circle is under the pointer, take the one whose edge is nearest within
     * this many metres. 0 (the native demo) picks only what is under the pointer; a touch
     * screen needs more, because a finger hides what it is aiming at. */
    float pickRadius;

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
/* Where a rope from (x0, y0) to (x1, y1) puts its circles; returns how many (up to MAX_ROPE). */
int rope_plan(const PeWorld *w, float x0, float y0, float x1, float y1, float *xs, float *ys);
float segment_distance(const PeSegment *s, float x, float y);
PeId pick_near(PeWorld *w, float x, float y, float reach);

void gravity_change(Controls *c, PeWorld *w, float dAngle, float dSize);
void gravity_set(Controls *c, PeWorld *w, float size, float angle); /* m/s2, radians */
void gravity_reset(Controls *c, PeWorld *w);
void material_change(Controls *c, PeWorld *w, float dBounce, float dFriction);
void material_set(Controls *c, PeWorld *w, float bounce, float friction); /* the offsets */
void material_reset(Controls *c, PeWorld *w);

/* ---- track.c: last step's positions for smooth motion, and each circle's pressure ---- */

#define SPEED_TOP 10.0f /* m/s at the top of the speed colours */

void track_reset(void);                   /* forget the previous scene */
void track_before_step(const PeWorld *w); /* remember where everything was */
void track_after_step(const PeWorld *w);  /* record pressures */
/* Position between the previous step (alpha 0) and the current one (alpha 1). */
void track_position(const PeWorld *w, int slot, float alpha, float *x, float *y, float *angle);
float track_pressure(int slot);   /* newtons */
float track_pressure_scale(void); /* newtons: top of the pressure colours, a slow maximum */

/* ---- view.c ---- */

typedef enum ColourMode { COLOUR_MATERIAL, COLOUR_SPEED, COLOUR_PRESSURE, COLOUR_COUNT } ColourMode;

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
