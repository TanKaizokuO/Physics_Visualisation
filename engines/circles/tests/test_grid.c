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
/* ---- every size, speed and sleep state at once ---- */

static float any_radius(void) /* as many small as big ones on a log scale */
{
    return PE_MIN_RADIUS * powf(PE_MAX_RADIUS / PE_MIN_RADIUS, powf(rnd(0, 1), 3));
}
static void put_asleep(float x, float y, float r)
{
    int slot = (int)(put(&w, x, y, r, 0, 0) & 0xFFFF);
    w.flags[slot] |= PE_ASLEEP;
    w.body[slot].invMass = w.body[slot].invInertia = 0;
}
/* Straight from the definition, in double and without any engine code: circles
 * whose paths cross need a contact, circles that stay apart must not have one. */
static void check_paths(const char *what)
{
    static uint8_t has[PE_MAX_BODIES];
    int crossing = 0, far = 0, missed = 0, invented = 0;
    for (int i = 0; i < w.slotCount; i++) {
        const PeBody *a = &w.body[i];
        for (int j = 0; j < w.slotCount; j++) has[j] = 0;
        for (int c = 0; c < w.contactCount; c++)
            if (w.contact[c].a == i) has[w.contact[c].b] = 1;
        for (int j = i + 1; j < w.slotCount; j++) {
            const PeBody *b = &w.body[j];
            if (w.flags[i] & w.flags[j] & PE_ASLEEP) continue;
            double dx = (double)b->x - (double)a->x, dy = (double)b->y - (double)a->y;
            double ux = ((double)b->vx - (double)a->vx) / 60, uy = ((double)b->vy - (double)a->vy) / 60;
            double u2 = ux * ux + uy * uy, t = u2 > 0 ? -(dx * ux + dy * uy) / u2 : 0;
            t = fmin(fmax(t, 0), 1);
            double nearest = hypot(dx + t * ux, dy + t * uy), rs = (double)a->radius + (double)b->radius;
            if (nearest < rs - 1e-4) {
                crossing++;
                far += fmax(fabs(dx), fabs(dy)) > rs + (double)PE_PAIR_REACH + 0.02;
                missed += !has[j];
            } else if (nearest > rs + (double)PE_SKIN) {
                invented += has[j];
            }
        }
    }
    CHECK(missed == 0 && invented == 0, "%s: %d missed, %d invented", what, missed, invented);
    printf("  %s: %d crossing paths found, %d of them from afar\n", what, crossing, far);
}
static void mixed_scenes(void)
{
    for (int seed = 1; seed <= 12; seed++) {
        pe_init(&w, 60, 40);
        rng_state = (uint32_t)seed * 104729;
        float top = seed % 3 == 0 ? PE_MAX_SPEED : seed % 3 == 1 ? 8 : 1;
        for (int i = 0; i < 1800; i++) {
            float x = rnd(0, 60), y = rnd(0, 40), r = any_radius(), v = rnd(0, top), ang = rnd(0, 6.2831f);
            if (seed % 4 >= 2 && rnd(0, 1) < (seed % 4 == 2 ? 0.5f : 0.95f)) put_asleep(x, y, r);
            else put(&w, x, y, r, v * cosf(ang), v * sinf(ang));
        }
        for (int i = 0; i < 40; i++)
            pe_add_segment(&w, rnd(0, 60), rnd(0, 40), rnd(0, 60), rnd(0, 40), 0);
        for (int i = 0; i < w.slotCount; i++) /* adding a segment wakes everything */
            if (w.body[i].vx == 0 && w.body[i].vy == 0) {
                w.flags[i] |= PE_ASLEEP;
                w.body[i].invMass = w.body[i].invInertia = 0;
            }
        compare("mixed");
        check_paths("mixed");
    }
}
static void fast_crowds(void)
{
    for (int seed = 1; seed <= 6; seed++) { /* one level each, or all together */
        static const float lo[] = {0.05f, 0.21f, 0.46f, 1.01f, 0.05f, 0.1f};
        static const float hi[] = {0.2f, 0.45f, 1.0f, 2.0f, 2.0f, 0.1f};
        static const int count[] = {4000, 2500, 800, 300, 800, 4000};
        pe_init(&w, 60, 40);
        rng_state = (uint32_t)seed * 31337;
        for (int i = 0; i < count[seed - 1]; i++) {
            float ang = rnd(0, 6.2831f), v = i % 3 ? PE_MAX_SPEED : rnd(0, 8);
            put(&w, rnd(0, 60), rnd(0, 40), rnd(lo[seed - 1], hi[seed - 1]), v * cosf(ang), v * sinf(ang));
        }
        compare("fast crowd");
        check_paths("fast crowd");
    }
}
/* Circles on, just below and just above the borders of each level, closing fast. */
static void on_borders_of_every_level(void)
{
    static const float radius[] = {0.05f, 0.2f, 0.45f, 1, 2};
    static const float speed[] = {0, 6, 13, 30};
    for (int n = 0; n < 5; n++) {
        for (int k = 0; k < 4; k++) {
            pe_init(&w, 60, 40);
            float cell = w.level[n == 0 ? 0 : n - 1].cell, v = speed[k];
            for (int i = 0; (float)i * cell < 60; i++)
                for (int j = 0; (float)j * cell < 40 && w.bodyCount < 3000; j++) {
                    float x = (float)i * cell, y = (float)j * cell;
                    int side = (i + j) % 3;
                    if (side) x = nextafterf(x, side == 1 ? 0 : 99), y = nextafterf(y, side == 1 ? 0 : 99);
                    if ((i + 2 * j) % 5 == 0) put_asleep(x, y, radius[n]);
                    else put(&w, x, y, j % 4 == 1 ? 0.07f : radius[n], i / 2 % 2 ? v : -v, 0);
                }
            compare("borders");
            check_paths("borders");
        }
    }
}
static void every_legal_world_fits_its_levels(void)
{
    int worst = 0;
    for (int rows = 1; rows <= PE_MAX_CELLS; rows += 1 + rows / 200) {
        w.height = PE_CELL * ((float)rows - 0.5f);
        w.width = PE_CELL * ((float)(PE_MAX_CELLS / rows) - 0.5f);
        CHECK(pe__grid_init(&w), "%d rows refused", rows);
        const PeGridLevel *g = &w.level[PE_GRID_LEVELS - 1];
        int cells = g->first + g->cols * g->rows;
        if (cells > worst) worst = cells;
    }
    printf("  most cells %d of %d\n", worst, PE_GRID_CELLS);
}

