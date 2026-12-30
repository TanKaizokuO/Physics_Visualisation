/* water.h: names shared by the water demo (demo.c) and its checks (test.c).
 *
 * The page never sees this file: it learns ids from demo_info(). The test uses
 * the same ids, plus two hooks into the engine behind the demo. */
#ifndef WATER_H
#define WATER_H

#include "fluid.h"

#if defined(FINE)
#error "the water demo is built at FLUID_LEVEL 0, 1 or 2, never with FINE"
#endif

/* Scenes, in demo_info order. WATER_COLUMN is the engine's Martin & Moyce
 * column (SCENE_COLUMN), the one the headline check measures, with its live
 * chart against the paper's points. */
enum { WATER_DAM, WATER_DROP, WATER_EMPTY, WATER_FLOAT, WATER_COLUMN, WATER_SCENES };

/* Parameters, in demo_info order. */
enum {
    WATER_P_TOOL,      /* choice: WATER_T_*                                   */
    WATER_P_BRUSH,     /* m, 0.12 .. 1.0                                      */
    WATER_P_TILT,      /* degrees, -60 .. 60: gravity turned from straight down */
    WATER_P_VISCOSITY, /* the engine's artificial viscosity alpha, 0.01 .. 0.5  */
    WATER_P_SLOW,      /* toggle: a quarter of real time                        */
    WATER_P_LOOK,      /* choice: WATER_LOOK_*                                 */
    WATER_P_GRID,      /* toggle, "Inside view": neighbour grid and kernel at the pointer */
    WATER_PARAMS
};

/* Tools: the values of WATER_P_TOOL. */
enum {
    WATER_T_PUSH, WATER_T_POUR, WATER_T_STIR, WATER_T_WALL, WATER_T_ERASE,
    WATER_T_GRAB, WATER_T_BOX, WATER_T_BALL, WATER_TOOLS
};

/* Looks: the values of WATER_P_LOOK. The page reads it to pick its renderer. */
enum { WATER_LOOK_WATER, WATER_LOOK_DOTS };

/* Actions. */
enum { WATER_A_CLEAR, WATER_ACTIONS };

/* Metrics, in demo_info order. */
enum {
    WATER_M_PARTICLES,
    WATER_M_PHYSICS,
    WATER_M_COMPRESSION,   /* %: the most compressed particle                     */
    WATER_M_FRONT_ERROR,   /* %: mean error against Martin & Moyce so far (column) */
    WATER_M_ENERGY,        /* %: kinetic + potential, of its value at the last touch */
    WATER_M_MEAN_COMPRESSION, /* %: mean over all particles                      */
    WATER_METRICS
};

/* Charts, in demo_info order (DemoChart.info). */
enum { WATER_C_FRONT, WATER_C_ENERGY, WATER_C_COMPRESSION, WATER_CHARTS };

/* Martin & Moyce (1952), Table 2: dimensionless time T = t sqrt(2g/a) and front
 * Z = x/a for a column of width a and height 2a. The paper could not time the
 * release, so it sets T = 1.19 at Z = 1.44; the demo and test.c align the
 * simulation's clock at that same point. Defined in demo.c. */
#define WATER_MM_POINTS 15
extern const double water_mm_t[WATER_MM_POINTS], water_mm_z[WATER_MM_POINTS];

/* ---- For demos/water/test.c only ---------------------------------------- */

/* The simulation behind the demo, so checks can read density and counters that
 * the frame does not carry. Valid after the first demo_init. */
Fluid *water_fluid(void);

/* Loads one of the engine's own scenes (SCENE_COLUMN, SCENE_STILL ...) the way
 * demo_init loads a demo scene: clock reset, parameters applied, sleep on.
 * Returns 0 before the first demo_init or for an unknown scene. */
int water_load_engine_scene(int scene);

#endif /* WATER_H */
