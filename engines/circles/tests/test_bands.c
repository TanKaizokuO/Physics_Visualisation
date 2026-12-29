/* Band mode (pe_set_solver_bands): the banded search must find exactly the plain
 * search's contacts, threads must not change what it finds, and every solver group must
 * keep to its own bodies. Bit-equality over whole runs is in test_threads.c. */
#include "check.h"
#include "internal.h"

#include <string.h>

#ifdef __SANITIZE_THREAD__ /* about 50 times slower: smaller scenes still run every path */
enum { LOOSE = 3000, MIXED = 800, FULL = 0 };
#else
enum { LOOSE = 10000, MIXED = 2500, FULL = 1 };
#endif

static PeWorld w;
static PeContact plain[PE_MAX_CONTACTS], banded[PE_MAX_CONTACTS];
static uint8_t plainWake[PE_MAX_BODIES];

static int by_pair(const void *x, const void *y)
{
    uint32_t a = pe__key(x), b = pe__key(y);
    return a < b ? -1 : a > b;
}

/* What pe_step() does before the search. */
static void prepare(void)
{
    int awake = 0;
    for (int i = 0; i < w.slotCount; i++)
        if ((w.flags[i] & (PE_ALIVE | PE_ASLEEP)) == PE_ALIVE) w.awake[awake++] = (uint16_t)i;
    w.awakeCount = awake;
    pe__grid_build(&w);
}

/* One search, on `threads` threads, with its wake flags cleared afterwards. */
static int search(int bands, int threads, PeContact *out, uint8_t *wake)
{
    pe_set_solver_bands(&w, bands);
    pe_set_threads(&w, threads);
    pe__threads_begin(&w);
    pe__find_contacts(&w);
    pe__threads_end(&w);
    memcpy(out, w.contact, (size_t)w.contactCount * sizeof *out);
    if (wake) memcpy(wake, w.wakeIsland, sizeof w.wakeIsland);
    memset(w.wakeIsland, 0, sizeof w.wakeIsland);
    w.wakePending = false;
    return w.contactCount;
}

/* Groups as documented in pe.h: contiguous, complete, and each contact where its
 * bodies' bands put it. */
static void check_groups(const char *what)
{
    int bands = w.bands, wrong = 0;
    CHECK(w.bandsReady, "%s: band data not ready", what);
    CHECK(w.groupStart[0] == 0 && w.groupStart[2 * bands] == w.contactCount, "%s: groups cover %d to %d of %d",
          what, w.groupStart[0], w.groupStart[2 * bands], w.contactCount);
    for (int g = 0; g < 2 * bands; g++) {
        CHECK(w.groupStart[g] <= w.groupStart[g + 1], "%s: group %d runs backwards", what, g);
        for (int i = w.groupStart[g]; i < w.groupStart[g + 1]; i++) {
            const PeContact *c = &w.contact[i];
            wrong += pe__group_of(&w, c->a, c->b) != g;
            for (int s = 0; s < 2; s++) {
                int slot = s ? c->b : c->a;
                if (w.body[slot].invMass <= 0) continue;
                int band = w.bandOf[slot];
                if (g < bands) wrong += band != g;
                else if (g < 2 * bands - 1) wrong += band != g - bands && band != g - bands + 1;
            }
        }
    }
    CHECK(wrong == 0, "%s: %d contacts in the wrong group", what, wrong);
    for (int b = 0; b < bands; b++)
        for (int n = w.bandBodyStart[b]; n < w.bandBodyStart[b + 1]; n++)
            wrong += w.bandOf[w.bandBody[n]] != b;
    CHECK(wrong == 0 && w.bandBodyStart[bands] == w.awakeCount, "%s: bodies sorted wrongly", what);
}

/* Banded and plain searches give the same contacts, bit for bit, in another order; any
 * number of threads gives the same array; sleepers to wake are the same. */
