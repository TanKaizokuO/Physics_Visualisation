#include "check.h"

static PeWorld w;
static void run(int steps)
{
    while (steps--) pe_step(&w);
}

static void drag_follows_and_throw_flies(void)
{
    pe_init(&w, 60, 40);
    PeId a = put(&w, 10, 0.2f, 0.2f, 0, 0);
    run(100);
    CHECK(pe_is_asleep(&w, a), "should be asleep before the grab");
    CHECK(pe_pick(&w, 10.1f, 0.2f) == a, "pick");
    CHECK(pe_pick(&w, 11, 0.2f) == 0, "pick empty space");
    pe_drag_begin(&w, a, 10, 5);
    run(120);
    NEAR(pe_get(&w, a)->x, 10, 0.02);
    NEAR(pe_get(&w, a)->y, 5, 0.02);
    for (int i = 0; i < 60; i++) pe_drag_move(&w, 10 + (float)i * 0.15f, 5), run(1);
    NEAR(pe_get(&w, a)->vx, 9, 0.3); /* 0.15 m per step */
    pe_drag_end(&w);
    float x = pe_get(&w, a)->x, v = pe_get(&w, a)->vx;
    run(30);
    NEAR(pe_get(&w, a)->x, x + v * 0.5f, 0.01);
}

static void drag_through_a_pile_is_gentle(void)
{
    pe_init(&w, 12, 40);
    rng_state = 4;
    for (int i = 0; i < 1000; i++)
        put(&w, 0.3f + (float)(i % 27) * 0.42f, 0.3f + (float)(i / 27) * 0.42f, rnd(0.1f, 0.2f), 0, 0);
    run(400);
    PeId a = put(&w, 6, 14, 0.2f, 0, 0);
    pe_drag_begin(&w, a, 6, 14);
    float worst = 0;
    for (int i = 0; i < 300; i++) {
        pe_drag_move(&w, 6 + 4 * sinf((float)i * 0.1f), fmaxf(0.3f, 14 - (float)i * 0.08f));
        run(1);
        for (int k = 0; k < w.slotCount; k++) {
            const PeBody *b = &w.body[k];
            worst = fmaxf(worst, hypotf(b->vx, b->vy));
            CHECK(b->x > 0 && b->x < 12 && b->y > 0 && isfinite(b->x), "body %d escaped", k);
        }
        if (failures) return;
    }
    printf("  fastest circle %.1f m/s, held circle reached y=%.2f\n", (double)worst, (double)pe_get(&w, a)->y);
    CHECK(worst < PE_MAX_SPEED, "pile exploded: %f", (double)worst);
}

static void destroying_the_dragged_body_is_safe(void)
{
    pe_init(&w, 60, 40);
    PeId a = put(&w, 10, 5, 0.2f, 0, 0), b = put(&w, 12, 5, 0.2f, 0, 0);
    pe_drag_begin(&w, a, 10, 9);
    pe_add_link(&w, &(PeLinkDef){.a = a, .b = b});
    run(5);
    pe_destroy(&w, a);
    run(5);
    CHECK(!w.drag.active && !w.link[0].active, "drag and link should be gone");
}

static void hits_are_reported(void)
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    PeId a = put(&w, 10, 10, 0.2f, 5, 0), b = put(&w, 11, 10, 0.2f, 0, 0);
    int hits = 0;
    for (int i = 0; i < 60; i++) {
        run(1);
        for (int k = 0; k < w.hitCount; k++) {
            hits++;
            CHECK(w.hit[k].a == a && w.hit[k].b == b && w.hit[k].staticSlot == -1, "wrong pair");
            NEAR(w.hit[k].speed, 5, 1e-3);
        }
    }
    NEAR(hits, 1, 0);
    PeId c = put(&w, 30, 1, 0.2f, 0, -6);
    for (hits = 0; hits == 0 && w.stepCount < 200;) {
        run(1);
        for (int k = 0; k < w.hitCount; k++)
            if (w.hit[k].b == c) {
                hits++;
                CHECK(w.hit[k].staticSlot == PE_WALL_FLOOR, "slot %d", w.hit[k].staticSlot);
            }
    }
    NEAR(hits, 1, 0);
}

