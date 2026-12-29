/* The solver works on batches of 8 contacts, grouped by colour. Within a colour
 * nothing may depend on order, and SIMD must not change the result. */
#include "check.h"
#include "internal.h"
#include <string.h>

static PeWorld w;

static bool moves(int slot) { return w.body[slot].invMass > 0; }
static void run(int steps)
{
    while (steps--) pe_step(&w);
}

/* Loose rows that fall into a pile. */
static void pour(int n, float width, float height)
{
    CHECK(pe_init(&w, width, height), "world too big");
    w.sleeping = false;
    rng_state = 42;
    int cols = (int)(width / 0.42f);
    for (int i = 0; i < n; i++)
        put(&w, 0.21f + (float)(i % cols) * 0.42f + rnd(-0.01f, 0.01f),
            0.21f + (float)(i / cols) * 0.42f, rnd(0.1f, 0.2f), 0, 0);
}

/* A bit of everything: walls, slopes, ropes, a dragged body, fast and sleeping circles. */
static uint64_t busy_scene(bool scalar, bool reverse)
{
    pour(1500, 14, 40);
    w.scalarSolve = scalar;
    w.reverseSolve = reverse;
    w.sleeping = true;
    pe_add_segment(&w, 0, 6, 5, 3, 0);
    pe_add_segment(&w, 14, 6, 9, 3, 0);
    for (int i = 0; i < 200; i += 2)
        pe_add_link(&w, &(PeLinkDef){.a = pe_id_at(&w, i), .b = pe_id_at(&w, i + 1), .kind = PE_LINK_ROPE});
    pe_drag_begin(&w, pe_id_at(&w, 700), 7, 20);
    run(300);
    pe_drag_end(&w);
    w.materials[0].restitution = 0.9f;
    for (int i = 0; i < 20; i++) put(&w, rnd(1, 13), 30 + rnd(0, 5), 0.15f, 0, -25), run(10);
    return pe_hash(&w);
}

/* One heavy circle hit from all round by n light ones that ignore each other. */
static PeId crowd(int n)
{
    pe_init(&w, 20, 20);
    w.gravityY = w.angularDamping = 0;
    w.sleeping = false;
    PeBodyDef hub = pe_body_def(10, 10, 0.2f);
    hub.category = 2;
    hub.material = (uint8_t)pe_add_material(&w, (PeMaterial){0.5f, 0.2f, 300});
    PeId id = pe_spawn(&w, &hub);
    for (int i = 0; i < n; i++) {
        float a = 2 * PE_PI * (float)i / (float)n, c = cosf(a), s = sinf(a);
        PeBodyDef d = pe_body_def(10 + 0.301f * c, 10 + 0.301f * s, 0.1f);
        d.mask = 2;
        d.vx = 0.5f - 2 * c;
        d.vy = -2 * s;
        pe_spawn(&w, &d);
    }
    return id;
}

static void check_colors(void)
{
    static int seen[PE_SLOTS], used[PE_MAX_CONTACTS];
    memset(seen, 0, sizeof seen);
    memset(used, 0, sizeof used);
    int shared = 0, wrong = 0, total = 0;
    for (int c = 0; c <= PE_COLORS; c++) {
        CHECK(w.colorStart[c] <= w.colorStart[c + 1], "colour %d is not one run", c);
        for (int n = w.colorStart[c]; n < w.colorStart[c + 1]; n++) {
            const PeBatch *b = &w.batch[n];
            for (int i = 0; i < PE_LANES; i++) {
                if (b->contact[i] < 0) {
                    wrong += moves(b->a[i]) || moves(b->b[i]);
                    continue;
                }
                const PeContact *k = &w.contact[b->contact[i]];
                used[b->contact[i]]++;
                total++;
                wrong += k->a != b->a[i] || k->b != b->b[i] || k->jn != b->jn[i] ||
                         k->jt != b->jt[i] || k->total != b->total[i];
                if (c == PE_COLORS) continue; /* leftovers may share */
                int side[2] = {b->a[i], b->b[i]};
                for (int s = 0; s < 2; s++) {
                    if (!moves(side[s])) continue;
                    shared += seen[side[s]] == c + 1;
                    seen[side[s]] = c + 1;
                }
            }
        }
    }
    for (int i = 0; i < w.contactCount; i++) wrong += used[i] != 1;
    CHECK(shared == 0, "%d bodies appear twice in a colour", shared);
    CHECK(wrong == 0 && total == w.contactCount, "%d wrong, %d of %d contacts", wrong, total,
          w.contactCount);
}

static void colours_never_share_a_moving_body(void)
{
    pour(2000, 14, 60);
    for (int i = 0; i < 10; i++) run(20), check_colors();
    crowd(300);
    run(1);
    check_colors();
}

static void batch_order_does_not_matter(void)
{
    uint64_t h = busy_scene(false, false);
    CHECK(busy_scene(false, true) == h, "reversing the batches changed the result");
    crowd(300);
    run(60);
    h = pe_hash(&w);
    crowd(300);
    w.reverseSolve = true;
    run(60);
    CHECK(pe_hash(&w) == h, "reversing changed the crowd");
}

