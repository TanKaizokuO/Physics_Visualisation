#include "check.h"

static PeWorld w;

static void empty(float friction, float restitution)
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    w.angularDamping = 0;
    w.sleeping = false;
    w.materials[0] = (PeMaterial){friction, restitution, 1};
}
static void run(int steps)
{
    while (steps--) pe_step(&w);
}

static void head_on_restitution(void)
{
    for (float e = 0; e <= 1.01f; e += 0.25f) {
        empty(0, e);
        PeId a = put(&w, 20, 20, 0.2f, 4, 0), b = put(&w, 22, 20, 0.1f, -3, 0);
        double ma = pe_mass(&w, a), mb = pe_mass(&w, b), p = 4 * ma - 3 * mb;
        run(60);
        const PeBody *A = pe_get(&w, a), *B = pe_get(&w, b);
        NEAR(ma * A->vx + mb * B->vx, p, 1e-5);
        NEAR(B->vx - A->vx, 7 * e, 7e-3); /* rebound speed = e x closing speed */
    }
}

static void slow_bounces_keep_their_energy_without_gravity(void)
{
    empty(0, 1);
    PeId a = put(&w, 20, 20, 0.2f, 0.3f, 0), b = put(&w, 21, 20, 0.2f, 0, 0);
    run(180);
    NEAR(pe_get(&w, a)->vx, 0, 1e-4);
    NEAR(pe_get(&w, b)->vx, 0.3, 1e-4);
}

static void dropped_ball_rebounds_at_the_right_speed(void)
{
    double worst = 0;
    for (int k = 0; k < 100; k++) { /* heights spread over the phase of a step */
        empty(0.5f, 0.8f);
        w.gravityY = -9.81f;
        float h = 4.8f + (float)k * 0.013f;
        PeId a = put(&w, 30, h + 0.2f, 0.2f, 0, 0);
        for (int s = 0; s < 200 && pe_get(&w, a)->vy <= 0; s++) run(1);
        worst = fmax(worst, fabs((double)pe_get(&w, a)->vy / (0.8 * sqrt(2 * 9.81 * (double)h)) - 1));
    }
    printf("  worst error %.2f%%\n", 100 * worst);
    CHECK(worst < 0.01, "error %f", worst);
}

static void crowded_gas_keeps_its_energy(void)
{
    empty(0, 1);
    rng_state = 42;
    for (int i = 0; i < 9922; i++)
        put(&w, 0.3f + (float)(i % 122) * 0.487f, 0.3f + (float)(i / 122) * 0.487f, rnd(0.1f, 0.2f), rnd(-4, 4), rnd(-4, 4));
    double e = pe_energy(&w);
    run(600);
    printf("  drift %+.2f%% in 10 s\n", 100 * (pe_energy(&w) / e - 1));
    NEAR(pe_energy(&w) / e, 1, 0.02);
}

static void glancing_hits_conserve_momentum_and_spin(void)
{
    rng_state = 11;
    for (int k = 0; k < 200; k++) {
        empty(0.6f, 0.5f);
        float off = rnd(-0.25f, 0.25f);
        PeBodyDef da = pe_body_def(20, 20, 0.2f), db = pe_body_def(21, 20 + off, 0.13f);
        da.vx = rnd(2, 12);
        da.spin = rnd(-20, 20);
        db.vx = rnd(-12, 0);
        db.spin = rnd(-20, 20);
        PeId a = pe_spawn(&w, &da), b = pe_spawn(&w, &db);
        double m[2] = {pe_mass(&w, a), pe_mass(&w, b)}, before[3] = {0}, after[3] = {0};
        double speed = (double)(da.vx - db.vx), va[2] = {(double)da.vx, 0};
        for (int pass = 0; pass < 2; pass++) {
            double *o = pass ? after : before;
            for (int i = 0; i < 2; i++) {
                const PeBody *q = pe_get(&w, i ? b : a);
                double r = (double)q->radius, x = (double)q->x - 20, y = (double)q->y - 20;
                o[0] += m[i] * (double)q->vx;
                o[1] += m[i] * (double)q->vy;
                o[2] += m[i] * (x * (double)q->vy - y * (double)q->vx) + 0.5 * m[i] * r * r * (double)q->spin;
            }
            if (!pass) run(40);
        }
        for (int i = 0; i < 2; i++) NEAR(after[i], before[i], 1e-4);
        /* The contact is frozen for a step, so its arm can be off by at most the
         * distance covered in that step: |dL| <= impulse x speed x dt. */
        const PeBody *A = pe_get(&w, a);
        double impulse = m[0] * hypot((double)A->vx - va[0], (double)A->vy - va[1]);
        NEAR(after[2], before[2], impulse * speed / 60 + 1e-4);
    }
}

