/* The far ends of what is legal: closing speeds up to 60 m/s, and circles from
 * 0.05 m to 2 m in one world. */
#include "check.h"
#include "internal.h"

static PeWorld w;

static void empty(float restitution)
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    w.angularDamping = 0;
    w.sleeping = false;
    w.materials[0] = (PeMaterial){0, restitution, 1};
}
static void run(int steps)
{
    while (steps--) pe_step(&w);
}
static float any_radius(void)
{
    return PE_MIN_RADIUS * powf(PE_MAX_RADIUS / PE_MIN_RADIUS, rnd(0, 1));
}

static void head_on_at_every_closing_speed(void)
{
    rng_state = 5;
    for (int k = 0; k < 1000; k++) {
        empty(0);
        float va = rnd(12, 30), vb = k % 3 ? rnd(12, 30) : 0; /* both moving, or one at rest */
        if (k % 5 == 0) va = 30, vb = 30;
        float ra = k % 2 ? 0.1f : any_radius(), rb = k % 2 ? 0.1f : any_radius();
        PeId a = put(&w, 20, 20, ra, va, 0), b = put(&w, 24 + ra + rb + rnd(0, 1), 20, rb, -vb, 0);
        double ma = pe_mass(&w, a), mb = pe_mass(&w, b);
        run(30);
        const PeBody *A = pe_get(&w, a), *B = pe_get(&w, b);
        CHECK(B->x - A->x > (ra + rb) * 0.99f, "run %d passed through at %f m/s", k, (double)(va + vb));
        NEAR(B->vx, (ma * (double)va - mb * (double)vb) / (ma + mb), 0.02);
    }
}

/* Off-centre hits must leave along the normal of the true moment of impact. */
static void glancing_hits_match_theory(void)
{
    rng_state = 6;
    double worst = 0;
    for (int k = 0; k < 1000; k++) {
        empty(1);
        float ang = rnd(0, 6.2831f), c = cosf(ang), s = sinf(ang);
        float ra = k % 2 ? 0.1f : any_radius(), rb = k % 2 ? 0.1f : any_radius(), rs = ra + rb;
        float va = rnd(5, 30), vb = rnd(5, 30), off = rnd(-0.95f, 0.95f) * rs, gap = rs + rnd(3, 4);
        PeId a = put(&w, 30, 20, ra, va * c, va * s);
        PeId b = put(&w, 30 + gap * c - off * s, 20 + gap * s + off * c, rb, -vb * c, -vb * s);
        double ma = pe_mass(&w, a), mb = pe_mass(&w, b);
        run(30);
        double nx = -sqrt((double)(rs * rs - off * off)) / (double)rs, ny = (double)(-off / rs); /* b to a */
        double kick = 2 * mb / (ma + mb) * (double)(va + vb) * -nx; /* change of a's velocity along n */
        const PeBody *A = pe_get(&w, a);
        double along = (double)(A->vx * c + A->vy * s), across = (double)(A->vy * c - A->vx * s);
        double err = hypot(along - ((double)va + kick * nx), across - kick * ny) / (double)(va + vb);
        double limit = hypot((double)va + kick * nx, kick * ny);
        const PeBody *B = pe_get(&w, b);
        CHECK(hypot((double)(B->x - A->x), (double)(B->y - A->y)) > (double)rs * 0.99, "run %d overlaps", k);
        if (limit > (double)PE_MAX_SPEED) continue; /* the speed cap changes the answer */
        worst = fmax(worst, err);
        CHECK(err < 0.01, "run %d: off by %f of the closing speed", k, err);
    }
    printf("  worst velocity error %.3f%% of the closing speed\n", 100 * worst);
}

static void near_misses_stay_misses_at_top_speed(void)
{
    rng_state = 9;
    for (int k = 0; k < 1000; k++) {
        empty(0.5f);
        float ra = any_radius(), rb = any_radius(), v = k % 4 ? rnd(8, 30) : 30, u = k % 4 ? rnd(0, 30) : 30;
        PeId a = put(&w, rnd(10, 11), 20 + ra + rb + 0.002f, ra, v, 0), b = put(&w, 16, 20, rb, -u, 0);
        run(30);
        NEAR(pe_get(&w, a)->vy, 0, 1e-5);
        NEAR(pe_get(&w, b)->vy, 0, 1e-5);
        NEAR(pe_get(&w, a)->vx, v, 1e-5);
    }
}

