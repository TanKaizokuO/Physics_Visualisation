/* Deep piles must settle, stay put, sleep, and wake whenever they should. */
#include "check.h"
#include "internal.h"

static PeWorld w;

static float worst_overlap(void)
{
    float worst = 0;
    for (int i = 0; i < w.contactCount; i++) {
        const PeContact *c = &w.contact[i];
        const PeBody *A = &w.body[c->a], *B = &w.body[c->b];
        worst = fmaxf(worst, -((B->x - A->x) * c->nx + (B->y - A->y) * c->ny + c->k));
    }
    return worst;
}
static float rms_speed(void)
{
    double s = 0;
    for (int i = 0; i < w.slotCount; i++)
        s += (double)(w.body[i].vx * w.body[i].vx + w.body[i].vy * w.body[i].vy);
    return (float)sqrt(s / w.bodyCount);
}
static void drop(int n, float width, bool sleeping)
{
    pe_init(&w, width, 40);
    w.sleeping = sleeping;
    rng_state = 42;
    int cols = (int)(width / 0.42f);
    for (int i = 0; i < n; i++)
        put(&w, 0.21f + (float)(i % cols) * 0.42f + rnd(-0.01f, 0.01f),
            0.21f + (float)(i / cols) * 0.42f, rnd(0.1f, 0.2f), 0, 0);
}
static void run(int steps)
{
    while (steps--) pe_step(&w);
}

static void thousand_circles_settle(void)
{
    drop(1000, 12, false);
    run(600);
    float o = worst_overlap(), v = rms_speed();
    printf("  worst overlap %.2f mm, rms speed %.4f m/s, %d contacts\n", (double)o * 1e3, (double)v,
           w.contactCount);
    CHECK(o < 0.05f * PE_MIN_RADIUS, "overlap %f", (double)o);
    CHECK(v < 0.02f, "speed %f", (double)v);
}

static void energy_stays_bounded(void)
{
    /* Separating overlapped circles lifts them a little, so allow a small total
     * rise while a pile forms. Without gravity nothing may add energy at all. */
    drop(1000, 12, false);
    double last = pe_energy(&w), start = last, rise = 0;
    for (int i = 0; i < 600; i++) {
        pe_step(&w);
        double e = pe_energy(&w);
        rise += fmax(e - last, 0);
        last = e;
    }
    printf("  total rise while settling %.2f%%\n", 100 * rise / start);
    CHECK(rise < 0.05 * start, "rise %f of %f", rise, start);

    drop(1000, 12, false);
    w.gravityY = 0;
    for (int i = 0; i < w.slotCount; i++) w.body[i].vx = rnd(-5, 5), w.body[i].vy = rnd(-5, 5);
    last = start = pe_energy(&w);
    for (int i = 0; i < 600; i++) {
        pe_step(&w);
        double e = pe_energy(&w);
        CHECK(e <= last + 1e-6 * start, "step %d: %f -> %f", i, last, e);
        last = e;
    }
}

static void tall_column_stands(void)
{
    pe_init(&w, 0.4f, 20);
    w.sleeping = false;
    for (int i = 0; i < 40; i++) put(&w, 0.2f, 0.2f + 0.4f * (float)i, 0.2f, 0, 0);
    run(600);
    CHECK(rms_speed() < 0.02f, "speed %f", (double)rms_speed());
    NEAR(w.body[39].y, 0.2 + 0.4 * 39, 40 * 0.002); /* 2 mm per contact */
}

static void pile_sleeps_and_costs_nothing(void)
{
    drop(1000, 12, true);
    int steps = 0;
    while (w.awakeCount > 0 && steps < 3000) run(1), steps++;
    printf("  asleep after %d steps\n", steps);
    CHECK(w.awakeCount == 0, "%d still awake", w.awakeCount);
    uint64_t h = pe_hash(&w);
    run(100);
    CHECK(pe_hash(&w) == h, "sleeping pile moved");
    NEAR(w.stats.contacts, 0, 0);
}

static void waking_does_not_jolt(void)
{
    CHECK(w.awakeCount == 0, "needs the sleeping pile");
    pe_wake_all(&w);
    CHECK(w.awakeCount == 1000 && w.parkedCount == 0, "all awake");
    float worst = 0;
    for (int i = 0; i < 60; i++) run(1), worst = fmaxf(worst, rms_speed());
    printf("  worst rms speed after waking %.4f m/s\n", (double)worst);
    CHECK(worst < 0.02f, "jolt %f", (double)worst);
}

