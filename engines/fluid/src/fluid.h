// Weakly compressible SPH (delta-SPH form) with one neighbor pass per step.
//
// Slots 0..nf-1 hold fluid. Slots MAX_FLUID..MAX_FLUID+nw-1 hold fixed wall
// particles, so an index alone says which kind a particle is. Slots
// BODY0..BODY0+nbp-1 hold the boundary particles of floating bodies.
#ifndef FLUID_H
#define FLUID_H

#include <stdbool.h>
#include <stdint.h>
#include "params.h"
#include "pool.h"

typedef enum { TOOL_NONE, TOOL_PUSH, TOOL_STIR } ForceTool;

// d is s minus its hydrostatic part, which is what density diffusion acts on.
typedef struct { float x, y, vx, vy, d, p, pad0, pad1; } Hot;

typedef struct {
    double kinetic, potential;     // J per metre of depth
    float  max_speed, max_s, mean_s;
    bool   finite;
} Stats;

// A rigid box (hw, hh are half sizes) or ball (hw = radius). See bodies.c.
typedef struct {
    float x, y, angle, vx, vy, w;  // centre, pose and velocities
    float c, s;                    // cosine and sine of angle
    float hw, hh, density;         // density relative to water
    float m, inertia, inv_m, inv_i;
    float fx, fy, torque;          // the fluid's push from the last force pass
    bool  round;
} Body;

#define PADDED (MAX_N + 16)        // SIMD loads may run past the end
#define ARR(name) _Alignas(64) float name[PADDED]

typedef struct {
    int nf, nw;

    // Persistent state. s is the density error rho/RHO0 - 1, which keeps
    // precision that rho itself would lose in a float.
    // vx, vy, s live at half steps; *e are extrapolated to the full step.
    ARR(x); ARR(y); ARR(vx); ARR(vy); ARR(s);
    ARR(vxe); ARR(vye); ARR(se);
    // Rates from the last force pass.
    ARR(ax); ARR(ay); ARR(ds);
    // Positions at the last neighbor rebuild, and scratch for sorting.
    ARR(xref); ARR(yref); ARR(tmp);
    // Everything the force loop reads about a neighbor, in one cache-line half.
    _Alignas(64) Hot hot[PADDED];

    // Uniform grid: fluid and walls have separate cell tables.
    int      cell_f[GRID_CELLS_CAP + 1], cell_w[GRID_CELLS_CAP + 1];
    uint16_t cell_of[PADDED], order[PADDED];

    // Bodies, and for each body slot its owner, place in that body, and whether
    // it is on the outline.
    Body     body[MAX_BODIES];
    int      nbody, nbp;
    int      cell_b[GRID_CELLS_CAP + 1];
    uint8_t  bp_body[MAX_BODY_P], bp_outer[MAX_BODY_P];
    float    bp_x[MAX_BODY_P], bp_y[MAX_BODY_P];
    int      grab;                 // body held by the mouse, or -1
    float    grab_x, grab_y, grab_tx, grab_ty;

    // Neighbor lists, padded to multiples of 8 with the particle's own index.
    uint32_t list_start[MAX_N];
    uint16_t list_len[MAX_N];
    _Alignas(64) uint16_t list[LIST_POOL + 128];
    uint32_t list_used;

    bool dirty, walls_dirty;       // particles were added or removed

    // Live settings
    float gx, gy, alpha;
    bool  force_scalar;            // use the reference loop instead of AVX2
    ForceTool tool;
    float tool_x, tool_y, tool_vx, tool_vy, tool_r;

    // Sleep. Off by default so that tests and benchmarks always do real work.
    bool  can_sleep, asleep;
    int   calm_steps;
    float sleep_gx, sleep_gy;      // gravity when it fell asleep; a change wakes it

    Pool *pool;                    // NULL: everything runs on the calling thread

    // Counters
    uint64_t steps, rebuilds, clamped_speed, clamped_pos, list_overflow;
} Fluid;

Fluid *fluid_create(void);                       // the only allocation
void   fluid_init(Fluid *f);                     // the same, in storage the caller owns
                                                 // (static, say); never destroy it.
                                                 // -DFLUID_THREADS=n: both start with
                                                 // fluid_set_threads(f, n)
void   fluid_destroy(Fluid *f);                  // only for fluid_create's
void   fluid_set_threads(Fluid *f, int n);       // 1 (the default) uses no pool
void   fluid_clear(Fluid *f);                    // empty tank with walls
bool   fluid_add(Fluid *f, float x, float y, float vx, float vy, float s);
void   fluid_remove(Fluid *f, int i);
bool   fluid_add_wall(Fluid *f, float x, float y);
void   fluid_remove_wall(Fluid *f, int slot);
void   fluid_step(Fluid *f);
Stats  fluid_stats(const Fluid *f);

float  kernel_w(float r);
float  hydrostatic_s(float depth);               // density error under a water column

// grid.c
void grid_sort_walls(Fluid *f);
void grid_rebuild(Fluid *f);

// forces.c
void forces_compute(Fluid *f);

// bodies.c. Positions are centres; density is relative to water. The add calls
// return false when there is no room, and remove the fluid they cover.
bool  body_add_box(Fluid *f, float x, float y, float w, float h, float angle, float density);
bool  body_add_ball(Fluid *f, float x, float y, float r, float density);
void  body_remove(Fluid *f, int i);
int   body_at(const Fluid *f, float x, float y);              // -1 if none
float body_sdf(const Fluid *f, int i, float x, float y);      // negative inside
bool  body_blocks(const Fluid *f, float x, float y, float margin);
bool  body_grab(Fluid *f, float x, float y);                  // hold with the mouse
void  body_drag(Fluid *f, float x, float y);
void  body_release(Fluid *f);
float bodies_integrate(Fluid *f);
void  bodies_collect(Fluid *f);
void  bodies_sorted(Fluid *f);
void  bodies_rest(Fluid *f);

// scenes.c
typedef enum { SCENE_DAM, SCENE_DROP, SCENE_STILL, SCENE_COLUMN, SCENE_FLOAT, SCENE_COUNT } Scene;
extern const char *const scene_names[SCENE_COUNT];
void scene_load(Fluid *f, Scene s);
void scene_fill(Fluid *f, int n);                // n particles at rest, for benchmarks

// interact.c
int  pour(Fluid *f, float x, float y, float r);
int  wall_paint(Fluid *f, float x, float y, float r);
int  wall_erase(Fluid *f, float x, float y, float r);
void tool_forces(Fluid *f);

#endif
