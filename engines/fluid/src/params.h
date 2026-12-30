// Compile-time constants. SI units throughout; 2D, so mass is per metre of depth.
#ifndef PARAMS_H
#define PARAMS_H

// Particle spacing and steps per frame are fixed at compile time. Pick one of:
//   (no flag)          High: 0.04 m, 64 steps per 60 Hz frame. The original build.
//   -DFLUID_LEVEL=0    Low: 0.08 m, 32 steps
//   -DFLUID_LEVEL=1    Medium: 8/150 m (about 0.0533 m), 48 steps
//   -DFLUID_LEVEL=2    High, identical to no flag
//   -DFINE             0.04/sqrt(2) m, 92 steps: twice the particles of High
//
// The three level spacings divide both tank sides exactly (100 x 56, 150 x 84 and
// 200 x 112 particles), so the walls still line up. Every level keeps the time step
// in proportion to the spacing (1/3840 s per 0.04 m), so the stability margin
// DT <= 0.4 h / (c0 + v) is the same at each. Capacities scale with the particle
// area, so every level holds the same volume of water (MAX_FLUID * DX^2 = 13.1 m^2),
// and the wall capacity is the tank's own walls plus the same drawn area.
#if defined(FINE) && defined(FLUID_LEVEL)
#error "FINE and FLUID_LEVEL are separate builds: pass one of them"
#endif
#if !defined(FINE) && !defined(FLUID_LEVEL)
#define FLUID_LEVEL 2
#endif

#if defined(FINE)
// -DFINE halves the particle area: DX shrinks by sqrt(2), so there are twice as
// many particles for the same water and the timestep shrinks to match.
#define FLUID_LEVEL_NAME "fine"
#define MAX_FLUID 16384
#define MAX_WALL  8192
#define MAX_BODY_P 3072
#define DX     0.028284271f               // particle spacing, 0.04 / sqrt(2)
#define TANK_NX 283                       // lroundf(TANK_W / DX), lroundf(TANK_H / DX)
#define TANK_NY 158
#define STEPS_PER_FRAME 92                // keeps the step under 0.4 h / (c0 + v)
#define THREADS_DEFAULT 4
#define GRID_CELLS_CAP 8192               // static upper bound, checked in grid.c
#define SLEEP_SPEED 0.03f
#elif FLUID_LEVEL == 0
#define FLUID_LEVEL_NAME "low"
#define MAX_FLUID 2048                    // a quarter of High: the particles are 4x larger
#define MAX_WALL  1536                    // 972 tank walls + drawn obstacles
#define MAX_BODY_P 768                    // body shells scale with their outline, 1/DX
#define DX     0.08f
#define TANK_NX 100
#define TANK_NY 56
#define STEPS_PER_FRAME 32
#define THREADS_DEFAULT 1
#define GRID_CELLS_CAP 1024               // 37 x 23 cells
#define SLEEP_SPEED 0.042f                // 0.03 x sqrt(2): see SLEEP_SPEED below
#elif FLUID_LEVEL == 1
#define FLUID_LEVEL_NAME "medium"
#define MAX_FLUID 4608                    // 9/16 of High
#define MAX_WALL  2688                    // 1,440 tank walls + drawn obstacles
#define MAX_BODY_P 1152
#define DX     (8.0f / 150.0f)            // not a round number, but divides the tank
#define TANK_NX 150
#define TANK_NY 84
#define STEPS_PER_FRAME 48
#define THREADS_DEFAULT 1
#define GRID_CELLS_CAP 2048               // 53 x 32 cells
#define SLEEP_SPEED 0.035f                // 0.03 x sqrt(4/3)
#elif FLUID_LEVEL == 2
#define FLUID_LEVEL_NAME "high"
#define MAX_FLUID 8192
#define MAX_WALL  4096                    // tank walls + drawn obstacles
#define MAX_BODY_P 1536                   // boundary particles shared by all bodies
#define DX     0.04f                      // particle spacing
#define TANK_NX 200
#define TANK_NY 112
#define STEPS_PER_FRAME 64
#define THREADS_DEFAULT 1                 // low CPU use is the point of this build
#define GRID_CELLS_CAP 4096               // static upper bound, checked in grid.c
#define SLEEP_SPEED 0.03f
#else
#error "FLUID_LEVEL must be 0 (Low), 1 (Medium) or 2 (High)"
#endif

#define MAX_BODIES 16
#define BODY0     (MAX_FLUID + MAX_WALL)  // first body slot
#define MAX_N     (BODY0 + MAX_BODY_P)    // must stay below 32768 (signed 16-bit indices)
#define LIST_POOL (48 * MAX_N)            // neighbor list slots shared by everyone

#define TANK_W 8.0f
#define TANK_H 4.48f
#define SM_H   (1.3f * DX)                // smoothing length h
#define REACH  (2.0f * SM_H)              // kernel radius 2h
#ifndef SKIN_F
#define SKIN_F 0.20f
#endif
#define SKIN   (SKIN_F * REACH)           // neighbor list margin
#define CELL   (REACH + SKIN)

#define DT     (1.0f / (60.0f * STEPS_PER_FRAME))

#define RHO0   1000.0f
#define GRAVITY 9.81f
#define C0     70.0f                      // 10 x top speed of a 2.4 m column
#define VOL    (DX * DX)                  // particle volume; mass = RHO0 * VOL
#define ALPHA0 0.03f                      // default artificial viscosity
#define DELTA  0.1f                       // delta-SPH density diffusion
#define VMAX   14.0f                      // speed clamp that protects the CFL limit

// Sleep: physics pauses once nothing has moved faster than SLEEP_SPEED for a
// second. Settled water never stops completely: what is left is discretisation
// noise, whose natural speed is that of a gravity wave one particle long,
// sqrt(g DX). So the levels scale the threshold with sqrt(DX / 0.04). It stays
// 0.03 m/s, the value the engine was tested with, at High and FINE. With the Low
// and Medium values the falling drop sleeps after 35 s and 45 s (44 s at High).
#define SLEEP_STEPS (60 * STEPS_PER_FRAME)   // one second

// Counted in particles, so the walls are 3 DX thick at every spacing: more than
// the kernel radius 2h = 2.6 DX.
#define WALL_LAYERS 3
#define GRID_PAD ((WALL_LAYERS + 1) * DX)
#define GRID_NX ((int)((TANK_W + 2 * GRID_PAD) / CELL) + 3)  // one empty cell all round
#define GRID_NY ((int)((TANK_H + 2 * GRID_PAD) / CELL) + 3)
#define GRID_CELLS (GRID_NX * GRID_NY)

// Particles in the tank's own walls, which fluid_clear lays down (fluid.c).
#define TANK_WALLS (WALL_LAYERS * (2 * (TANK_NX + 2 * WALL_LAYERS) + 2 * TANK_NY))

// The AVX2 pair loop compares indices as signed 16-bit numbers, so every slot must
// fit below 32768, not merely 65536.
_Static_assert(MAX_N < 32768, "slot indices must fit in a signed 16-bit integer");
_Static_assert(TANK_WALLS < MAX_WALL, "the tank's own walls must leave room for drawn ones");
_Static_assert(GRID_CELLS_CAP < 65536, "cell numbers are stored in 16 bits");

// make scalar defines this, so a build meant for CPUs without AVX2 cannot quietly
// pick up the AVX2 code because of a stray -march flag.
#if defined(FLUID_REQUIRE_SCALAR) && defined(__AVX2__)
#error "FLUID_REQUIRE_SCALAR is set but the compiler targets AVX2: drop -march=native / -mavx2"
#endif

#endif