static void fast_circles_hit_sleepers(void)
{
    rng_state = 10;
    for (int k = 0; k < 200; k++) {
        pe_init(&w, 60, 40);
        w.materials[0] = (PeMaterial){0, 0, 1};
        PeId b = put(&w, 30, 0.1f, 0.1f, 0, 0);
        for (int i = 0; i < 100 && w.awakeCount; i++) run(1);
        CHECK(pe_is_asleep(&w, b), "should sleep");
        PeId a = put(&w, rnd(27, 28), 0.1f, 0.1f, 30, 0);
        run(20);
        CHECK(!pe_is_asleep(&w, b) && pe_get(&w, a)->x < pe_get(&w, b)->x, "run %d passed through", k);
    }
}

/* ---- big on small ---- */

static void bed(void)
{
    pe_init(&w, 12, 40);
    rng_state = 42;
    for (int i = 0; i < 1000; i++)
        put(&w, 0.21f + (float)(i % 28) * 0.42f + rnd(-0.01f, 0.01f), 0.21f + (float)(i / 28) * 0.42f,
            rnd(0.1f, 0.2f), 0, 0);
    run(900);
}

static void big_circle_rests_on_a_bed(void)
{
    static const float speed[] = {0, 0, 14, 30};
    for (int k = 0; k < 4; k++) {
        bed();
        float top = 0, r = PE_MAX_RADIUS;
        for (int i = 0; i < w.slotCount; i++)
            if (fabsf(w.body[i].x - 6) < r) top = fmaxf(top, w.body[i].y + w.body[i].radius);
        PeId big = put(&w, 6, top + r + (k ? 2 : 0), r, 0, -speed[k]);
        float lowest = 99, deepest = 0, final = 0;
        int steps = 0;
        for (; steps < 3600 && (steps < 60 || w.awakeCount > 0); steps++) {
            run(1);
            const PeBody *b = pe_get(&w, big);
            lowest = fminf(lowest, b->y - r);
            for (int i = 0; i < w.slotCount; i++) {
                const PeBody *q = &w.body[i];
                CHECK(isfinite(q->x + q->y + q->vx + q->vy + q->spin), "body %d not finite", i);
                CHECK(q->x > 0 && q->x < 12 && q->y > 0 && q->y < 40, "body %d escaped", i);
                if (q == b) continue;
                final = fmaxf(i ? final : 0, q->radius + r - hypotf(q->x - b->x, q->y - b->y));
            }
            deepest = fmaxf(deepest, final);
            if (failures) return;
        }
        const PeBody *b = pe_get(&w, big);
        printf("  hits at %2.0f m/s: bed %.2f m, lowest %.2f, rests at %.2f, overlap %.0f mm at "
               "worst and %.1f at rest, %d steps, %d awake\n",
               (double)speed[k], (double)top, (double)lowest, (double)(b->y - r), (double)deepest * 1e3,
               (double)final * 1e3, steps, w.awakeCount);
        CHECK(lowest > 0.5f * top, "sank to %f of %f", (double)lowest, (double)top);
        /* The solver lets a hard impact squeeze small circles into the big one for a
         * moment, deepest at the speed cap. It must stay shallow and be gone at rest. */
        CHECK(deepest < 0.15f * r, "a circle got %f m into the big one", (double)deepest);
        CHECK(final < 0.01f, "%f m overlap left at rest", (double)final);
        CHECK(w.awakeCount == 0, "%d never settled", w.awakeCount);
    }
}

static void every_size_settles_together(void)
{
    uint64_t h[2];
    for (int k = 0; k < 2; k++) {
        pe_init(&w, 20, 40);
        rng_state = 17;
        for (int i = 0; i < 150; i++) put(&w, rnd(2, 18), 2 + (float)i * 0.24f, any_radius(), 0, 0);
        run(1200);
        h[k] = pe_hash(&w);
    }
    CHECK(h[0] == h[1], "hashes differ");
    float top = 0;
    for (int i = 0; i < w.slotCount; i++) {
        const PeBody *b = &w.body[i];
        CHECK(isfinite(b->x + b->y), "body %d not finite", i);
        if (w.flags[i] & PE_ASLEEP) continue;
        top = fmaxf(top, hypotf(b->vx, b->vy));
    }
    printf("  %d awake after 20 s, fastest %.3f m/s\n", w.awakeCount, (double)top);
    CHECK(top < 0.5f, "fastest %f", (double)top);
}

int main(void)
{
    RUN(head_on_at_every_closing_speed);
    RUN(glancing_hits_match_theory);
    RUN(near_misses_stay_misses_at_top_speed);
    RUN(fast_circles_hit_sleepers);
    RUN(big_circle_rests_on_a_bed);
    RUN(every_size_settles_together);
    return DONE();
}
