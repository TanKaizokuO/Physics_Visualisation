#include "check.h"

static PeWorld w;
static void run(int steps)
{
    while (steps--) pe_step(&w);
}

#define G 9.81
#define PI 3.14159265358979

static void space(void) /* no gravity, no damping, nothing sleeps */
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    w.angularDamping = 0;
    w.sleeping = false;
}

static double mass(double r, double density) { return density * PI * r * r; }

static void circular_orbit_keeps_period_and_energy(void)
{
    space();
    double S = 20, s = 0.1, R = 5;
    double d2 = R * R + s * s, om = sqrt(S / (d2 * sqrt(d2))), h = 1.0 / 240;
    pe_add_attractor(&w, &(PeAttractor){.x = 30, .y = 20, .strength = (float)S, .softening = (float)s});
    PeId a = put(&w, (float)(30 + R), 20, 0.1f, 0, (float)(om * R));
    double e0 = 0.5 * om * om * R * R - S / sqrt(d2), worst = 0, prev = 0, first = 0, last = 0;
    int turns = -1;
    for (int i = 0; i < 4000; i++) { /* over four turns */
        run(1);
        const PeBody *b = pe_get(&w, a);
        double x = (double)b->x - 30, y = (double)b->y - 20;
        double e = 0.5 * ((double)b->vx * b->vx + (double)b->vy * b->vy) - S / sqrt(x * x + y * y + s * s);
        worst = fmax(worst, fabs((e - e0) / e0));
        if (prev < 0 && y >= 0) { /* once per turn */
            last = (i + 1 - y / (y - prev)) / 60;
            if (++turns == 0) first = last;
        }
        prev = y;
    }
    double period = (last - first) / turns, want = 2 * PI / om;
    printf("  period %.4f s, theory %.4f s; energy off by %.2e at worst\n", period, want, worst);
    /* Semi-implicit Euler keeps both to first order in omega*h. */
    NEAR(period, want, want * om * h);
    CHECK(worst < 2 * om * h, "energy error %g", worst);
}

static void attached_attractor_conserves_momentum(void)
{
    space();
    int heavy = pe_add_material(&w, (PeMaterial){0.5f, 0.2f, 8});
    PeBodyDef d = pe_body_def(30, 20, 0.2f);
    d.material = (uint8_t)heavy;
    PeId c = pe_spawn(&w, &d);
    PeId a = put(&w, 33, 20, 0.2f, 0, 1.5f), b = put(&w, 28, 21, 0.1f, 0.3f, -1);
    pe_add_attractor(&w, &(PeAttractor){.strength = 8, .softening = 0.5f, .body = c});
    double m[3] = {mass(0.2, 8), mass(0.2, 1), mass(0.1, 1)};
    PeId id[3] = {c, a, b};
    double p0x = m[2] * 0.3, p0y = m[1] * 1.5 - m[2], worst = 0, scale = 0, moved = 0;
    for (int i = 0; i < 600; i++) {
        run(1);
        double px = 0, py = 0, sum = 0;
        for (int k = 0; k < 3; k++) {
            const PeBody *q = pe_get(&w, id[k]);
            px += m[k] * (double)q->vx;
            py += m[k] * (double)q->vy;
            sum += m[k] * hypot(q->vx, q->vy);
        }
        worst = fmax(worst, hypot(px - p0x, py - p0y));
        scale = fmax(scale, sum);
        moved = fmax(moved, hypot(pe_get(&w, c)->vx, pe_get(&w, c)->vy));
    }
    /* one float rounding per substep, all in the same direction at worst */
    double tol = 600 * 4 * 6e-8 * scale;
    printf("  momentum off by %.2e of %.2f kg m/s (bound %.1e); carrier reached %.2f m/s\n", worst, scale, tol, moved);
    CHECK(worst < tol, "momentum drift %g", worst);
    CHECK(moved > 0.05, "carrier should feel the reaction");
}

static void negative_strength_repels(void)
{
    space();
    pe_add_attractor(&w, &(PeAttractor){.x = 30, .y = 20, .strength = -5});
    PeId a = put(&w, 31, 20, 0.1f, 0, 0), b = put(&w, 30, 20, 0.1f, 0, 0);
    run(60);
    CHECK(pe_get(&w, a)->x > 32 && pe_get(&w, b)->x == 30, "pushed out; centre has no force");
}

