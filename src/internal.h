/* Shared between the engine's own files and the white-box tests. */
#ifndef PE_INTERNAL_H
#define PE_INTERNAL_H

#include "pe.h"

enum { PE_ALIVE = 1, PE_ASLEEP = 2, PE_FRESH = 4, PE_BLOCKED = 8 };

#define PE_SKIN 0.02f      /* contacts are kept within this gap */
#define PE_PAIR_REACH 0.2f /* a pair closing by more than this in a step may start
                            * beyond the neighbouring cells: see path_pairs() */
#define PE_CELL_FOR(radius) (2.0f * (radius) + PE_PAIR_REACH + PE_SKIN)
#define PE_SMALL_RADIUS 0.2f /* largest circle in the finest grid level */
#define PE_CELL PE_CELL_FOR(PE_SMALL_RADIUS)
#define PE_PI 3.14159265358979f

_Static_assert(PE_SLOTS <= 65536, "slots are stored in 16 bits");
_Static_assert(PE_MAX_CELLS <= 65536, "cells are stored in 16 bits");
_Static_assert(PE_CACHE_SIZE > PE_MAX_CONTACTS, "a full cache would loop for ever");

static inline float pe_minf(float a, float b) { return a < b ? a : b; }
static inline float pe_maxf(float a, float b) { return a > b ? a : b; }
static inline int pe_clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* world.c */
int pe__slot(const PeWorld *w, PeId id); /* -1 if stale */
void pe__set_mass(PeWorld *w, int slot);

/* grid.c */
bool pe__grid_init(PeWorld *w); /* false if the world needs too many cells */
void pe__grid_build(PeWorld *w);
void pe__grid_refresh(PeWorld *w);
bool pe__column_rows(const PeGridLevel *g, float ax, float ay, float bx, float by, float e,
                     int col, int *r0, int *r1);

/* Clamping first keeps the cast defined for any input. */
static inline int pe__col(const PeGridLevel *g, float x)
{
    return (int)pe_minf(pe_maxf(x * g->invCell, 0), (float)(g->cols - 1));
}
static inline int pe__row(const PeGridLevel *g, float y)
{
    return (int)pe_minf(pe_maxf(y * g->invCell, 0), (float)(g->rows - 1));
}

/* contact.c */
void pe__find_contacts(PeWorld *w);
void pe__find_contacts_brute(PeWorld *w); /* O(n^2) reference for tests */
void pe__cache_store(PeWorld *w);
void pe__cache_put(PeWorld *w, uint32_t key, float jn, float jt);
static inline uint32_t pe__key(const PeContact *c) { return ((uint32_t)c->a << 16) | c->b; }

/* threads.c. pe__parallel calls fn on parts of [first, last), each at least `least`
 * long unless there is only one; the parts must not affect each other. */
typedef void PeRangeFn(PeWorld *w, const void *arg, int first, int last);
void pe__threads_begin(PeWorld *w);
void pe__threads_end(PeWorld *w);
void pe__parallel(PeWorld *w, PeRangeFn *fn, const void *arg, int first, int last, int least);
/* The same, with the parts given: one per thread, from bound[t] to bound[t + 1]. */
void pe__parallel_parts(PeWorld *w, PeRangeFn *fn, const void *arg, const int *bound);

/* solver.c */
void pe__solve(PeWorld *w);

/* forces.c: runs once per substep, after gravity and before the solve */
void pe__apply_forces(PeWorld *w, float h);
void pe__forces_rest(PeWorld *w); /* before looking for islands to put to sleep */
void pe__forces_wake(PeWorld *w); /* after it: flags sleepers that should move */
void pe__forces_destroy(PeWorld *w, int slot);
float pe__belt_surface(const PeWorld *w, int segment, float nx, float ny);

/* sleep.c */
void pe__flag_wake(PeWorld *w, int slot);
void pe__wake_flagged(PeWorld *w);
void pe__sleep_update(PeWorld *w);

#endif