static void hit_wakes_and_gentle_touch_does_not(void)
{
    drop(300, 12, true);
    for (int i = 0; i < 3000 && w.awakeCount; i++) run(1);
    CHECK(w.awakeCount == 0, "%d awake", w.awakeCount);
    float top = 0, tx = 6;
    for (int i = 0; i < w.slotCount; i++)
        if (w.body[i].y > top && fabsf(w.body[i].x - 6) < 3) top = w.body[i].y, tx = w.body[i].x;
    PeId ball = put(&w, tx, top + 0.4f, 0.1f, 0, 0);
    pe_set_velocity(&w, ball, 0, -0.2f);
    w.gravityY = w.lastGravityY = 0; /* a slow push with no weight, and no wake-up for it */
    run(1);
    CHECK(w.awakeCount == 1, "gentle approach woke %d", w.awakeCount);
    w.gravityY = w.lastGravityY = -9.81f;
    pe_set_velocity(&w, ball, 0, -10);
    run(10);
    CHECK(w.awakeCount > 1, "impact woke only %d", w.awakeCount);
}

/* A sleeping pile must be in real equilibrium: wake a copy and see what moves. */
static float hidden_motion(void)
{
    static PeWorld copy;
    copy = w;
    pe_wake_all(&copy);
    for (int i = 0; i < 30; i++) pe_step(&copy);
    float worst = 0;
    for (int i = 0; i < w.slotCount; i++)
        if (w.flags[i] & PE_ALIVE)
            worst = fmaxf(worst, hypotf(copy.body[i].x - w.body[i].x, copy.body[i].y - w.body[i].y));
    return worst;
}

static void removing_support_wakes_what_it_held(void)
{
    drop(400, 8, true);
    rng_state = 99;
    float worst = 0;
    for (int round = 0; round < 60; round++) {
        for (int i = 0; i < 1500 && w.awakeCount; i++) run(1);
        CHECK(w.awakeCount == 0, "round %d: %d awake", round, w.awakeCount);
        float m = hidden_motion();
        worst = fmaxf(worst, m);
        CHECK(m < 0.02f, "round %d: a sleeper would move %f m", round, (double)m);
        PeId id = 0;
        while (!id) id = pe_id_at(&w, (int)rnd(0, 400));
        pe_destroy(&w, id);
        /* and land something new on top, sometimes as a separate island */
        if (round % 3 == 0) put(&w, rnd(1, 7), 30, 0.15f, 0, 0);
        run(5);
    }
    printf("  largest hidden motion %.2f mm\n", (double)worst * 1e3);
    int parked = 0;
    for (int i = 0; i < w.parkedCount; i++) {
        const PeContact *c = &w.contact[PE_MAX_CONTACTS - 1 - i];
        parked += !(w.flags[c->b] & PE_ASLEEP);
    }
    CHECK(parked == 0, "%d parked contacts name awake bodies", parked);
}

static void ground_removal_wakes(void)
{
    pe_init(&w, 20, 20);
    int s = pe_add_segment(&w, 5, 10, 15, 10, 0);
    PeId a = put(&w, 10, 10.2f, 0.2f, 0, 0);
    run(200);
    CHECK(pe_is_asleep(&w, a), "should rest on the ledge");
    pe_remove_segment(&w, s);
    run(60);
    CHECK(pe_get(&w, a)->y < 7, "should have fallen, y=%f", (double)pe_get(&w, a)->y);
}

static void changing_gravity_wakes(void)
{
    drop(300, 12, true);
    for (int i = 0; i < 3000 && w.awakeCount; i++) run(1);
    w.gravityX = 5;
    run(1);
    CHECK(w.awakeCount == 300, "only %d woke", w.awakeCount);
}

static void sleeping_runs_repeat_exactly(void)
{
    uint64_t h[2];
    for (int k = 0; k < 2; k++) {
        drop(600, 10, true);
        run(400);
        put(&w, 5, 30, 0.2f, 0, -20);
        run(300);
        h[k] = pe_hash(&w);
    }
    CHECK(h[0] == h[1], "hashes differ");
}

int main(void)
{
    RUN(thousand_circles_settle);
    RUN(energy_stays_bounded);
    RUN(tall_column_stands);
    RUN(pile_sleeps_and_costs_nothing);
    RUN(waking_does_not_jolt);
    RUN(hit_wakes_and_gentle_touch_does_not);
    RUN(removing_support_wakes_what_it_held);
    RUN(ground_removal_wakes);
    RUN(changing_gravity_wakes);
    RUN(sleeping_runs_repeat_exactly);
    return DONE();
}