static void wind_gives_terminal_velocity(void)
{
    pe_init(&w, 60, 40);
    pe_add_zone(&w, &(PeZone){.x1 = 60, .y1 = 40, .vx = 3, .drag = 2});
    PeId a = put(&w, 2, 39, 0.1f, 0, 0);
    run(240); /* 8 time constants */
    const PeBody *b = pe_get(&w, a);
    double left = exp(-8.0);
    printf("  velocity %.4f %.4f, theory 3 %.4f\n", (double)b->vx, (double)b->vy, -G / 2);
    NEAR(b->vx, 3, 3 * left * 1.1 + 1e-4);
    NEAR(b->vy, -G / 2, G / 2 * left * 1.1 + 1e-4);
}

/* Height of the centre above the surface, in radii, when `share` is under. */
static double float_height(double share)
{
    double lo = -1, hi = 1;
    for (int i = 0; i < 60; i++) {
        double d = (lo + hi) / 2;
        if ((acos(d) - d * sqrt(1 - d * d)) / PI > share) lo = d;
        else hi = d;
    }
    return lo;
}

static PeZone pool(void)
{
    return (PeZone){.kind = PE_ZONE_FLUID, .x1 = 60, .y1 = 10, .drag = 3, .density = 1};
}

static void floating_depth_matches_displaced_mass(void)
{
    double density[] = {0.1, 0.25, 0.5, 0.8, 0.95};
    for (int k = 0; k < 5; k++) {
        pe_init(&w, 60, 40);
        int m = pe_add_material(&w, (PeMaterial){0.5f, 0.2f, (float)density[k]});
        PeZone z = pool();
        z.drag = 10; /* light bodies barely touch the water, so damp them well */
        pe_add_zone(&w, &z);
        PeBodyDef d = pe_body_def(30, 10.3f, 0.2f);
        d.material = (uint8_t)m;
        PeId a = pe_spawn(&w, &d);
        run(1800);
        double got = ((double)pe_get(&w, a)->y - 10) / 0.2, want = float_height(density[k]);
        printf("  density %.2f: centre %+.4f radii, theory %+.4f%s\n", density[k], got, want,
               pe_is_asleep(&w, a) ? ", asleep" : "");
        /* Sleep needs a net acceleration under 0.05 m/s^2. Stiffness of the float
         * is w^2 = g * chord / (displaced area), so the depth is within 0.05/w^2. */
        double w2 = G * 2 * sqrt(1 - want * want) / (PI * density[k] * 0.2);
        NEAR(got, want, 0.05 / w2 / 0.2 + 1e-4);
        CHECK(pe_is_asleep(&w, a), "floating at rest should sleep");
        pe_remove_zone(&w, 0);
        CHECK(!pe_is_asleep(&w, a), "draining the pool should wake it");
        run(200);
        NEAR(pe_get(&w, a)->y, 0.2, 0.01);
    }
}

static void heavy_body_sinks(void)
{
    pe_init(&w, 60, 40);
    int m = pe_add_material(&w, (PeMaterial){0.5f, 0.0f, 3});
    PeZone z = pool();
    pe_add_zone(&w, &z);
    PeBodyDef d = pe_body_def(30, 9, 0.2f);
    d.material = (uint8_t)m;
    PeId a = pe_spawn(&w, &d);
    run(120);
    double want = -G * (1 - 1.0 / 3) / 3;
    printf("  sinks at %.4f m/s, theory %.4f\n", (double)pe_get(&w, a)->vy, want);
    NEAR(pe_get(&w, a)->vy, want, fabs(want) * exp(-6.0) * 1.1 + 1e-4);
    run(400);
    NEAR(pe_get(&w, a)->y, 0.2, 0.01);
    CHECK(pe_is_asleep(&w, a), "resting on the bottom should sleep");
}

static void slow_sinking_does_not_sleep(void)
{
    pe_init(&w, 60, 40);
    int m = pe_add_material(&w, (PeMaterial){0.5f, 0.0f, 1.02f});
    PeZone z = pool();
    z.drag = 8; /* terminal speed 0.024 m/s, below the rest speed */
    pe_add_zone(&w, &z);
    PeBodyDef d = pe_body_def(30, 8, 0.2f);
    d.material = (uint8_t)m;
    PeId a = pe_spawn(&w, &d);
    run(600);
    CHECK(!pe_is_asleep(&w, a), "still sinking");
    NEAR(pe_get(&w, a)->y, 8 - 10 * G * (1 - 1 / 1.02) / 8, 0.01);
}

