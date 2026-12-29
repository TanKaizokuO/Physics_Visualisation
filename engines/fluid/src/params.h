// Compile-time constants. SI units throughout; 2D, so mass is per metre of depth.
#ifndef PARAMS_H
#define PARAMS_H

// -DFINE halves the particle area: DX shrinks by sqrt(2), so there are twice as
// many particles for the same water and the timestep shrinks to match.
#ifdef FINE
#define MAX_FLUID 16384
#define MAX_WALL  8192
#define MAX_BODY_P 3072
#else
#define MAX_FLUID 8192
#define MAX_WALL  4096                    // tank walls + drawn obstacles
#define MAX_BODY_P 1536                   // boundary particles shared by all bodies
#endif
#define MAX_BODIES 16
#define BODY0     (MAX_FLUID + MAX_WALL)  // first body slot
#define MAX_N     (BODY0 + MAX_BODY_P)    // must stay below 32768 (16-bit indices)
#define LIST_POOL (48 * MAX_N)            // neighbor list slots shared by everyone

#define TANK_W 8.0f
#define TANK_H 4.48f
#ifdef FINE
#define DX     0.028284271f               // particle spacing, 0.04 / sqrt(2)
#else
#define DX     0.04f                      // particle spacing
#endif
#define SM_H   (1.3f * DX)                // smoothing length h
#define REACH  (2.0f * SM_H)              // kernel radius 2h
#ifndef SKIN_F
#define SKIN_F 0.20f
#endif
#define SKIN   (SKIN_F * REACH)           // neighbor list margin
#define CELL   (REACH + SKIN)

#ifdef FINE
#define STEPS_PER_FRAME 92                // keeps the step under 0.4 h / (c0 + v)
#define THREADS_DEFAULT 4
#else
#define STEPS_PER_FRAME 64
#define THREADS_DEFAULT 1                 // low CPU use is the point of this build
#endif
#define DT     (1.0f / (60.0f * STEPS_PER_FRAME))

#define RHO0   1000.0f
#define GRAVITY 9.81f
#define C0     70.0f                      // 10 x top speed of a 2.4 m column
#define VOL    (DX * DX)                  // particle volume; mass = RHO0 * VOL
#define ALPHA0 0.03f                      // default artificial viscosity
#define DELTA  0.1f                       // delta-SPH density diffusion
#define VMAX   14.0f                      // speed clamp that protects the CFL limit

// Sleep: physics pauses once nothing has moved faster than this for a while.
#define SLEEP_SPEED 0.03f
#define SLEEP_STEPS (60 * STEPS_PER_FRAME)   // one second

#define WALL_LAYERS 3
#define GRID_PAD ((WALL_LAYERS + 1) * DX)
#define GRID_NX ((int)((TANK_W + 2 * GRID_PAD) / CELL) + 3)  // one empty cell all round
#define GRID_NY ((int)((TANK_H + 2 * GRID_PAD) / CELL) + 3)
#define GRID_CELLS (GRID_NX * GRID_NY)
#ifdef FINE
#define GRID_CELLS_CAP 8192                // static upper bound, checked in grid.c
#else
#define GRID_CELLS_CAP 4096                // static upper bound, checked in grid.c
#endif

#endif
