/* The built-in scenes. */
#include "demo.h"
#include "raylib.h"

#include <math.h>

static PeWorld *w;
static int steel, rubber, ice;
static const char *sceneName;

static float rnd(float lo, float hi)
{
    return lo + (hi - lo) * (float)GetRandomValue(0, 1 << 20) / (float)(1 << 20);
}
static PeId put(float x, float y, float r, int material)
{
    PeBodyDef d = pe_body_def(x, y, r);
    d.material = (uint8_t)material;
    return pe_spawn(w, &d);
}
static int any_material(void)
{
    int m[] = {0, 0, 0, steel, rubber, ice};
    return m[GetRandomValue(0, 5)];
}

/* ---- scenes ---- */

static void reset(const char *name)
{
    pe_init(w, WORLD_W, WORLD_H);
    steel = pe_add_material(w, (PeMaterial){0.4f, 0.1f, 6.0f});
    rubber = pe_add_material(w, (PeMaterial){0.9f, 0.8f, 1.0f});
    ice = pe_add_material(w, (PeMaterial){0.02f, 0.05f, 0.9f});
    sceneName = name;
}
static void block(int n, float x0, float y0, float width)
{
    int cols = (int)(width / 0.42f);
    for (int i = 0; i < n; i++)
        put(x0 + (float)(i % cols) * 0.42f + rnd(-0.01f, 0.01f), y0 + (float)(i / cols) * 0.42f,
            rnd(PE_MIN_RADIUS, PE_MAX_RADIUS), any_material());
}
static void scene_pile(void)
{
    reset("10,000 circles");
    block(10000, 0.3f, 0.3f, 59.5f);
}
static void scene_funnel(void)
{
    reset("Funnel and pegs");
    pe_add_segment(w, 0, 36, 28.8f, 26, 0);
    pe_add_segment(w, 60, 36, 31.2f, 26, 0);
    for (int row = 0; row < 7; row++)
        for (int i = 0; i < 24; i++) {
            float x = 6 + (float)i * 2.1f + (row % 2 ? 1.05f : 0), y = 21 - (float)row * 1.8f;
            pe_add_segment(w, x - 0.15f, y, x + 0.15f, y, 0);
        }
    block(3000, 18, 32, 24);
}
static void scene_links(void)
{
    reset("Ropes, a bridge and springs");
    w->linearDamping = 0.1f;
    for (int k = 0; k < 6; k++) { /* hanging ropes with a heavy end */
        PeId prev = 0;
        float x = 4 + (float)k * 3.5f;
        for (int i = 0; i < 24; i++) {
            PeId b = put(x + 0.35f * (float)(i + 1), 36, i == 23 ? 0.2f : 0.12f, i == 23 ? steel : 0);
            pe_add_link(w, &(PeLinkDef){.a = prev, .b = b, .anchorX = x, .anchorY = 36, .length = 0.35f});
            prev = b;
        }
    }
    PeId prev = 0; /* a bridge that breaks if you load it enough */
    for (int i = 0; i < 60; i++) {
        PeId b = put(30.4f + 0.4f * (float)i, 14, 0.19f, 0);
        pe_add_link(w, &(PeLinkDef){.a = prev, .b = b, .anchorX = 30, .anchorY = 14, .length = 0.4f, .breakForce = 900});
        prev = b;
    }
    pe_add_link(w, &(PeLinkDef){.b = prev, .anchorX = 54.4f, .anchorY = 14, .length = 0.4f, .breakForce = 900});
    for (int k = 0; k < 4; k++) { /* soft blobs: rings held open by springs */
        PeId ring[24];
        float cx = 34 + (float)k * 5.5f, cy = 24;
        for (int i = 0; i < 24; i++) {
            float a = (float)i * 6.2831853f / 24;
            ring[i] = put(cx + 1.5f * cosf(a), cy + 1.5f * sinf(a), 0.18f, rubber);
        }
        for (int i = 0; i < 24; i++) {
            pe_add_link(w, &(PeLinkDef){.a = ring[i], .b = ring[(i + 1) % 24]});
            if (i < 12)
                pe_add_link(w, &(PeLinkDef){.a = ring[i], .b = ring[i + 12], .kind = PE_LINK_SPRING, .hertz = 4, .damping = 0.3f});
        }
    }
}
static void scene_gas(void)
{
    reset("Zero gravity");
    w->gravityY = 0;
    w->angularDamping = 0;
    w->materials[0].friction = 0;
    w->materials[0].restitution = 1;
    for (int i = 0; i < 4000; i++) {
        PeBodyDef d = pe_body_def(0.5f + (float)(i % 80) * 0.74f, 0.5f + (float)(i / 80) * 0.79f, rnd(0.1f, 0.2f));
        d.vx = rnd(-6, 6);
        d.vy = rnd(-6, 6);
        pe_spawn(w, &d);
    }
}
static void scene_empty(void)
{
    reset("Empty");
}
static void (*const scenes[])(void) = {scene_pile, scene_funnel, scene_links, scene_gas, scene_empty};

void scene_load(PeWorld *world, int index)
{
    w = world;
    scenes[index % SCENE_COUNT]();
}

const char *scene_name(void)
{
    return sceneName;
}

void spawn_burst(PeWorld *world, float x, float y)
{
    w = world;
    if (x > 0.5f && x < WORLD_W - 0.5f && y > 0.5f && y < WORLD_H - 0.5f)
        for (int i = 0; i < 4; i++)
            put(x + rnd(-0.5f, 0.5f), y + rnd(-0.5f, 0.5f), rnd(PE_MIN_RADIUS, PE_MAX_RADIUS), any_material());
}