static void motor_spins_up_on_time(void)
{
    space();
    PeId a = put(&w, 30, 20, 0.2f, 0, 0);
    double I = 0.5 * mass(0.2, 1) * 0.04, target = 20, torque = 0.01, t = I * target / torque;
    CHECK(pe_set_motor(&w, a, (float)target, (float)torque), "motor");
    int steps = (int)(t * 60 / 2);
    run(steps);
    NEAR(pe_get(&w, a)->spin, torque / I * steps / 60, 1e-3);
    int n = steps;
    while (pe_get(&w, a)->spin < target - 1e-3 && n < 10000) run(1), n++;
    printf("  spin-up %.4f s, theory I*w/T = %.4f s\n", n / 60.0, t);
    NEAR(n / 60.0, t, 1.0 / 60);
    run(60);
    NEAR(pe_get(&w, a)->spin, target, 1e-5);
    pe_set_motor(&w, a, 0, (float)torque); /* a brake */
    run(n + 2);
    NEAR(pe_get(&w, a)->spin, 0, 1e-5);
}

static void motor_drives_along_the_floor(void)
{
    pe_init(&w, 60, 40);
    w.angularDamping = 0;
    PeId a = put(&w, 40, 0.2f, 0.2f, 0, 0);
    double m = mass(0.2, 1), torque = 0.03, acc = torque / (1.5 * m * 0.2);
    pe_set_motor(&w, a, 10, (float)torque);
    run(60);
    printf("  after 1 s: %.4f m/s, theory %.4f\n", (double)pe_get(&w, a)->vx, -acc);
    NEAR(pe_get(&w, a)->vx, -acc, acc * 0.02);
    run(240);
    NEAR(pe_get(&w, a)->vx, -2, 0.005); /* spin * radius */
    CHECK(!pe_is_asleep(&w, a), "a driven wheel stays awake");
}

/* A circle placed on a belt first stops slipping at a third of the belt speed,
 * then rolling resistance brings it up: v = U (1 - 2/3 exp(-damping t / 3)). */
static void belt_carries_either_side(void)
{
    for (int under = 0; under < 2; under++)
        for (int damped = 0; damped < 2; damped++) {
            pe_init(&w, 60, 40);
            w.angularDamping = damped ? 0.5f : 0;
            w.gravityY = under ? 9.81f : -9.81f;
            int s = pe_add_segment(&w, 2, 20, 58, 20, 0);
            CHECK(pe_set_belt(&w, s, 2), "belt");
            PeId a = put(&w, 5, under ? 19.8f : 20.2f, 0.2f, 0, 0);
            run(360);
            double want = damped ? 2 * (1 - 2.0 / 3 * exp(-0.5 * 6 / 3)) : 2.0 / 3;
            printf("  %s, damping %.1f: %.4f m/s, theory %.4f\n", under ? "under" : "on top",
                   (double)w.angularDamping, (double)pe_get(&w, a)->vx, want);
            NEAR(pe_get(&w, a)->vx, want, 0.02);
            CHECK(!pe_is_asleep(&w, a), "should not sleep on a running belt");
        }
}

static void belts_wake_and_let_sleep(void)
{
    pe_init(&w, 60, 40);
    int s = pe_add_segment(&w, 10, 5, 30, 5, 0);
    pe_add_segment(&w, 30, 5, 30, 8, 0); /* a stop at the end */
    PeId a = put(&w, 25, 5.2f, 0.2f, 0, 0);
    run(100);
    CHECK(pe_is_asleep(&w, a), "settled");
    pe_set_belt(&w, s, 1);
    CHECK(!pe_is_asleep(&w, a), "starting the belt wakes");
    run(900);
    NEAR(pe_get(&w, a)->x, 29.8, 0.01);
    CHECK(!pe_is_asleep(&w, a), "still being rubbed against the stop");
    pe_set_belt(&w, s, 0);
    run(900);
    CHECK(pe_is_asleep(&w, a), "may sleep once the belt stops");
    pe_set_belt(&w, s, -1);
    run(120);
    CHECK(pe_get(&w, a)->x < 29, "reversed");
    pe_remove_segment(&w, s);
    CHECK(pe_add_segment(&w, 10, 5, 30, 5, 0) == s && w.belt[s] == 0, "a new segment is no belt");
}