static void sliding_disc_ends_up_rolling(void)
{
    empty(0.4f, 0);
    w.gravityY = -9.81f;
    PeId a = put(&w, 5, 0.2f, 0.2f, 3, 0);
    run(180);
    const PeBody *b = pe_get(&w, a);
    NEAR(b->vx, 2.0, 0.01);                /* 2/3 of the launch speed */
    NEAR(b->spin * b->radius, -b->vx, 0.01); /* no slip */
}

static void fast_circles_do_not_tunnel(void)
{
    rng_state = 5;
    for (int k = 0; k < 500; k++) {
        empty(0, 0);
        PeId a = put(&w, rnd(10, 11), 20, 0.1f, 24, 0), b = put(&w, 14, 20, 0.1f, 0, 0);
        run(20);
        CHECK(pe_get(&w, a)->x < pe_get(&w, b)->x, "run %d passed through", k);
        NEAR(pe_get(&w, b)->vx, 12, 0.05);
    }
}

static void near_misses_stay_misses(void)
{
    rng_state = 9;
    for (int k = 0; k < 500; k++) {
        empty(0.5f, 0.5f);
        float v = rnd(1, 24);
        PeId a = put(&w, rnd(10, 11), 20.302f, 0.1f, v, 0), b = put(&w, 12, 20, 0.2f, 0, 0);
        run(100);
        NEAR(pe_get(&w, a)->vy, 0, 1e-5);
        NEAR(pe_get(&w, b)->vx, 0, 1e-5);
    }
}

static void segments_stop_and_guide(void)
{
    rng_state = 21;
    for (int k = 0; k < 500; k++) { /* tilted wall, both sides, top speed */
        empty(0, 0.3f);
        float ang = rnd(0, 6.2831f), c = cosf(ang), s = sinf(ang);
        pe_add_segment(&w, 30 - 5 * s, 20 + 5 * c, 30 + 5 * s, 20 - 5 * c, 0);
        float d = rnd(1, 2), along = rnd(-4, 4);
        PeId a = put(&w, 30 - d * c - along * s, 20 - d * s + along * c, 0.1f, 30 * c, 30 * s);
        run(20);
        const PeBody *b = pe_get(&w, a);
        float side = (b->x - 30) * c + (b->y - 20) * s;
        CHECK(side < -0.09f, "run %d crossed: %f", k, (double)side);
    }
    /* frictionless slide down a 30 degree ramp: a = g sin 30 */
    empty(0, 0);
    w.gravityY = -9.81f;
    pe_add_segment(&w, 10, 20, 10 + 20 * cosf(0.5235988f), 10, 0);
    PeId a = put(&w, 11 + 0.15f * 0.5f, 20 - tanf(0.5235988f) + 0.15f * cosf(0.5235988f), 0.15f, 0, 0);
    run(60);
    const PeBody *b = pe_get(&w, a);
    NEAR(hypotf(b->vx, b->vy), 4.905, 0.03);
}

static void segment_ends_miss_cleanly(void)
{
    rng_state = 31;
    for (int k = 0; k < 300; k++) {
        empty(0, 0.5f);
        pe_add_segment(&w, 20, 10, 20, 20, 0);
        PeId a = put(&w, rnd(17, 18), 20.11f, 0.1f, rnd(5, 30), 0);
        run(30);
        NEAR(pe_get(&w, a)->vy, 0, 1e-5);
    }
}

int main(void)
{
    RUN(head_on_restitution);
    RUN(slow_bounces_keep_their_energy_without_gravity);
    RUN(dropped_ball_rebounds_at_the_right_speed);
    RUN(crowded_gas_keeps_its_energy);
    RUN(glancing_hits_conserve_momentum_and_spin);
    RUN(sliding_disc_ends_up_rolling);
    RUN(fast_circles_do_not_tunnel);
    RUN(near_misses_stay_misses);
    RUN(segments_stop_and_guide);
    RUN(segment_ends_miss_cleanly);
    return DONE();
}
