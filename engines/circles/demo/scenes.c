/* The built-in scenes, for any world size.
 *
 * Every layout was drawn for the native demo's 60 x 40 m box. In another box, positions scale
 * with it (X() and Y()), but circles keep their size, so a smaller world holds fewer, larger
 * circles. Openings that circles must pass through (the funnel's neck, the gaps between pegs,
 * ring spacing) shrink to half at most, or they would jam, and never grow: see `fine`. At
 * 60 x 40 m every number works out to the one the native demo always used.
 *
 * Random numbers come from a seeded PCG32 (pcg32.h), so a seed builds the same scene every
 * time and on every platform. C leaves the order of a call's arguments unspecified, so no call
 * here draws more than one random number among its arguments: two compilers could otherwise
 * build different circles from the same seed. */
#include "pcg32.h"
#include "pe_demo.h"

#include <math.h>

static PeWorld *w;
static Pcg32 rng;
static int steel, rubber, ice;
static const char *sceneName = "";
static float sx = 1, sy = 1; /* world size over 60 x 40 m */
static float fine = 1;       /* scale for openings: sx, kept between a half and 1 */
static float area = 1;       /* world area over 60 x 40 m */
static int wanted;           /* SceneConfig.circles */

#define SMALL 0.1f /* radius of most circles; block() spaces them for this */
#define LARGE 0.2f
#define PITCH 0.42f /* block spacing: a little more than the largest diameter */

static float X(float x) { return x * sx; }
static float Y(float y) { return y * sy; }
static float rnd(float lo, float hi) { return pcg32_range(&rng, lo, hi); }

/* How many loose circles: the config's number, or the native count scaled by area. */
static int many(int native)
{
    return wanted > 0 ? wanted : (int)((float)native * area + 0.5f);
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
    return m[pcg32_below(&rng, 6)];
}

/* ---- scenes ---- */

static void reset(const char *name)
{
    steel = pe_add_material(w, (PeMaterial){0.4f, 0.1f, 6.0f});
    rubber = pe_add_material(w, (PeMaterial){0.9f, 0.8f, 1.0f});
    ice = pe_add_material(w, (PeMaterial){0.02f, 0.05f, 0.9f});
    sceneName = name;
}

/* Would a circle of the largest size at (x, y) touch a wall? */
static bool blocked(float x, float y)
{
    for (int i = 0; i < w->segmentCount; i++)
        if (w->segment[i].active && segment_distance(&w->segment[i], x, y) < LARGE + 0.03f) return true;
    return false;
}

/* n circles in rows from (x0, y0) upwards, `width` wide. Spots that would touch a wall are
 * skipped, so a block may lie across a slope. No spot in the 60 x 40 m layouts touches one. */
static void block(int n, float x0, float y0, float width)
{
    int cols = (int)(width / PITCH);
    if (cols < 1) cols = 1;
    for (int spot = 0, placed = 0; placed < n && spot < 4 * PE_MAX_BODIES; spot++) {
        float x = x0 + (float)(spot % cols) * PITCH, y = y0 + (float)(spot / cols) * PITCH;
        if (blocked(x, y)) continue;
        float jitter = rnd(-0.01f, 0.01f), r = rnd(SMALL, LARGE);
        if (!put(x + jitter, y, r, any_material())) return; /* the world is full */
        placed++;
    }
}

static void scene_pile(void)
{
    reset("10,000 circles");
    block(many(10000), 0.3f, 0.3f, w->width - 0.5f);
}

static void scene_funnel(void)
{
    reset("Funnel and pegs");
    float neck = fmaxf(1.2f * sx, 0.8f); /* half the opening; four diameters at least */
    pe_add_segment(w, 0, Y(36), X(30) - neck, Y(26), 0);
    pe_add_segment(w, w->width, Y(36), X(30) + neck, Y(26), 0);
    int perRow = (int)(24 * sx / fine + 0.5f);
    for (int row = 0; row < 7; row++)
        for (int i = 0; i < perRow; i++) {
            float x = X(6) + (float)i * (2.1f * fine) + (row % 2 ? 1.05f * fine : 0);
            float y = Y(21) - (float)row * (1.8f * sy);
            pe_add_segment(w, x - 0.15f * fine, y, x + 0.15f * fine, y, 0);
        }
    block(many(3000), X(30) - 12 * fine, Y(32), 24 * fine);
}