static void compare(const char *what)
{
    static const int bandCounts[] = {1, 2, 5, 12, PE_MAX_BANDS};
    prepare();
    int n = search(0, 1, plain, plainWake);
    qsort(plain, (size_t)n, sizeof *plain, by_pair);
    for (int k = 0; k < (int)(sizeof bandCounts / sizeof bandCounts[0]); k++) {
        int bands = bandCounts[k];
        static uint8_t wake[PE_MAX_BODIES];
        int m = search(bands, 1, banded, wake);
        check_groups(what);
        CHECK(memcmp(wake, plainWake, sizeof wake) == 0, "%s, %d bands: other sleepers woken", what, bands);
        CHECK(w.stats.droppedContacts == 0, "%s, %d bands: %d dropped", what, bands, w.stats.droppedContacts);
        for (int threads = 2; threads <= 6; threads += 2) {
            static PeContact again[PE_MAX_CONTACTS];
            int t = search(bands, threads, again, wake);
            CHECK(t == m && memcmp(again, banded, (size_t)m * sizeof *again) == 0,
                  "%s, %d bands: %d threads found something else", what, bands, threads);
            CHECK(memcmp(wake, plainWake, sizeof wake) == 0, "%s, %d bands, %d threads: other sleepers woken",
                  what, bands, threads);
        }
        qsort(banded, (size_t)m, sizeof *banded, by_pair);
        CHECK(n == m && memcmp(plain, banded, (size_t)n * sizeof *plain) == 0,
              "%s, %d bands: %d contacts against %d, or different ones", what, bands, m, n);
    }
    printf("  %s: %d contacts match\n", what, n);
}

static float any_radius(void) /* as many small as big ones on a log scale */
{
    return PE_MIN_RADIUS * powf(PE_MAX_RADIUS / PE_MIN_RADIUS, powf(rnd(0, 1), 3));
}

static void searches_agree(void)
{
    pe_init(&w, 60, 40);
    rng_state = 11;
    for (int i = 0; i < LOOSE; i++) put(&w, rnd(0, 60), rnd(0, 40), rnd(0.1f, 0.2f), rnd(-3, 3), rnd(-3, 3));
    compare("loose");

    /* Every size, fast and slow, many asleep, with segments: wakes, far and border pairs. */
    for (int seed = 1; seed <= 4; seed++) {
        pe_init(&w, 60, 40);
        rng_state = (uint32_t)seed * 104729;
        for (int i = 0; i < MIXED; i++) {
            float x = rnd(0, 60), y = rnd(0, 40), r = any_radius(), v = rnd(0, PE_MAX_SPEED);
            float ang = rnd(0, 6.2831f);
            put(&w, x, y, r, v * cosf(ang), v * sinf(ang));
        }
        for (int i = 0; i < 30; i++) pe_add_segment(&w, rnd(0, 60), rnd(0, 40), rnd(0, 60), rnd(0, 40), 0);
        for (int i = 0; i < w.slotCount; i++) /* adding a segment wakes everything */
            if ((i % 4 != 0) == (seed % 2 == 0)) {
                w.flags[i] |= PE_ASLEEP;
                w.body[i].invMass = w.body[i].invInertia = 0;
                w.body[i].vx = w.body[i].vy = 0;
                w.island[i] = (uint16_t)i; /* alone, so the wake flags name each sleeper */
            }
        compare("mixed");
    }

    /* Everything in one column: most bands are empty. */
    pe_init(&w, 60, 40);
    rng_state = 12;
    for (int i = 0; i < 400; i++) put(&w, rnd(30, 30.5f), rnd(0, 40), 0.1f, 0, rnd(-5, 5));
    compare("one column");
}

/* When the contact array is nearly full, the first contacts in band order are kept,
 * whatever the thread count. */