static void filters_separate_layers(void)
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    PeBodyDef d = pe_body_def(10, 10, 0.2f), e = pe_body_def(12, 10, 0.2f);
    d.vx = 5;
    d.mask = 0xFFFD; /* everything except category 2 */
    e.category = 2;
    PeId a = pe_spawn(&w, &d), b = pe_spawn(&w, &e);
    run(60);
    NEAR(pe_get(&w, a)->x, 15, 1e-2);
    NEAR(pe_get(&w, b)->x, 12, 1e-6);
}

static void queries_match_brute_force(void)
{
    static PeId out[PE_MAX_BODIES];
    pe_init(&w, 60, 40);
    rng_state = 13;
    for (int i = 0; i < 5000; i++) put(&w, rnd(0, 60), rnd(0, 40), rnd(0.1f, 0.2f), 0, 0);
    for (int k = 0; k < 300; k++) {
        float x = rnd(-1, 61), y = rnd(-1, 41), r = rnd(0, 4);
        int want = 0;
        for (int i = 0; i < w.slotCount; i++) {
            float dx = w.body[i].x - x, dy = w.body[i].y - y, s = r + w.body[i].radius;
            want += dx * dx + dy * dy <= s * s;
        }
        NEAR(pe_query_circle(&w, x, y, r, out, PE_MAX_BODIES), want, 0);

        float x1 = k % 5 ? rnd(0, 60) : x, y1 = k % 7 ? rnd(0, 40) : y, best = 2;
        for (int i = 0; i < w.slotCount; i++) {
            double px = (double)(x - w.body[i].x), py = (double)(y - w.body[i].y);
            double dx = (double)(x1 - x), dy = (double)(y1 - y), rr = (double)w.body[i].radius;
            double qa = dx * dx + dy * dy, qb = px * dx + py * dy, qc = px * px + py * py - rr * rr;
            double disc = qb * qb - qa * qc;
            if (qc < 0 || qb >= 0 || disc < 0) continue;
            best = fminf(best, (float)((-qb - sqrt(disc)) / qa));
        }
        PeRayHit h;
        bool hit = pe_raycast(&w, x, y, x1, y1, &h);
        CHECK(hit == (best <= 1), "ray %d: hit %d, best %f", k, hit, (double)best);
        if (hit) NEAR(h.fraction, best, 1e-3);
    }
}

static void rays_hit_segments(void)
{
    pe_init(&w, 60, 40);
    int s = pe_add_segment(&w, 10, 5, 10, 15, 0);
    PeRayHit h;
    CHECK(pe_raycast(&w, 0, 10, 20, 10, &h) && h.segment == s && h.body == 0, "miss");
    NEAR(h.x, 10, 1e-4);
    NEAR(h.nx, -1, 1e-5);
    CHECK(pe_raycast(&w, 20, 10, 0, 10, &h), "miss from the right");
    NEAR(h.nx, 1, 1e-5);
    CHECK(!pe_raycast(&w, 0, 20, 20, 20, &h), "should pass above");
}

static void explosion_wakes_and_pushes_out(void)
{
    pe_init(&w, 60, 40);
    PeId a = put(&w, 29, 0.2f, 0.2f, 0, 0), b = put(&w, 31, 0.2f, 0.2f, 0, 0), c = put(&w, 50, 0.2f, 0.2f, 0, 0);
    run(100);
    CHECK(pe_is_asleep(&w, a), "should sleep first");
    pe_explode(&w, 30, 0, 5, 10);
    run(10);
    CHECK(pe_get(&w, a)->vx < -4 && pe_get(&w, b)->vx > 4, "not pushed apart");
    CHECK(pe_is_asleep(&w, c), "far body should stay asleep");
}

