#include "check.h"

static PeWorld w, w2;

static void free_fall_matches_discrete_formula(void)
{
    pe_init(&w, 60, 40);
    PeId id = put(&w, 10, 35, 0.15f, 3, 2);
    int steps = 60, n = steps * w.substeps;
    for (int i = 0; i < steps; i++) pe_step(&w);
    double h = 1.0 / 60 / w.substeps, g = -9.81;
    const PeBody *b = pe_get(&w, id);
    NEAR(b->x, 10 + 3 * n * h, 1e-3);
    NEAR(b->y, 35 + 2 * n * h + g * h * h * n * (n + 1) / 2, 1e-3);
    NEAR(b->vy, 2 + g * n * h, 1e-3);
}

static void fill(PeWorld *p)
{
    pe_init(p, 60, 40);
    rng_state = 7;
    for (int i = 0; i < 2000; i++)
        put(p, rnd(1, 59), rnd(1, 39), rnd(0.1f, 0.2f), rnd(-5, 5), rnd(-5, 5));
}

static void runs_are_bit_identical(void)
{
    fill(&w);
    fill(&w2);
    for (int i = 0; i < 300; i++) {
        pe_step(&w);
        pe_step(&w2);
    }
    CHECK(pe_hash(&w) == pe_hash(&w2), "hashes differ");
}

static void walls_hold_at_top_speed(void)
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    rng_state = 3;
    for (int i = 0; i < 200; i++) {
        float a = rnd(0, 6.2831f);
        put(&w, rnd(1, 59), rnd(1, 39), 0.1f, 30 * cosf(a), 30 * sinf(a));
    }
    for (int s = 0; s < 600; s++) {
        pe_step(&w);
        for (int i = 0; i < w.slotCount; i++) {
            const PeBody *b = &w.body[i];
            CHECK(b->x > 0.09f && b->x < 59.91f && b->y > 0.09f && b->y < 39.91f,
                  "step %d body %d at %f %f", s, i, (double)b->x, (double)b->y);
        }
        if (failures) return;
    }
}

static void stale_handles_are_rejected(void)
{
    pe_init(&w, 60, 40);
    PeId a = put(&w, 5, 5, 0.1f, 0, 0), b = put(&w, 9, 5, 0.1f, 0, 0);
    CHECK(pe_destroy(&w, a), "destroy");
    CHECK(!pe_destroy(&w, a), "second destroy must fail");
    CHECK(pe_get(&w, a) == NULL, "stale handle");
    PeId c = put(&w, 7, 5, 0.1f, 0, 0);
    CHECK((c & 0xFFFF) == (a & 0xFFFF) && c != a, "slot reused under a new handle");
    CHECK(pe_get(&w, a) == NULL && pe_get(&w, b) && pe_get(&w, c), "only live handles work");
    CHECK(pe_get(&w, 0) == NULL && pe_get(&w, 0xFFFFFFFF) == NULL, "bad handles");
    NEAR(w.bodyCount, 2, 0);
}

static void capacity_and_limits(void)
{
    pe_init(&w, 60, 40);
    for (int i = 0; i < PE_MAX_BODIES; i++) CHECK(put(&w, 1, 1, 0.1f, 0, 0), "body %d", i);
    CHECK(put(&w, 1, 1, 0.1f, 0, 0) == 0, "full world must refuse");
    CHECK(!pe_init(&w, 5000, 5000), "too many cells must refuse");
    CHECK(!pe_init(&w, 0, 10), "empty box must refuse");
    pe_init(&w, 60, 40);
    NEAR(pe_get(&w, put(&w, 5, 5, 9, 0, 0))->radius, PE_MAX_RADIUS, 0);
}

static void materials_set_mass(void)
{
    pe_init(&w, 60, 40);
    int steel = pe_add_material(&w, (PeMaterial){0.4f, 0.1f, 7.8f});
    PeBodyDef d = pe_body_def(5, 5, 0.2f);
    d.material = (uint8_t)steel;
    NEAR(pe_mass(&w, pe_spawn(&w, &d)), 7.8 * 3.14159265 * 0.04, 1e-4);
}

int main(void)
{
    RUN(free_fall_matches_discrete_formula);
    RUN(runs_are_bit_identical);
    RUN(walls_hold_at_top_speed);
    RUN(stale_handles_are_rejected);
    RUN(capacity_and_limits);
    RUN(materials_set_mass);
    return DONE();
}