static void full_array_keeps_the_same_contacts(void)
{
    pe_init(&w, 60, 40);
    rng_state = 13;
    for (int i = 0; i < 6000; i++) put(&w, rnd(0, 60), rnd(0, 20), rnd(0.1f, 0.2f), 0, 0);
    prepare();
    int all = search(12, 1, plain, NULL);
    w.parkedCount = PE_MAX_CONTACTS - all / 2; /* pretend the back of the array is in use */
    int kept = search(12, 1, banded, NULL);
    int dropped = w.stats.droppedContacts;
    CHECK(kept == all / 2 && dropped == all - all / 2, "kept %d and dropped %d of %d", kept, dropped, all);
    check_groups("full");
    static PeContact again[PE_MAX_CONTACTS];
    for (int threads = 2; threads <= 6; threads += 2) {
        int t = search(12, threads, again, NULL);
        CHECK(t == kept && w.stats.droppedContacts == dropped &&
                  memcmp(again, banded, (size_t)kept * sizeof *again) == 0,
              "%d threads kept other contacts", threads);
    }
    w.parkedCount = 0;
}

/* After a step, every group's colours keep to themselves and every contact is in
 * exactly one batch. Sleeping is off, so nothing reorders the contacts after the solve. */
static void check_batches(const char *what)
{
    static int seen[PE_SLOTS], used[PE_MAX_CONTACTS];
    static uint8_t batchOwner[PE_MAX_BATCHES];
    memset(seen, 0, sizeof seen);
    memset(used, 0, sizeof used);
    memset(batchOwner, 0, sizeof batchOwner);
    int shared = 0, wrong = 0, total = 0, mark = 0;
    for (int g = 0; g < 2 * w.bands; g++) {
        const int *start = w.groupColorStart[g];
        CHECK(start[PE_COLORS + 1] <= PE_MAX_BATCHES, "%s: group %d ends past the batches", what, g);
        for (int c = 0; c <= PE_COLORS; c++) {
            CHECK(start[c] <= start[c + 1], "%s: group %d colour %d is not one run", what, g, c);
            mark++;
            for (int n = start[c]; n < start[c + 1]; n++) {
                wrong += batchOwner[n] != 0;
                batchOwner[n] = 1;
                const PeBatch *b = &w.batch[n];
                for (int i = 0; i < PE_LANES; i++) {
                    if (b->contact[i] < 0) {
                        wrong += w.body[b->a[i]].invMass > 0 || w.body[b->b[i]].invMass > 0;
                        continue;
                    }
                    int k = b->contact[i];
                    const PeContact *x = &w.contact[k];
                    used[k]++;
                    total++;
                    wrong += k < w.groupStart[g] || k >= w.groupStart[g + 1];
                    wrong += x->a != b->a[i] || x->b != b->b[i] || x->jn != b->jn[i] || x->jt != b->jt[i];
                    if (c == PE_COLORS) continue; /* leftovers may share */
                    int side[2] = {b->a[i], b->b[i]};
                    for (int s = 0; s < 2; s++) {
                        if (w.body[side[s]].invMass <= 0) continue;
                        shared += seen[side[s]] == mark;
                        seen[side[s]] = mark;
                    }
                }
            }
        }
    }
    for (int i = 0; i < w.contactCount; i++) wrong += used[i] != 1;
    CHECK(shared == 0, "%s: %d bodies appear twice in a colour of a group", what, shared);
    CHECK(wrong == 0 && total == w.contactCount, "%s: %d wrong, %d of %d contacts", what, wrong, total,
          w.contactCount);
}

static void pour(int n, float width, float height)
{
    CHECK(pe_init(&w, width, height), "world too big");
    w.sleeping = false;
    rng_state = 42;
    int cols = (int)(width / 0.42f);
    for (int i = 0; i < n; i++)
        put(&w, 0.21f + (float)(i % cols) * 0.42f + rnd(-0.01f, 0.01f), 0.21f + (float)(i / cols) * 0.42f,
            rnd(0.1f, 0.2f), 0, 0);
}