static void simd_and_scalar_agree(void)
{
    CHECK(busy_scene(false, false) == busy_scene(true, false), "different bits");
    for (int k = 0; k < 2; k++) {
        pour(1000, 12, 40);
        w.scalarSolve = k;
        run(600);
        double worst = 0, speed = 0, load = 0, weight = 0;
        for (int i = 0; i < w.contactCount; i++) {
            const PeContact *c = &w.contact[i];
            const PeBody *A = &w.body[c->a], *B = &w.body[c->b];
            worst = fmax(worst, -(double)((B->x - A->x) * c->nx + (B->y - A->y) * c->ny + c->k));
            if (c->a == PE_WALL_FLOOR) load += (double)c->total;
        }
        for (int i = 0; i < w.slotCount; i++) {
            speed = fmax(speed, (double)hypotf(w.body[i].vx, w.body[i].vy));
            weight += (double)pe_mass(&w, pe_id_at(&w, i)) * 9.81 / 60;
        }
        printf("  %s: overlap %.2f mm, fastest %.4f m/s\n", k ? "scalar" : "simd", worst * 1e3, speed);
        CHECK(worst < 0.003, "overlap %f", worst);
        CHECK(speed < 0.02, "speed %f", speed);
        NEAR(load / weight, 1, 0.1); /* wall friction carries a little */
    }
}

static void one_circle_can_touch_hundreds(void)
{
    for (int k = 0; k < 2; k++) {
        crowd(300);
        w.scalarSolve = k;
        double before[2] = {0}, after[2] = {0}, e = pe_energy(&w);
        for (int pass = 0; pass < 2; pass++) {
            double *p = pass ? after : before;
            for (int i = 0; i < w.slotCount; i++) {
                double m = (double)pe_mass(&w, pe_id_at(&w, i));
                p[0] += m * (double)w.body[i].vx;
                p[1] += m * (double)w.body[i].vy;
            }
            if (pass) break;
            run(1);
            CHECK(w.stats.contacts == 300 && w.colorCount[PE_COLORS] >= 300 - PE_COLORS,
                  "%d contacts, %d left over", w.stats.contacts, w.colorCount[PE_COLORS]);
            run(59);
        }
        NEAR(after[0] / before[0], 1, 1e-4);
        NEAR(after[1] - before[1], 0, 1e-3);
        CHECK(pe_energy(&w) <= e, "gained energy: %f from %f", pe_energy(&w), e);
        float inside = 0;
        for (int i = 1; i < w.slotCount; i++)
            inside = fmaxf(inside, 0.3f - hypotf(w.body[i].x - w.body[0].x, w.body[i].y - w.body[0].y));
        CHECK(inside < 0.002f, "overlap %f", (double)inside);
    }
}

static void belts_carry_circles(void)
{
    pe_init(&w, 60, 10);
    w.sleeping = false;
    w.angularDamping = 0;
    put(&w, 5, 0.2f, 0.2f, 0, 0);
    run(1);
    for (int i = 0; i < 120; i++) {
        pe__grid_build(&w);
        pe__find_contacts(&w);
        CHECK(w.contactCount == 1, "%d contacts", w.contactCount);
        w.contact[0].surface = -2; /* the floor moves right: its tangent points left */
        pe__solve(&w);
        pe__cache_store(&w);
    }
    NEAR(w.body[0].vx + w.body[0].spin * 0.2f, 2, 0.01);
    CHECK(w.body[0].vx > 0.5f, "vx %f", (double)w.body[0].vx);
}

static void full_world_works(void)
{
    pour(PE_MAX_BODIES, 75, 78);
    CHECK(w.bodyCount == PE_MAX_BODIES, "%d bodies", w.bodyCount);
    CHECK(put(&w, 1, 1, 0.1f, 0, 0) == 0, "one more than fits");
    int s = pe_add_segment(&w, 0, 30, 75, 30, 0); /* uses the highest slots of all */
    for (int i = 0; i < w.slotCount; i++) w.body[i].vx = rnd(-20, 20), w.body[i].vy = rnd(-20, 20);
    int most = 0, dropped = 0;
    for (int i = 0; i < 60; i++) {
        run(1);
        most = w.stats.contacts > most ? w.stats.contacts : most;
        dropped += w.stats.droppedContacts;
    }
    printf("  at most %d of %d contacts\n", most, PE_MAX_CONTACTS);
    CHECK(dropped == 0, "%d contacts dropped", dropped);
    check_colors();
    int outside = 0, onLine = 0, last = 0;
    for (int i = 0; i < w.slotCount; i++) {
        const PeBody *b = &w.body[i];
        outside += !(b->x > 0 && b->x < 75 && b->y > 0 && b->y < 78);
    }
    for (int i = 0; i < w.contactCount; i++) {
        onLine += w.contact[i].a == PE_FIRST_SEGMENT + s;
        last += w.contact[i].b >= PE_MAX_BODIES - 100;
    }
    CHECK(outside == 0, "%d outside", outside);
    CHECK(onLine > 100 && last > 0, "%d on the segment, %d on the last bodies", onLine, last);
}

int main(void)
{
    RUN(colours_never_share_a_moving_body);
    RUN(batch_order_does_not_matter);
    RUN(simd_and_scalar_agree);
    RUN(one_circle_can_touch_hundreds);
    RUN(belts_carry_circles);
    RUN(full_world_works);
    return DONE();
}
