/* `demo --selftest`: drive the controls and the blending without a window. */
#include "pe_demo.h"

#include <math.h>
#include <stdio.h>

static int failed;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAIL line %d: %s\n", __LINE__, #x); \
            failed++; \
        } \
    } while (0)

static PeWorld w;

static int segments(void)
{
    int n = 0;
    for (int i = 0; i < w.segmentCount; i++) n += w.segment[i].active;
    return n;
}

static int links(void)
{
    int n = 0;
    for (int i = 0; i < w.linkSlots; i++) n += w.link[i].active;
    return n;
}

static void drag(Controls *c, float x0, float y0, float x1, float y1, bool loose)
{
    tool_press(c, &w, x0, y0);
    tool_move(c, &w, x1, y1);
    tool_release(c, &w, loose);
}

static void step(void)
{
    track_before_step(&w);
    pe_step(&w);
    track_after_step(&w);
}

int selftest(void)
{
    static Controls c;
    SceneConfig cfg = scene_native(1);
    scene_load(&w, SCENE_EMPTY, &cfg);
    controls_scene(&c, &w);
    track_reset();

    tool_select(&c, &w, TOOL_WALL);
    drag(&c, 10, 10, 10, 10, false);
    drag(&c, 0.3f, 0.3f, 0.4f, 0.1f, false); /* snaps apart must not count */
    CHECK(segments() == 0);
    drag(&c, 0.3f, 10, 20, 10, false);
    CHECK(segments() == 1 && w.segment[0].ax == 0);
    drag(&c, 20.3f, 10.2f, 30, 20, false);
    CHECK(segments() == 2 && w.segment[1].ax == 20 && w.segment[1].ay == 10);

    tool_select(&c, &w, TOOL_ROPE);
    drag(&c, 30, 30, 30.5f, 30, false);
    CHECK(w.bodyCount == 0 && links() == 0);
    drag(&c, 30, 30, 37.1f, 30, false);
    CHECK(w.bodyCount == 20 && links() == 20); /* pinned */
    drag(&c, 30, 35, 37.1f, 35, true);
    CHECK(w.bodyCount == 40 && links() == 39);
    for (int i = 0; i < links(); i++) CHECK(w.link[i].length >= 2 * ROPE_RADIUS);
    drag(&c, -5, 5, 10, 5, false); /* a press outside the world */
    CHECK(w.bodyCount == 40);

    tool_select(&c, &w, TOOL_ERASE);
    drag(&c, 25, 17, 25, 13, false); /* crosses the second wall */
    CHECK(segments() == 1 && w.bodyCount == 40);
    drag(&c, 29, 30, 39, 30, false); /* one quick stroke along the pinned rope */
    CHECK(w.bodyCount == 20 && links() == 19);

    /* blending: half way, then nothing for a new circle in a reused slot */
    float x, y, a;
    step();
    step();
    int slot = 0;
    while (!pe_id_at(&w, slot)) slot++;
    track_before_step(&w);
    float before = w.body[slot].y;
    pe_step(&w);
    track_after_step(&w);
    track_position(&w, slot, 0.5f, &x, &y, &a);
    CHECK(fabsf(y - (before + w.body[slot].y) / 2) < 1e-5f && y != w.body[slot].y);
    pe_destroy(&w, pe_id_at(&w, slot));
    PeBodyDef d = pe_body_def(50, 20, 0.15f);
    PeId id = pe_spawn(&w, &d);
    CHECK((int)(id & 0xFFFF) == slot);
    track_position(&w, slot, 0.0f, &x, &y, &a);
    CHECK(x == 50 && y == 20);

    scene_load(&w, SCENE_EMPTY, &cfg); /* same handles again after a reload */
    controls_scene(&c, &w);
    track_reset();
    d = pe_body_def(5, 5, 0.15f);
    pe_spawn(&w, &d);
    track_position(&w, 0, 0.0f, &x, &y, &a);
    CHECK(x == 5 && y == 5);

    /* pressure: a resting circle on top of another; sleepers keep their value */
    d = pe_body_def(8, 0.15f, 0.15f);
    PeId low = pe_spawn(&w, &d);
    d = pe_body_def(8, 0.45f, 0.15f);
    pe_spawn(&w, &d);
    for (int i = 0; i < 200; i++) step();
    CHECK(pe_is_asleep(&w, low));
    CHECK(track_pressure((int)(low & 0xFFFF)) > 0);
    float kept = track_pressure((int)(low & 0xFFFF));
    step();
    CHECK(track_pressure((int)(low & 0xFFFF)) == kept);

    /* gravity and materials */
    gravity_change(&c, &w, 1.5707963f, 0);
    CHECK(fabsf(w.gravityX - 9.81f) < 1e-3f && fabsf(w.gravityY) < 1e-3f);
    gravity_change(&c, &w, 0, -100);
    CHECK(c.gravSize == 0);
    gravity_reset(&c, &w);
    CHECK(fabsf(w.gravityY + 9.81f) < 1e-3f && w.gravityX == 0);
    step();
    float e = w.materials[0].restitution, f = w.materials[0].friction;
    material_change(&c, &w, 0.1f, -0.1f);
    CHECK(w.materials[0].restitution > e && w.materials[0].friction < f && !pe_is_asleep(&w, low));
    for (int i = 0; i < 30; i++) material_change(&c, &w, 0.1f, -0.1f);
    CHECK(w.materials[0].restitution == 1 && w.materials[0].friction == 0);
    material_reset(&c, &w);
    CHECK(w.materials[0].restitution == e && w.materials[0].friction == f);

    printf("%s\n", failed ? "selftest failed" : "selftest ok");
    return failed != 0;
}