static void motors_wake_and_let_sleep(void)
{
    pe_init(&w, 60, 40);
    PeId a = put(&w, 30, 0.2f, 0.2f, 0, 0);
    run(100);
    CHECK(pe_is_asleep(&w, a), "settled");
    pe_set_motor(&w, a, 5, 0.03f);
    CHECK(!pe_is_asleep(&w, a), "motor wakes");
    run(60);
    CHECK(pe_get(&w, a)->x < 29.9f, "drives");
    pe_set_motor(&w, a, 0, 0); /* gone */
    CHECK(w.motorCount == 0, "removed");
    run(1800);
    CHECK(pe_is_asleep(&w, a), "may sleep again");
}

static void wind_moves_the_free_and_lets_the_held_sleep(void)
{
    pe_init(&w, 60, 40);
    PeId a = put(&w, 1, 0.2f, 0.2f, 0, 0);
    run(100);
    CHECK(pe_is_asleep(&w, a), "settled");
    int z = pe_add_zone(&w, &(PeZone){.x1 = 60, .y1 = 5, .vx = 0.1f, .drag = 1});
    CHECK(!pe_is_asleep(&w, a), "wind wakes");
    run(600);
    CHECK(!pe_is_asleep(&w, a) && pe_get(&w, a)->x > 1.3f, "a gentle wind still rolls it, x=%f",
          (double)pe_get(&w, a)->x);
    /* turned round, the wind pins it and two more against the left wall */
    PeId b = put(&w, 3, 0.2f, 0.2f, 0, 0), c = put(&w, 4, 0.2f, 0.2f, 0, 0);
    pe_set_zone(&w, z, &(PeZone){.x1 = 60, .y1 = 5, .vx = -2, .drag = 1});
    run(1800);
    CHECK(pe_is_asleep(&w, a) && pe_is_asleep(&w, b) && pe_is_asleep(&w, c), "held by the wall");
    NEAR(pe_get(&w, a)->x, 0.2, 0.01);
    pe_set_zone(&w, z, &(PeZone){.x1 = 60, .y1 = 5, .vx = 2, .drag = 1});
    CHECK(!pe_is_asleep(&w, c), "turning the wind wakes");
}

static void attractors_wake_and_let_sleep(void)
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    PeId a = put(&w, 20, 20, 0.2f, 0, 0), far = put(&w, 58, 2, 0.2f, 0, 0);
    run(100);
    CHECK(pe_is_asleep(&w, a) && pe_is_asleep(&w, far), "settled");
    int i = pe_add_attractor(&w, &(PeAttractor){.x = 22, .y = 20, .strength = 2, .softening = 0.5f});
    CHECK(!pe_is_asleep(&w, a) && pe_is_asleep(&w, far), "wakes only what it can move");
    run(3000); /* rolls about the centre */
    CHECK(pe_get(&w, a)->x != 20, "moved");
    pe_remove_attractor(&w, i);
    CHECK(w.attractorSlots == 0, "slot count shrinks");

    /* circles pulled into a clump may sleep */
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    w.linearDamping = 1;
    i = pe_add_attractor(&w, &(PeAttractor){.x = 30, .y = 20, .strength = 10, .softening = 1});
    rng_state = 8;
    for (int k = 0; k < 60; k++) put(&w, rnd(27, 33), rnd(17, 23), 0.2f, 0, 0);
    run(3000);
    printf("  clump: %d of 60 awake\n", w.awakeCount);
    CHECK(w.awakeCount == 0, "clump should sleep");
    CHECK(pe_set_attractor(&w, i, &(PeAttractor){.x = 40, .y = 20, .strength = 10, .softening = 1}), "set");
    CHECK(w.awakeCount == 60, "moving it wakes the clump, %d", w.awakeCount);
    run(3000);
    pe_remove_attractor(&w, i);
    CHECK(w.awakeCount == 60, "removing it wakes too, %d", w.awakeCount);
}