static void groups_keep_to_their_bodies(void)
{
    pour(3000, 30, 60);
    pe_set_solver_bands(&w, 12);
    pe_set_threads(&w, 4);
    for (int i = 0; i < 8; i++) {
        for (int s = 0; s < 15; s++) pe_step(&w);
        check_groups("pile");
        check_batches("pile");
    }
    if (!FULL) return;
    pour(PE_MAX_BODIES, 75, 78);
    pe_set_solver_bands(&w, PE_MAX_BANDS);
    pe_set_threads(&w, 6);
    for (int i = 0; i < w.slotCount; i++) w.body[i].vx = rnd(-20, 20), w.body[i].vy = rnd(-20, 20);
    int dropped = 0;
    for (int s = 0; s < 30; s++) pe_step(&w), dropped += w.stats.droppedContacts;
    CHECK(dropped == 0, "full world: %d contacts dropped", dropped);
    check_groups("full world");
    check_batches("full world");
}

/* A busy scene in band mode: SIMD against scalar lanes, and colours solved back to
 * front, must give the same bits. */
static uint64_t busy_scene(bool scalar, bool reverse, int threads)
{
    pour(1500, 14, 40);
    pe_set_solver_bands(&w, 6);
    pe_set_threads(&w, threads);
    w.scalarSolve = scalar;
    w.reverseSolve = reverse;
    w.sleeping = true;
    pe_add_segment(&w, 0, 6, 5, 3, 0);
    pe_add_segment(&w, 14, 6, 9, 3, 0);
    for (int i = 0; i < 200; i += 2)
        pe_add_link(&w, &(PeLinkDef){.a = pe_id_at(&w, i), .b = pe_id_at(&w, i + 1), .kind = PE_LINK_ROPE});
    pe_drag_begin(&w, pe_id_at(&w, 700), 7, 20);
    for (int s = 0; s < 300; s++) pe_step(&w);
    pe_drag_end(&w);
    w.materials[0].restitution = 0.9f;
    for (int i = 0; i < 20; i++) {
        put(&w, rnd(1, 13), 30 + rnd(0, 5), 0.15f, 0, -25);
        for (int s = 0; s < 10; s++) pe_step(&w);
    }
    return pe_hash(&w);
}

static void order_and_simd_do_not_matter(void)
{
    uint64_t h = busy_scene(false, false, 1);
    CHECK(busy_scene(true, false, 1) == h, "scalar lanes changed the result");
    CHECK(busy_scene(false, true, 1) == h, "reversing the batches changed the result");
    CHECK(busy_scene(false, true, 3) == h, "reversed on 3 threads changed the result");
}

/* Switching band mode off returns to the plain solver exactly. */
static void off_means_the_plain_solver(void)
{
    pour(1200, 14, 40);
    for (int s = 0; s < 120; s++) pe_step(&w);
    uint64_t plainHash = pe_hash(&w);
    pour(1200, 14, 40);
    pe_set_solver_bands(&w, 7);
    pe_set_solver_bands(&w, 0);
    for (int s = 0; s < 120; s++) pe_step(&w);
    CHECK(pe_hash(&w) == plainHash, "band mode switched off still changed the result");
    pour(1200, 14, 40);
    pe_set_solver_bands(&w, 7);
    for (int s = 0; s < 60; s++) pe_step(&w);
    pe_set_solver_bands(&w, 0);
    for (int s = 0; s < 60; s++) pe_step(&w);
    CHECK(w.colorStart[PE_COLORS + 1] > 0 && !w.bandsReady, "the plain solver did not take over");
}

int main(void)
{
    RUN(searches_agree);
    RUN(full_array_keeps_the_same_contacts);
    RUN(groups_keep_to_their_bodies);
    RUN(order_and_simd_do_not_matter);
    RUN(off_means_the_plain_solver);
    return DONE();
}
