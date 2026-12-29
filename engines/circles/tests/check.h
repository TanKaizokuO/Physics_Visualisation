/* Minimal test helpers: failures print and are counted, the run carries on. */
#ifndef CHECK_H
#define CHECK_H
#include "pe.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int failures;
#define CHECK(cond, ...)                                             \
    do {                                                             \
        if (!(cond)) {                                               \
            failures++;                                              \
            printf("  FAIL %s:%d %s: ", __FILE__, __LINE__, #cond);  \
            printf(__VA_ARGS__);                                     \
            printf("\n");                                            \
        }                                                            \
    } while (0)
#define NEAR(got, want, tol)                                                     \
    CHECK(fabs((double)(got) - (double)(want)) <= (tol), "got %.6f, want %.6f +- %g", \
          (double)(got), (double)(want), (double)(tol))
#define RUN(test)                 \
    do {                          \
        printf("%s\n", #test);    \
        test();                   \
    } while (0)
#define DONE() (printf(failures ? "%d FAILED\n" : "all passed\n", failures), failures ? 1 : 0)

static uint32_t rng_state = 1;
static inline float rnd(float lo, float hi)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return lo + (hi - lo) * (float)(rng_state >> 8) / 16777216.0f;
}
static inline PeId put(PeWorld *w, float x, float y, float r, float vx, float vy)
{
    PeBodyDef d = pe_body_def(x, y, r);
    d.vx = vx;
    d.vy = vy;
    return pe_spawn(w, &d);
}
#endif