static void rod_pendulum_keeps_time(void)
{
    pe_init(&w, 60, 40);
    w.sleeping = false;
    w.angularDamping = 0;
    float ang = 0.1f, len = 2;
    PeId a = put(&w, 30 + len * sinf(ang), 20 - len * cosf(ang), 0.1f, 0, 0);
    PeId l = pe_add_link(&w, &(PeLinkDef){.b = a, .anchorX = 30, .anchorY = 20, .length = len});
    int crossings = 0;
    double first = 0, last = 0, prev = 1;
    for (int i = 0; i < 1800; i++) {
        run(1);
        const PeBody *b = pe_get(&w, a);
        double x = (double)b->x - 30;
        NEAR(hypot(x, (double)b->y - 20), len, 0.002);
        if (x * prev < 0) {
            last = i - x / (x - prev);
            if (crossings++ == 0) first = last;
        }
        prev = x;
        if (failures) return;
    }
    double period = 2 * (last - first) / (crossings - 1) / 60;
    double want = 2 * 3.14159265 * sqrt((double)len / 9.81) * (1 + 0.01 / 16);
    printf("  period %.4f s, theory %.4f s\n", period, want);
    NEAR(period, want, want * 0.005);
    CHECK(pe_remove_link(&w, l) && !pe_remove_link(&w, l), "link handle");
}

static void chain_holds_and_weak_link_breaks(void)
{
    for (int weak = 0; weak < 2; weak++) {
        pe_init(&w, 60, 40);
        PeId prev = 0;
        for (int i = 0; i < 20; i++) {
            PeId b = put(&w, 30 + 0.4f * (float)(i + 1), 30, 0.15f, 0, 0);
            pe_add_link(&w, &(PeLinkDef){.a = prev, .b = b, .anchorX = 30, .anchorY = 30, .length = 0.4f,
                                         .kind = PE_LINK_ROPE, .breakForce = weak && i == 10 ? 1 : 0});
            prev = b;
        }
        float longest = 0;
        for (int s = 0; s < 1200; s++) {
            if (s == 300) w.linearDamping = 1; /* swing freely, then calm down */
            run(1);
            for (int i = 1; i < 20; i++)
                if (w.link[i].active)
                    longest = fmaxf(longest, hypotf(w.body[i].x - w.body[i - 1].x, w.body[i].y - w.body[i - 1].y));
        }
        printf("  longest link %.4f m of 0.4\n", (double)longest);
        CHECK(longest < 0.4f * 1.03f, "stretched to %f", (double)longest);
        float y = pe_get(&w, prev)->y;
        if (weak) CHECK(y < 1, "should have fallen, y=%f", (double)y);
        else NEAR(y, 22, 0.15); /* 20 links of 0.4 m */
    }
}

static void spring_finds_its_balance(void)
{
    pe_init(&w, 60, 40);
    PeId a = put(&w, 30, 18, 0.2f, 0, 0);
    pe_add_link(&w, &(PeLinkDef){.b = a, .anchorX = 30, .anchorY = 20, .length = 2,
                                 .kind = PE_LINK_SPRING, .hertz = 1, .damping = 0.5f});
    run(600);
    /* stretch = g / omega^2 */
    NEAR(pe_get(&w, a)->y, 18 - 9.81 / (4 * 9.8696), 0.01);
}

int main(void)
{
    RUN(drag_follows_and_throw_flies);
    RUN(drag_through_a_pile_is_gentle);
    RUN(destroying_the_dragged_body_is_safe);
    RUN(hits_are_reported);
    RUN(filters_separate_layers);
    RUN(queries_match_brute_force);
    RUN(rays_hit_segments);
    RUN(explosion_wakes_and_pushes_out);
    RUN(rod_pendulum_keeps_time);
    RUN(chain_holds_and_weak_link_breaks);
    RUN(spring_finds_its_balance);
    return DONE();
}