static void moving_source_wakes_sleepers(void)
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    PeId a = put(&w, 40, 22, 0.2f, 0, 0);
    run(100);
    CHECK(pe_is_asleep(&w, a), "settled");
    PeId c = put(&w, 5, 20, 0.2f, 0, 0); /* 35 m away: out of reach */
    pe_add_attractor(&w, &(PeAttractor){.strength = 2, .body = c});
    CHECK(pe_is_asleep(&w, a), "too far to matter yet");
    pe_set_velocity(&w, c, 8, 0);
    int woke = 0;
    for (int i = 0; i < 300; i++) run(1), woke |= !pe_is_asleep(&w, a);
    CHECK(woke && pe_get(&w, a)->y < 22, "the passing source should wake and pull it");
}

static void stale_handles_are_ignored(void)
{
    pe_init(&w, 60, 40);
    w.gravityY = 0;
    PeId c = put(&w, 30, 20, 0.2f, 0, 0), a = put(&w, 32, 20, 0.2f, 0, 0);
    int i = pe_add_attractor(&w, &(PeAttractor){.strength = 2, .body = c});
    pe_set_motor(&w, c, 5, 1);
    pe_destroy(&w, c);
    CHECK(!pe_remove_attractor(&w, i) && w.motorCount == 0, "gone with the body");
    CHECK(!pe_set_motor(&w, c, 5, 1), "stale motor");
    CHECK(pe_add_attractor(&w, &(PeAttractor){.strength = 2, .body = c}) == -1, "stale attractor");
    PeId d = put(&w, 10, 10, 0.2f, 0, 0); /* reuses the slot */
    float vx = pe_get(&w, a)->vx;
    run(30);
    CHECK(pe_get(&w, d)->spin == 0 && pe_get(&w, d)->vx == 0 && pe_get(&w, a)->vx == vx, "no force left");
    CHECK(!pe_set_belt(&w, 0, 1) && !pe_remove_zone(&w, 0), "no such thing");
    CHECK(pe_add_zone(&w, &(PeZone){.x0 = 5, .x1 = 1, .y1 = 1}) == -1, "bad box");
}

static uint64_t everything(void)
{
    pe_init(&w, 30, 20);
    int light = pe_add_material(&w, (PeMaterial){0.5f, 0.3f, 0.5f});
    int s = pe_add_segment(&w, 3, 8, 14, 7, 0);
    pe_set_belt(&w, s, 2);
    pe_add_zone(&w, &(PeZone){.kind = PE_ZONE_FLUID, .x0 = 15, .x1 = 30, .y1 = 5, .drag = 2, .density = 1});
    pe_add_zone(&w, &(PeZone){.x1 = 30, .y0 = 10, .y1 = 20, .vx = 2, .drag = 0.5f});
    pe_add_attractor(&w, &(PeAttractor){.x = 8, .y = 15, .strength = 5, .softening = 0.5f});
    rng_state = 21;
    for (int i = 0; i < 1500; i++) {
        PeBodyDef d = pe_body_def(rnd(1, 29), rnd(1, 19), rnd(0.1f, 0.2f));
        d.material = (uint8_t)(i & 1 ? light : 0);
        PeId id = pe_spawn(&w, &d);
        if (i % 100 == 0) pe_set_motor(&w, id, 10, 0.05f);
        if (i == 7) pe_add_attractor(&w, &(PeAttractor){.strength = -3, .body = id});
    }
    run(600);
    for (int i = 0; i < w.slotCount; i++) CHECK(isfinite(w.body[i].x + w.body[i].vy), "body %d", i);
    return pe_hash(&w);
}

static void runs_repeat_with_everything_on(void)
{
    uint64_t first = everything();
    CHECK(everything() == first, "hashes differ");
}

int main(void)
{
    RUN(circular_orbit_keeps_period_and_energy);
    RUN(attached_attractor_conserves_momentum);
    RUN(negative_strength_repels);
    RUN(wind_gives_terminal_velocity);
    RUN(floating_depth_matches_displaced_mass);
    RUN(heavy_body_sinks);
    RUN(slow_sinking_does_not_sleep);
    RUN(motor_spins_up_on_time);
    RUN(motor_drives_along_the_floor);
    RUN(belt_carries_either_side);
    RUN(belts_wake_and_let_sleep);
    RUN(motors_wake_and_let_sleep);
    RUN(wind_moves_the_free_and_lets_the_held_sleep);
    RUN(attractors_wake_and_let_sleep);
    RUN(moving_source_wakes_sleepers);
    RUN(stale_handles_are_ignored);
    RUN(runs_repeat_with_everything_on);
    return DONE();
}