static void queries_match_brute_force_in_every_size(void)
{
    static PeId out[PE_MAX_BODIES];
    pe_init(&w, 60, 40);
    rng_state = 1313;
    for (int i = 0; i < 2000; i++) put(&w, rnd(0, 60), rnd(0, 40), any_radius(), 0, 0);
    int hits = 0;
    for (int k = 0; k < 1500; k++) {
        float x = rnd(-3, 63), y = rnd(-3, 43), r = k % 4 ? rnd(0, 4) : 0;
        static uint8_t in[PE_MAX_BODIES];
        int count = 0, wrong = 0;
        PeId pick = 0;
        float pickD = INFINITY;
        for (int i = 0; i < w.slotCount; i++) {
            float dx = w.body[i].x - x, dy = w.body[i].y - y, s = r + w.body[i].radius;
            in[i] = dx * dx + dy * dy <= s * s;
            count += in[i];
            if (hypotf(dx, dy) <= w.body[i].radius && hypotf(dx, dy) < pickD)
                pickD = hypotf(dx, dy), pick = pe_id_at(&w, i);
        }
        int n = pe_query_circle(&w, x, y, r, out, PE_MAX_BODIES);
        for (int i = 0; i < n; i++) wrong += !in[out[i] & 0xFFFF], in[out[i] & 0xFFFF] = 0;
        CHECK(n == count && wrong == 0, "query %d: %d of %d, %d wrong", k, n, count, wrong);
        CHECK(pe_pick(&w, x, y) == pick, "pick %d", k);

        float x1 = k % 5 ? rnd(0, 60) : x, y1 = k % 7 ? rnd(0, 40) : y;
        double best = 2;
        for (int i = 0; i < w.slotCount; i++) {
            double px = (double)(x - w.body[i].x), py = (double)(y - w.body[i].y);
            double dx = (double)(x1 - x), dy = (double)(y1 - y), rr = (double)w.body[i].radius;
            double qa = dx * dx + dy * dy, qb = px * dx + py * dy, qc = px * px + py * py - rr * rr;
            double disc = qb * qb - qa * qc;
            if (qa == 0 || qc < 0 || qb >= 0 || disc < 0) continue;
            best = fmin(best, (-qb - sqrt(disc)) / qa);
        }
        PeRayHit h;
        bool hit = pe_raycast(&w, x, y, x1, y1, &h);
        CHECK(hit == (best <= 1), "ray %d: hit %d, best %f", k, hit, best);
        if (hit) NEAR(h.fraction, best, 1e-3);
        hits += hit;
    }
    printf("  %d of 1500 rays hit\n", hits);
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
    RUN(mixed_scenes);
    RUN(fast_crowds);
    RUN(on_borders_of_every_level);
    RUN(every_legal_world_fits_its_levels);
    RUN(queries_match_brute_force_in_every_size);
    RUN(overflow_is_counted_not_fatal);
    return DONE();
}
