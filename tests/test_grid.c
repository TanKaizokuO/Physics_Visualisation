/* The grid must find exactly the contacts that checking every pair finds. */
#include "check.h"
#include "internal.h"

static PeWorld w;
static uint32_t want[PE_MAX_CONTACTS], got[PE_MAX_CONTACTS];

static int cmp(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}
static int keys(uint32_t *out)
{
    for (int i = 0; i < w.contactCount; i++) out[i] = pe__key(&w.contact[i]);
    qsort(out, (size_t)w.contactCount, sizeof *out, cmp);
    return w.contactCount;
}
static void compare(const char *what)
{
    int awake = 0;
    for (int i = 0; i < w.slotCount; i++)
        if ((w.flags[i] & (PE_ALIVE | PE_ASLEEP)) == PE_ALIVE) w.awake[awake++] = (uint16_t)i;
    w.awakeCount = awake;
    pe__grid_build(&w);
    pe__find_contacts_brute(&w);
    int n = keys(want);
    pe__find_contacts(&w);
    int m = keys(got);
    CHECK(n == m && w.stats.droppedContacts == 0, "%s: brute %d, grid %d", what, n, m);
    int bad = 0;
    for (int i = 0; i < n && i < m; i++) bad += want[i] != got[i];
    CHECK(bad == 0, "%s: %d pairs differ", what, bad);
    for (int i = 1; i < m; i++) CHECK(got[i] != got[i - 1], "%s: duplicate pair", what);
    printf("  %s: %d contacts match\n", what, m);
}

static void random_scenes(void)
{
    for (int seed = 1; seed <= 5; seed++) {
        pe_init(&w, 60, 40);
        rng_state = (uint32_t)seed * 7919;
        float v = (float)seed * 6 - 6;
        for (int i = 0; i < 10000; i++)
            put(&w, rnd(0, 60), rnd(0, 40), rnd(0.1f, 0.2f), rnd(-v, v), rnd(-v, v));
        compare("random");
    }
}
static void on_cell_borders(void)
{
    pe_init(&w, 60, 40);
    for (int i = 0; i < 90; i++)
        for (int j = 0; j < 60; j++)
            put(&w, (float)i * PE_CELL, (float)j * PE_CELL, 0.2f, i % 2 ? 9 : -9, j % 2 ? 9 : -9);
    compare("cell borders");
}
static void one_dense_cell(void)
{
    pe_init(&w, 60, 40);
    rng_state = 77;
    for (int i = 0; i < 300; i++) put(&w, rnd(5, 5.6f), rnd(5, 5.6f), 0.1f, 0, 0);
    compare("dense cell");
}
static void thin_worlds(void)
{
    pe_init(&w, 0.5f, 100);
    rng_state = 78;
    for (int i = 0; i < 500; i++) put(&w, rnd(0, 0.5f), rnd(0, 100), 0.15f, 0, 0);
    compare("one column");
    pe_init(&w, 100, 0.5f);
    for (int i = 0; i < 500; i++) put(&w, rnd(0, 100), rnd(0, 0.5f), 0.15f, 0, 0);
    compare("one row");
}
static void overflow_is_counted_not_fatal(void)
{
    pe_init(&w, 60, 40);
    for (int i = 0; i < 600; i++) put(&w, 5, 5, 0.1f, 0, 0);
    pe_step(&w);
    CHECK(w.stats.droppedContacts > 0, "expected drops");
    CHECK(w.stats.contacts == PE_MAX_CONTACTS, "array should be full");
}

int main(void)
{
    RUN(random_scenes);
    RUN(on_cell_borders);
    RUN(one_dense_cell);
    RUN(thin_worlds);
    RUN(overflow_is_counted_not_fatal);
    return DONE();
}
