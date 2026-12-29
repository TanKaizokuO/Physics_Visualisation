/* Any number of threads must give the same bits as one, with band mode off and on. */
#include "check.h"
#include "internal.h"

#include <math.h>
#ifndef PE_NO_THREADS
#include <pthread.h>
#endif

static PeWorld world[2];
#ifdef __SANITIZE_THREAD__ /* about 50 times slower: enough to run every code path */
enum { BODIES = 1500, STEPS = 24 };
static const int counts[] = {1, 4};
static const int bandCounts[] = {0, 6};
#else
enum { BODIES = 4000, STEPS = 240 };
static const int counts[] = {1, 2, 3, 4, 6, 16};
/* Off; a count the thread counts divide; one they mostly don't; a single band. */
static const int bandCounts[] = {0, 12, 5, 1};
#endif
#define LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef struct Job { PeWorld *w; int threads, bands; float bounce; uint64_t hash; } Job;

/* A pile with links, a drag, belts, water and an attractor, then fast hits. */
static void *scene(void *arg)
{
    Job *j = arg;
    PeWorld *w = j->w;
    uint32_t seed = 7;
    pe_init(w, 30, 40);
    int got = pe_set_threads(w, j->threads);
#ifdef PE_NO_THREADS
    CHECK(got == 1, "a build without threads gave %d", got);
#else
    CHECK(got == j->threads, "got %d threads", got);
#endif
    CHECK(pe_set_solver_bands(w, j->bands) == j->bands, "got %d bands", w->bands);
    w->materials[0].restitution = j->bounce;
    for (int i = 0; i < BODIES; i++) {
        seed = seed * 1664525 + 1013904223;
        PeBodyDef d = pe_body_def(0.3f + (float)(i % 70) * 0.42f, 0.3f + (float)(i / 70) * 0.42f,
                                  0.1f + 0.1f * (float)(seed >> 8) / 16777216.0f);
        d.vx = (float)(seed >> 28) - 8;
        pe_spawn(w, &d);
    }
    pe_set_belt(w, pe_add_segment(w, 0, 8, 10, 6, 0), 3);
    pe_add_zone(w, &(PeZone){.kind = PE_ZONE_FLUID, .x0 = 20, .x1 = 30, .y1 = 6, .drag = 1, .density = 2});
    pe_add_attractor(w, &(PeAttractor){.x = 15, .y = 30, .strength = 60, .softening = 1});
    for (int i = 0; i < 400; i += 2)
        pe_add_link(w, &(PeLinkDef){.a = pe_id_at(w, i), .b = pe_id_at(w, i + 1), .kind = PE_LINK_ROPE});
    pe_drag_begin(w, pe_id_at(w, BODIES - 1), 5, 30);
    for (int i = 0; i < STEPS; i++) {
        if (i == STEPS / 2) pe_drag_end(w), pe_explode(w, 15, 5, 6, 15);
        pe_step(w);
    }
    j->hash = pe_hash(w);
    for (int i = 0; i < w->hitCount; i++) j->hash = j->hash * 31 + w->hit[i].b;
    return NULL;
}

static void any_number_of_threads_gives_the_same_bits(void)
{
    for (int m = 0; m < LEN(bandCounts); m++) {
        for (int k = 0; k < 2; k++) {
            uint64_t first = 0;
            for (int i = 0; i < LEN(counts); i++) {
                Job j = {&world[0], counts[i], bandCounts[m], k ? 0.9f : 0.2f, 0};
                scene(&j);
                if (i == 0) first = j.hash;
                CHECK(j.hash == first, "%d bands, bounce %.1f: %d threads differ from one",
                      bandCounts[m], k ? 0.9 : 0.2, counts[i]);
            }
        }
    }
}

/* Band mode changes the order of the work, so it must change the result too: if it
 * didn't, the band code would not be running at all. */
static void band_mode_is_really_used(void)
{
    Job off = {&world[0], 1, 0, 0.2f, 0}, on = {&world[0], 1, bandCounts[1], 0.2f, 0};
    scene(&off);
    scene(&on);
    CHECK(off.hash != on.hash, "band mode gave the plain solver's bits");
}

#ifndef PE_NO_THREADS
static void two_worlds_can_step_at_once(void)
{
    for (int m = 0; m < 2; m++) {
        int bands = bandCounts[m];
        Job alone = {&world[0], 1, bands, 0.2f, 0};
        scene(&alone);
        Job a = {&world[0], 3, bands, 0.2f, 0}, b = {&world[1], 4, bands, 0.2f, 0};
        pthread_t other;
        CHECK(pthread_create(&other, NULL, scene, &a) == 0, "no thread");
        scene(&b);
        pthread_join(other, NULL);
        CHECK(a.hash == alone.hash && b.hash == alone.hash, "%d bands: worlds disturbed each other",
              bands);
    }
}
#endif

static void counts_are_limited(void)
{
    pe_init(&world[0], 10, 10);
    CHECK(pe_set_threads(&world[0], -3) == 1, "too few");
#ifdef PE_NO_THREADS
    CHECK(pe_set_threads(&world[0], 1000) == 1, "threads in a build without them");
#else
    CHECK(pe_set_threads(&world[0], 1000) == PE_MAX_THREADS, "too many");
#endif
    CHECK(pe_set_solver_bands(&world[0], -3) == 0, "too few bands");
    CHECK(pe_set_solver_bands(&world[0], 1000) == PE_MAX_BANDS, "too many bands");
    pe_init(&world[0], 10, 10);
    CHECK(world[0].bands == 0, "pe_init() must turn band mode off");
}

int main(void)
{
    RUN(any_number_of_threads_gives_the_same_bits);
    RUN(band_mode_is_really_used);
#ifndef PE_NO_THREADS
    RUN(two_worlds_can_step_at_once);
#endif
    RUN(counts_are_limited);
    return DONE();
}
