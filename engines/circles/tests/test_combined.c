/* Features that were built apart, used together. */
#include "check.h"
#include "internal.h"

#include <math.h>

static PeWorld w;

static void run(int steps)
{
    while (steps--) pe_step(&w);
}

static void big_circle_floats(void)
{
    pe_init(&w, 20, 20);
    w.materials[0].density = 1;
    pe_add_zone(&w, &(PeZone){.kind = PE_ZONE_FLUID, .x1 = 20, .y1 = 10, .drag = 2, .density = 2});
    put(&w, 10, 12, PE_MAX_RADIUS, 0, 0);
    run(1200);
    NEAR(w.body[0].y, 10, 0.01); /* half the density: half under */
}

static void big_circle_rides_a_belt(void)
{
    pe_init(&w, 60, 20);
    w.angularDamping = w.linearDamping = 0;
    pe_set_belt(&w, pe_add_segment(&w, 0, 5, 60, 5, 0), 3);
    put(&w, 6, 5 + PE_MAX_RADIUS, PE_MAX_RADIUS, 0, 0);
    run(300);
    NEAR(w.body[0].vx, 1, 0.01); /* rolls without slipping: a third of the belt speed */
    NEAR(w.body[0].y, 5 + PE_MAX_RADIUS, 0.005);
}

/* Every size and force at once, with hits at up to 60 m/s. */
static uint64_t everything(int threads, bool scalar)
{
    pe_init(&w, 40, 40);
    pe_set_threads(&w, threads);
    w.scalarSolve = scalar;
    pe_add_zone(&w, &(PeZone){.kind = PE_ZONE_FLUID, .x1 = 20, .y1 = 8, .drag = 1, .density = 1.3f});
    pe_add_zone(&w, &(PeZone){.kind = PE_ZONE_WIND, .x0 = 30, .x1 = 40, .y1 = 30, .vy = 12, .drag = 2});
    pe_set_belt(&w, pe_add_segment(&w, 20, 8, 38, 10, 0), 5);
    uint32_t seed = 5;
    for (int i = 0; i < 2500; i++) {
        seed = seed * 1664525 + 1013904223;
        float t = (float)(seed >> 8) / 16777216.0f;
        put(&w, 0.3f + (float)(i % 90) * 0.42f, 12 + (float)(i / 90) * 0.42f, 0.05f + 0.15f * t, 0, 0);
    }
    PeId big[4];
    for (int i = 0; i < 4; i++) big[i] = put(&w, 5 + (float)i * 9, 33, 0.5f + 0.5f * (float)i, 0, -30);
    pe_set_motor(&w, big[1], 8, 200);
    pe_add_attractor(&w, &(PeAttractor){.strength = 30, .softening = 2, .body = big[2]});
    pe_add_link(&w, &(PeLinkDef){.a = big[0], .b = big[1], .kind = PE_LINK_ROPE});
    for (int i = 0; i < 300; i++) {
        if (i % 20 == 0) put(&w, 20, 38, 0.2f, 0, -30), put(&w, 20, 26, 0.05f, 0, 30);
        pe_step(&w);
    }
    int bad = 0;
    for (int i = 0; i < w.slotCount; i++) {
        const PeBody *b = &w.body[i];
        bad += !(b->x > 0 && b->x < 40 && b->y > 0 && b->y < 40 && isfinite(b->vx + b->vy + b->spin));
    }
    CHECK(bad == 0, "%d circles outside or not finite", bad);
    CHECK(w.stats.droppedContacts == 0, "%d dropped", w.stats.droppedContacts);
    return pe_hash(&w);
}

static void all_ways_to_solve_agree(void)
{
    uint64_t h = everything(1, false);
    CHECK(everything(1, true) == h, "scalar differs");
    CHECK(everything(4, false) == h, "4 threads differ");
}

int main(void)
{
    RUN(big_circle_floats);
    RUN(big_circle_rides_a_belt);
    RUN(all_ways_to_solve_agree);
    return DONE();
}
