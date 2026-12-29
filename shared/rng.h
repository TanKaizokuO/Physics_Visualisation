/* rng.h: one small seeded random generator (PCG32) for every demo and scene.
 * Integer arithmetic only, so the same seed gives the same numbers on every
 * platform, natively and in WebAssembly. */
#ifndef DEMO_RNG_H
#define DEMO_RNG_H

#include <stdint.h>

typedef struct Rng {
    uint64_t state;
    uint64_t inc;
} Rng;

static inline uint32_t rng_u32(Rng *r)
{
    uint64_t old = r->state;
    r->state = old * 6364136223846793005ULL + r->inc;
    uint32_t xorshifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    uint32_t rot = (uint32_t)(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}

static inline void rng_seed(Rng *r, uint64_t seed)
{
    r->state = 0u;
    r->inc = (seed << 1u) | 1u;
    rng_u32(r);
    r->state += 0x853c49e6748fea9bULL ^ seed;
    rng_u32(r);
}

/* Uniform in [0, 1), from the top 24 bits: exact in a float. */
static inline float rng_float(Rng *r)
{
    return (float)(rng_u32(r) >> 8) * (1.0f / 16777216.0f);
}

/* Uniform in [lo, hi). */
static inline float rng_range(Rng *r, float lo, float hi)
{
    return lo + (hi - lo) * rng_float(r);
}

/* Uniform integer in [lo, hi], inclusive. Slight bias is fine for scenes. */
static inline int rng_int(Rng *r, int lo, int hi)
{
    uint32_t span = (uint32_t)(hi - lo) + 1u;
    return lo + (int)(rng_u32(r) % span);
}

#endif /* DEMO_RNG_H */