static void scene_links(void)
{
    reset("Ropes, a bridge and springs");
    w->linearDamping = 0.1f;
    /* Hanging ropes with a heavy end. They start level and swing down. */
    int ropes = (int)(6 * sx / fine + 0.5f), length = (int)(24 * sy + 0.5f);
    if (length < 4) length = 4;
    for (int k = 0; k < ropes; k++) {
        PeId prev = 0;
        float x = X(4) + (float)k * (3.5f * fine);
        for (int i = 0; i < length; i++) {
            bool end = i == length - 1;
            PeId b = put(x + 0.35f * (float)(i + 1), Y(36), end ? 0.2f : 0.12f, end ? steel : 0);
            pe_add_link(w, &(PeLinkDef){.a = prev, .b = b, .anchorX = x, .anchorY = Y(36), .length = 0.35f});
            prev = b;
        }
    }
    /* A bridge that breaks if you load it enough. */
    int planks = (int)(60 * sx + 0.5f);
    float bx = X(30), by = Y(14);
    PeId prev = 0;
    for (int i = 0; i < planks; i++) {
        PeId b = put(bx + 0.4f + 0.4f * (float)i, by, 0.19f, 0);
        pe_add_link(w, &(PeLinkDef){.a = prev, .b = b, .anchorX = bx, .anchorY = by, .length = 0.4f,
                                    .breakForce = 900});
        prev = b;
    }
    pe_add_link(w, &(PeLinkDef){.b = prev, .anchorX = bx + 0.4f * (float)(planks + 1), .anchorY = by,
                                .length = 0.4f, .breakForce = 900});
    /* Soft blobs: rings held open by springs. */
    int blobs = (int)(4 * sx / fine + 0.5f), around = 2 * (int)(12 * fine + 0.5f);
    float ring = 1.5f * fine;
    for (int k = 0; k < blobs; k++) {
        PeId id[24];
        float cx = X(34) + (float)k * (5.5f * fine), cy = Y(24);
        for (int i = 0; i < around; i++) {
            float a = (float)i * 6.2831853f / (float)around;
            id[i] = put(cx + ring * cosf(a), cy + ring * sinf(a), 0.18f, rubber);
        }
        for (int i = 0; i < around; i++) {
            pe_add_link(w, &(PeLinkDef){.a = id[i], .b = id[(i + 1) % around]});
            if (i < around / 2)
                pe_add_link(w, &(PeLinkDef){.a = id[i], .b = id[i + around / 2], .kind = PE_LINK_SPRING,
                                            .hertz = 4, .damping = 0.3f});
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
    int cols = (int)((w->width - 1) / 0.74f) + 1, rows = (int)((w->height - 1) / 0.79f) + 1;
    int n = many(4000);
    if (n > cols * rows) n = cols * rows;
    for (int i = 0; i < n; i++) {
        float r = rnd(0.1f, 0.2f);
        PeBodyDef d = pe_body_def(0.5f + (float)(i % cols) * 0.74f, 0.5f + (float)(i / cols) * 0.79f, r);
        d.vx = rnd(-6, 6);
        d.vy = rnd(-6, 6);
        pe_spawn(w, &d);
    }
}

static void scene_empty(void)
{
    reset("Empty");
}

static void scene_planets(void)
{
    reset("Attraction");
    w->gravityY = 0;
    w->angularDamping = 0;
    /* Lengths scale by s and the pull by s^3, so every orbit keeps its period. */
    float s = fminf(sx, sy), cx = X(30), cy = Y(20), pull = 400 * s * s * s;
    pe_add_attractor(w, &(PeAttractor){.x = cx, .y = cy, .strength = pull, .softening = 1 * s});
    PeId moon = 0;
    int n = many(2500);
    for (int i = 0; i < n; i++) { /* a ring on circular orbits, and one moon */
        float r = i ? rnd(6, 15) * s : 17.5f * s, a = rnd(0, 6.2831853f), v = sqrtf(pull / r);
        float radius = i ? rnd(0.1f, 0.15f) : 0.2f;
        PeBodyDef d = pe_body_def(cx + r * cosf(a), cy + r * sinf(a), radius);
        d.vx = -v * sinf(a);
        d.vy = v * cosf(a);
        d.material = (uint8_t)(i ? 0 : steel);
        PeId id = pe_spawn(w, &d);
        if (i == 0) moon = id;
    }
    pe_add_attractor(w, &(PeAttractor){.strength = 25 * s * s * s, .softening = 0.5f * s, .body = moon});
}

static void scene_water(void)
{
    reset("Water and wind");
    pe_add_zone(w, &(PeZone){.kind = PE_ZONE_FLUID, .x1 = w->width, .y1 = Y(14), .drag = 1.5f, .density = 1.3f});
    pe_add_zone(w, &(PeZone){.kind = PE_ZONE_WIND, .x0 = X(40), .y0 = Y(14), .x1 = w->width, .y1 = Y(26),
                             .vx = -8 * fine, .drag = 1});
    block(many(3000), X(5), Y(18), 50 * sx); /* steel sinks, the rest floats */
    put(X(12), Y(36), 2 * fine, 0);
    put(X(30), Y(36), 1 * fine, rubber);
    put(X(48), Y(36), 1.5f * fine, steel);
}

static void scene_machines(void)
{
    reset("Belts, motors and an air lift");
    /* Zigzag belts carry everything down to a jet of air that lifts it again. */
    static const float belts[][5] = {
        {4, 34, 48, 31, 6}, {56, 25, 14, 22, 6}, {8, 16, 48, 13, 6}, {60, 5, 4, 2, 7}};
    for (int i = 0; i < 4; i++)
        pe_set_belt(w, pe_add_segment(w, X(belts[i][0]), Y(belts[i][1]), X(belts[i][2]), Y(belts[i][3]), 0),
                    belts[i][4] * fine);
    pe_add_segment(w, X(4), Y(34), X(4), Y(5), 0);
    pe_add_segment(w, 0, Y(37), X(3), w->height, 0);
    pe_add_zone(w, &(PeZone){.kind = PE_ZONE_WIND, .x0 = 0, .y0 = 0, .x1 = X(4), .y1 = Y(37), .vx = 0,
                             .vy = 20 * fine, .drag = 4});
    block(many(1200), X(8), Y(35), 38 * sx);
    int carts = (int)(8 * sx / fine + 0.5f);
    for (int i = 0; i < carts; i++) { /* two-wheeled carts that drive against the belt */
        float x = X(22) + (float)i * (3 * fine);
        PeId a = put(x, Y(27), 0.2f, rubber), b = put(x + 1 * fine, Y(27), 0.2f, rubber);
        pe_add_link(w, &(PeLinkDef){.a = a, .b = b});
        pe_set_motor(w, a, -60, 0.5f);
        pe_set_motor(w, b, -60, 0.5f);
    }
}

static void (*const scenes[SCENE_COUNT])(void) = {
    [SCENE_PILE] = scene_pile,       [SCENE_FUNNEL] = scene_funnel,   [SCENE_LINKS] = scene_links,
    [SCENE_GAS] = scene_gas,         [SCENE_EMPTY] = scene_empty,     [SCENE_PLANETS] = scene_planets,
    [SCENE_WATER] = scene_water,     [SCENE_MACHINES] = scene_machines};

SceneConfig scene_native(uint32_t seed)
{
    return (SceneConfig){.width = WORLD_W, .height = WORLD_H, .circles = 0, .seed = seed};
}

bool scene_load(PeWorld *world, int index, const SceneConfig *cfg)
{
    if (index < 0 || index >= SCENE_COUNT) return false;
    if (!pe_init(world, cfg->width, cfg->height)) return false;
    w = world;
    sx = cfg->width / WORLD_W;
    sy = cfg->height / WORLD_H;
    fine = fminf(fmaxf(sx, 0.5f), 1.0f); /* 1 at most: blob rings hold 24 circles */
    area = sx * sy;
    wanted = cfg->circles;
    pcg32_seed(&rng, cfg->seed);
    scenes[index]();
    return true;
}

const char *scene_name(void)
{
    return sceneName;
}

void spawn_burst(PeWorld *world, float x, float y)
{
    w = world;
    if (!(x > 0.5f && x < w->width - 0.5f && y > 0.5f && y < w->height - 0.5f)) return;
    for (int i = 0; i < 4; i++) {
        float dx = rnd(-0.5f, 0.5f), dy = rnd(-0.5f, 0.5f), r = rnd(SMALL, LARGE);
        put(x + dx, y + dy, r, any_material());
    }
}
