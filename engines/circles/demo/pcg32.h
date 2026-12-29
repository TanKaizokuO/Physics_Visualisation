/* pcg32.h: the scenes' random numbers. A small PCG32 (M. O'Neill, pcg-random.org) with
 * integer arithmetic only, so one seed builds the same scene with every compiler and in
 * WebAssembly. Nothing in engines/ may include files from outside engines/circles, so this
 * is the algorithm written out again under its own names, not a copy of a shared header. */
#ifndef PE_DEMO_PCG32_H
#define PE_DEMO_PCG32_H

#include <stdint.h>

typedef struct Pcg32 {
    uint64_t state;
    uint64_t inc; /* odd; picks one of 2^63 streams */
} Pcg32;

static inline uint32_t pcg32_next(Pcg32 *r)
{
    uint64_t old = r->state;
    r->state = old * 6364136223846793005ULL + r->inc;
    uint32_t xorshifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    uint32_t rot = (uint32_t)(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}

static inline void pcg32_seed(Pcg32 *r, uint64_t seed)
{
    r->state = 0u;
    r->inc = (seed << 1u) | 1u;
    pcg32_next(r);
    r->state += 0x853c49e6748fea9bULL ^ seed;
    pcg32_next(r);
}

/* Uniform in [0, 1), from the top 24 bits, which a float holds exactly. */
static inline float pcg32_float(Pcg32 *r)
{
    return (float)(pcg32_next(r) >> 8) * (1.0f / 16777216.0f);
}

/* Uniform in [lo, hi). */
static inline float pcg32_range(Pcg32 *r, float lo, float hi)
{
    return lo + (hi - lo) * pcg32_float(r);
}

/* Uniform integer in [0, n), n > 0. The modulo bias is below 1e-8 for small n. */
static inline int pcg32_below(Pcg32 *r, int n)
{
    return (int)(pcg32_next(r) % (uint32_t)n);
}

#endif
