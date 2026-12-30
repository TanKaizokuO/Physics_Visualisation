/* demo.c: the circle engine pe behind the interface in shared/demo.h.
 *
 * Scenes, tools and the colour data are the native demo's own (engines/circles/demo: scenes.c,
 * controls.c, track.c), so the browser and the native window run the same code. This file adds
 * what a page needs: a small world for phones, a pick that suits fingers, the parameter table,
 * and packing the world into layers once per frame. */
#include "circles.h"
#include "demo.h"
#include "demo_kit.h"
#include "rng.h"

#include "../../engines/circles/demo/pe_demo.h"

#include <math.h>
#include <string.h>

/* ---- worlds and scenes ---------------------------------------------------- */

/* The two worlds of SPEC 9.2. A phone shows the small one: 15 m across 390 CSS pixels gives
 * circles of 0.1 to 0.2 m a radius of 2.6 to 5.2 px. */
typedef struct WorldSize {
    float width, height;
    /* Touch pick reach, in metres (CIR-4). The adapter cannot see pixels, so "22 CSS pixels"
     * becomes 22/390 of the width, which is 22 px when the small world fills a 390 px phone.
     * The large world is for a mouse on a laptop: 8 px of a 1,200 px wide canvas. */
    float pick;
    float blastRadius, blastSpeed; /* Explode: metres, m/s */
} WorldSize;

static const WorldSize worlds[2] = {
    [CIRCLES_LARGE] = {60, 40, 60 * 8.0f / 1200, 6, 22},
    [CIRCLES_SMALL] = {15, 10, 15 * 22.0f / 390, 2.5f, 12},
};

/* Loose circles per scene and world. Chosen so physics stays near 8 ms a frame (CIR-6), but
 * these are estimates from the native benchmark, not measurements: see README.md. In the large
 * world they are the native demo's counts. The small funnel and belts hold what fits below the
 * ceiling. 0 means the native count scaled by area: 2,500 / 16 = 156 for the small Attraction,
 * which keeps the native density. Ropes has no loose circles. */
typedef struct WebScene {
    int scene;      /* SCENE_* of engines/circles/demo */
    int circles[2]; /* in the large and the small world */
} WebScene;

static const WebScene webScenes[CIRCLES_SCENES] = {
    [CIRCLES_FUNNEL] = {SCENE_FUNNEL, {3000, 120}},
    [CIRCLES_ROPES] = {SCENE_LINKS, {0, 0}},
    [CIRCLES_ATTRACTION] = {SCENE_PLANETS, {2500, 0}},
    [CIRCLES_BELTS] = {SCENE_MACHINES, {1200, 66}},
    [CIRCLES_BIG_PILE] = {SCENE_PILE, {10000, 700}},
};

/* ---- parameters ------------------------------------------------------------ */

#define DEG (3.14159265f / 180.0f)

static DemoParam params[CIRCLES_PARAMS] = {
    /*                      min  max                 value      default    restart integer */
    [CIRCLES_P_TOOL] = {0, TOOL_COUNT - 1, TOOL_HAND, TOOL_HAND, 0, 1},
    [CIRCLES_P_WORLD] = {0, 1, CIRCLES_LARGE, CIRCLES_LARGE, 1, 1},
    [CIRCLES_P_GRAVITY] = {0, 30, 9.81f, 9.81f, 0, 0},
    [CIRCLES_P_DIRECTION] = {-180, 180, 0, 0, 0, 0},
    [CIRCLES_P_BOUNCE] = {0, 1, 0.2f, 0.2f, 0, 0},
    [CIRCLES_P_FRICTION] = {0, 2, 0.5f, 0.5f, 0, 0},
    [CIRCLES_P_COLOUR] = {0, COLOUR_COUNT - 1, COLOUR_MATERIAL, COLOUR_MATERIAL, 0, 1},
};

static const char info[] =
    "{\"abi\":2,\"id\":\"circles\",\"name\":\"Circles\","
    "\"summary\":\"Thousands of circles that pile up, roll, bounce and hang from ropes, solved sixty "
    "times a second.\","
    "\"hint\":\"Drag a circle to throw it\","
    "\"about\":\"pe is a small C11 engine for circles. Each 1/60 s step is cut into four substeps of "
    "sequential impulses, warm-started from the last step's contacts. Contacts are coloured into groups "
    "that share no circle, so eight are solved at once with SIMD. Overlap is removed by moving circles, "
    "never by adding speed, so deep piles rest without jitter, and still groups fall asleep and cost "
    "nothing. Ropes, rods, springs, breakable links, attractors, belts, motors and wind run in the same "
    "solver. Known limits: very deep piles settle slowly, and many circles striking one light circle in "
    "the same step can gain energy.\","
    "\"world\":{\"x0\":0,\"y0\":0,\"x1\":60,\"y1\":40},"
    "\"scenes\":[{\"id\":0,\"name\":\"Funnel and pegs\"},{\"id\":1,\"name\":\"Ropes and bridge\"},"
    "{\"id\":2,\"name\":\"Attraction\"},{\"id\":3,\"name\":\"Belts and motors\"},"
    "{\"id\":4,\"name\":\"Big pile\",\"laptop_only\":true}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Hand\",\"Wall\",\"Rope\",\"Erase\"],"
    "\"default\":0},"
    "{\"id\":1,\"name\":\"World\",\"kind\":\"choice\",\"options\":[\"Large 60 x 40 m\",\"Small 15 x 10 m\"],"
    "\"default\":0,\"restart\":true,\"touch\":1},"
    "{\"id\":2,\"name\":\"Gravity\",\"kind\":\"range\",\"unit\":\"m/s\\u00b2\",\"min\":0,\"max\":30,"
    "\"step\":0.1,\"default\":9.81},"
    "{\"id\":3,\"name\":\"Gravity direction\",\"kind\":\"range\",\"unit\":\"\\u00b0\",\"min\":-180,"
    "\"max\":180,\"step\":1,\"default\":0},"
    "{\"id\":4,\"name\":\"Bounce\",\"kind\":\"range\",\"unit\":\"\",\"min\":0,\"max\":1,\"step\":0.05,"
    "\"default\":0.2},"
    "{\"id\":5,\"name\":\"Friction\",\"kind\":\"range\",\"unit\":\"\",\"min\":0,\"max\":2,\"step\":0.05,"
    "\"default\":0.5},"
    "{\"id\":6,\"name\":\"Colour\",\"kind\":\"choice\",\"options\":[\"Material\",\"Speed\",\"Pressure\"],"
    "\"default\":0}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Hand\",\"hint\":\"Drag a circle and let go to throw it\"},"
    "{\"id\":1,\"name\":\"Wall\",\"hint\":\"Drag to draw a wall; its ends snap to the box and to other "
    "walls\"},"
    "{\"id\":2,\"name\":\"Rope\",\"hint\":\"Drag to lay a rope, pinned where you start; with the right "
    "button it hangs loose\"},"
    "{\"id\":3,\"name\":\"Erase\",\"hint\":\"Drag over circles and walls to remove them\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Explode\"},{\"id\":1,\"name\":\"Drop circles\"}],"
    "\"metrics\":[{\"name\":\"Circles\",\"unit\":\"\"},{\"name\":\"Awake\",\"unit\":\"\"},"
    "{\"name\":\"Contacts\",\"unit\":\"\"},{\"name\":\"Physics\",\"unit\":\"ms\"}]}";

/* ---- state ----------------------------------------------------------------- */

static PeWorld world; /* about 15 MiB, static: nothing is allocated after start (MEM-2) */

static struct {
    bool ready;
    int size;                 /* CIRCLES_LARGE or CIRCLES_SMALL, as loaded */
    Controls controls;
    DemoStepper stepper;
    DemoPointerState pointer; /* the first pointer only: the engine has one tool position */
    Rng rng;                  /* Drop circles */
    bool spraying;            /* secondary button held: a few new circles every call */
    bool loose;               /* the stroke began with the secondary button */
    bool dirty;               /* something was set or touched since the last frame */
    int quiet;                /* frames in a row in which nothing moved */
    float physicsMs;          /* smoothed wall time of one call's steps */
    DemoFrame frame;
} g;

/* Frame data: packed floats, only live items (IF-3). Line widths are in metres. */
#define MAX_WALLS (PE_MAX_SEGMENTS + 4 * PE_MAX_ZONES)
#define MAX_MARKS 2048
#define MAX_GHOST_LINES 4
#define MAX_GHOST_POINTS (MAX_ROPE + 2)
#define WALL_WIDTH 0.1f  /* 2 to 2.6 px at either world's usual scale */
#define LINK_WIDTH 0.05f
#define GHOST_WIDTH 0.06f
#define BELT_MARK 0.08f  /* radius of the markers that travel with a belt */
#define QUIET_FRAMES 4   /* frames drawn after everything stops, so the last blend is shown */

static float bodyData[PE_MAX_BODIES * DEMO_POINT_FLOATS];
static float wallData[MAX_WALLS * DEMO_LINE_FLOATS];
static float linkData[PE_MAX_LINKS * DEMO_LINE_FLOATS];
static float loadData[PE_MAX_LINKS * DEMO_LINE_FLOATS];
static float markData[MAX_MARKS * DEMO_POINT_FLOATS];
static float ghostLineData[MAX_GHOST_LINES * DEMO_LINE_FLOATS];
static float ghostPointData[MAX_GHOST_POINTS * DEMO_POINT_FLOATS];

PeWorld *circles_world(void)
{
    return &world;
}

static float clamp01(float v)
{
    return v > 0 ? (v < 1 ? v : 1) : 0; /* NaN becomes 0 */
}

static int put_line(float *data, int n, int max, float x0, float y0, float x1, float y1, float width,
                    float value, int style)
{
    if (n >= max) return n;
    float *o = data + n * DEMO_LINE_FLOATS;
    o[0] = x0;
    o[1] = y0;
    o[2] = x1;
    o[3] = y1;
    o[4] = width;
    o[5] = value;
    o[6] = (float)style;
    return n + 1;
}

static int put_point(float *data, int n, int max, float x, float y, float radius, float angle, float value,
                     int style)
{
    if (n >= max) return n;
    float *o = data + n * DEMO_POINT_FLOATS;
    o[0] = x;
    o[1] = y;
    o[2] = radius;
    o[3] = angle;
    o[4] = value;
    o[5] = (float)style;
    return n + 1;
}

static bool near_wall(float x, float y, float reach)
{
    for (int i = 0; i < world.segmentCount; i++)
        if (world.segment[i].active && segment_distance(&world.segment[i], x, y) < reach) return true;
    return false;
}

/* ---- settings ---------------------------------------------------------------- */

static void apply_gravity(void)
{
    gravity_set(&g.controls, &world, params[CIRCLES_P_GRAVITY].value,
                params[CIRCLES_P_DIRECTION].value * DEG);
}

/* The sliders show the default material's values; every other material moves by the same
 * amount, as with the native demo's keys. */
static void apply_materials(void)
{
    const PeMaterial *base = &g.controls.base[0];
    material_set(&g.controls, &world, params[CIRCLES_P_BOUNCE].value - base->restitution,
                 params[CIRCLES_P_FRICTION].value - base->friction);
}

/* ---- tools and actions --------------------------------------------------------- */

/* Pointer events only record; this acts on them once per demo_advance (IF-2), in the order
 * they can have happened: the end of a stroke, a new press, the drag, a release. */
static void apply_pointer(void)
{
    DemoPointerState *p = &g.pointer;
    Controls *c = &g.controls;
    if (c->held && p->released) { /* the stroke ended, perhaps with a new one begun */
        tool_move(c, &world, p->x, p->y);
        tool_release(c, &world, g.loose);
    }
    if (p->released) g.spraying = false;
    if (p->pressed) {
        bool secondary = p->press_buttons == DEMO_BUTTON_SECONDARY;
        g.loose = secondary;
        /* The right button sprays circles, as on the native demo, except that with the rope
         * it lays a loose rope (the native demo's shift key). */
        if (secondary && c->tool != TOOL_ROPE) g.spraying = true;
        else tool_press(c, &world, p->press_x, p->press_y);
    }
    if (c->held) tool_move(c, &world, p->x, p->y);
    if (c->held && !p->down) tool_release(c, &world, g.loose); /* pressed and let go in between */
    if (g.spraying) {
        spawn_burst(&world, p->x, p->y);
        if (!p->down) g.spraying = false;
    }
    demo_kit_pointer_consume(p);
}

/* Where the pointer last was on the world, so the blast lands where the visitor is playing;
 * before any pointer, low in the middle, where things pile up. */
static void explode(void)
{
    const WorldSize *ws = &worlds[g.size];
    const DemoPointerState *p = &g.pointer;
    float x = world.width * 0.5f, y = world.height * 0.25f;
    if (p->active && p->x >= 0 && p->x <= world.width && p->y >= 0 && p->y <= world.height) {
        x = p->x;
        y = p->y;
    }
    pe_explode(&world, x, y, ws->blastRadius, ws->blastSpeed);
}

/* Two rows of circles along the top, in the spots that are free. */
static void drop_circles(void)
{
    enum { MAX_SPOTS = 2 * 160 };
    float spotX[MAX_SPOTS], spotY[MAX_SPOTS];
    int cols = (int)((world.width - 0.6f) / 0.42f) + 1, n = 0;
    if (cols > MAX_SPOTS / 2) cols = MAX_SPOTS / 2;
    /* Every query first: they share one grid, which each spawn would make stale. Spots are
     * 0.42 m apart, so the new circles (0.2 m at most, moved 0.04 m) cannot overlap. */
    for (int row = 0; row < 2; row++)
        for (int i = 0; i < cols; i++) {
            float x = 0.3f + 0.42f * (float)i, y = world.height - 0.3f - 0.42f * (float)row;
            PeId taken[1];
            if (pe_query_circle(&world, x, y, 0.25f, taken, 1) > 0 || near_wall(x, y, 0.25f)) continue;
            spotX[n] = x;
            spotY[n] = y;
            n++;
        }
    for (int i = 0; i < n; i++) {
        /* One draw per statement, so every compiler draws in the same order. */
        float jitter = rng_range(&g.rng, -0.04f, 0.04f);
        float radius = rng_range(&g.rng, 0.1f, 0.2f);
        int pick = rng_int(&g.rng, 0, 5);
        PeBodyDef d = pe_body_def(spotX[i] + jitter, spotY[i], radius);
        /* The scenes' mix: half the default material, then steel, rubber and ice (1, 2, 3). */
        d.material = (uint8_t)(pick < 3 ? 0 : pick - 2);
        if (!pe_spawn(&world, &d)) return;
    }
}

static void step_once(void *ctx)
{
    (void)ctx;
    track_before_step(&world); /* TIME-4: frames blend from here to the new state */
    pe_step(&world);
    track_after_step(&world);
}

/* ---- the interface --------------------------------------------------------------- */

int demo_abi(void)
{
    return DEMO_ABI;
}

const char *demo_info(void)
{
    return info;
}

int demo_init(uint32_t seed, int scene)
{
    if (scene < 0 || scene >= CIRCLES_SCENES) return 0;
    int size = params[CIRCLES_P_WORLD].value > 0.5f ? CIRCLES_SMALL : CIRCLES_LARGE;
    const WorldSize *ws = &worlds[size];
    SceneConfig cfg = {.width = ws->width, .height = ws->height,
                       .circles = webScenes[scene].circles[size], .seed = seed};
    g.ready = scene_load(&world, webScenes[scene].scene, &cfg);
    if (!g.ready) return 0;
    g.size = size;

    Controls *c = &g.controls;
    controls_scene(c, &world);
    c->tool = (Tool)(int)params[CIRCLES_P_TOOL].value;
    c->pickRadius = ws->pick;
    /* Gravity belongs to the scene (Attraction has none), so its sliders follow it. */
    params[CIRCLES_P_GRAVITY].value = fminf(fmaxf(c->gravSize, 0), 30);
    params[CIRCLES_P_DIRECTION].value = 0;
    /* Bounce and friction belong to the visitor and carry over. Leave the scene's materials
     * untouched when they already match, so a fresh start is exactly the scene. */
    if (params[CIRCLES_P_BOUNCE].value != c->base[0].restitution ||
        params[CIRCLES_P_FRICTION].value != c->base[0].friction)
        apply_materials();

    track_reset();
    track_before_step(&world); /* nothing to blend from yet */
    demo_kit_stepper_reset(&g.stepper, (double)PE_DT);
    rng_seed(&g.rng, ((uint64_t)seed << 32) | 0x63697263u); /* "circ": not the scenes' stream */
    /* A press made before the reset must not act on the new scene; wait for the next one. */
    demo_kit_pointer_consume(&g.pointer);
    g.spraying = g.loose = false;
    g.dirty = true;
    g.quiet = 0;
    g.physicsMs = 0;
    return 1;
}

float demo_advance(float seconds, float budget_ms)
{
    if (!g.ready) return 0.0f;
    apply_pointer();
    float done = demo_kit_advance(&g.stepper, seconds, budget_ms, step_once, NULL);
    if (g.stepper.last_steps > 0) g.physicsMs += (g.stepper.last_ms - g.physicsMs) * 0.1f;
    return done;
}

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id != 0) return; /* the first finger or the mouse (TCH-4) */
    demo_kit_pointer(&g.pointer, x, y, buttons);
    g.dirty = true;
}

void demo_set_param(int id, float value)
{
    if (!demo_kit_param_set(params, CIRCLES_PARAMS, id, value)) return;
    g.dirty = true;
    if (!g.ready) return; /* kept: demo_init applies it */
    switch (id) {
    case CIRCLES_P_TOOL:
        tool_select(&g.controls, &world, (Tool)(int)params[id].value);
        break;
    case CIRCLES_P_GRAVITY:
    case CIRCLES_P_DIRECTION:
        apply_gravity();
        break;
    case CIRCLES_P_BOUNCE:
    case CIRCLES_P_FRICTION:
        apply_materials();
        break;
    default: /* World takes effect at the next demo_init; Colour is read by demo_frame */
        break;
    }
}

float demo_get_param(int id)
{
    return demo_kit_param_get(params, CIRCLES_PARAMS, id);
}

void demo_action(int id)
{
    if (!g.ready) return;
    if (id == CIRCLES_A_EXPLODE) explode();
    else if (id == CIRCLES_A_DROP) drop_circles();
    else return;
    g.dirty = true;
}

/* ---- the frame ---------------------------------------------------------------------- */

static void pack_walls(DemoLayer *l)
{
    int n = 0;
    for (int i = 0; i < world.segmentCount; i++) {
        const PeSegment *s = &world.segment[i];
        if (!s->active) continue;
        float value = world.belt[i] != 0 ? 1.0f : 0.8f; /* belts a little brighter */
        n = put_line(wallData, n, MAX_WALLS, s->ax, s->ay, s->bx, s->by, WALL_WIDTH, value, DEMO_STYLE_NORMAL);
    }
    for (int i = 0; i < world.zoneSlots; i++) { /* wind and water: dashed outlines */
        if (!world.zoneOn[i]) continue;
        const PeZone *z = &world.zone[i];
        float v = z->kind == PE_ZONE_FLUID ? 0.6f : 0.4f;
        n = put_line(wallData, n, MAX_WALLS, z->x0, z->y0, z->x1, z->y0, LINK_WIDTH, v, DEMO_STYLE_DASHED);
        n = put_line(wallData, n, MAX_WALLS, z->x1, z->y0, z->x1, z->y1, LINK_WIDTH, v, DEMO_STYLE_DASHED);
        n = put_line(wallData, n, MAX_WALLS, z->x1, z->y1, z->x0, z->y1, LINK_WIDTH, v, DEMO_STYLE_DASHED);
        n = put_line(wallData, n, MAX_WALLS, z->x0, z->y1, z->x0, z->y0, LINK_WIDTH, v, DEMO_STYLE_DASHED);
    }
    demo_kit_layer(l, DEMO_LINES, n, wallData, DEMO_PAL_MONO, 0);
}

static void pack_links(DemoLayer *links, DemoLayer *loads, float alpha)
{
    int substeps = world.substeps < 1 ? 1 : world.substeps > 16 ? 16 : world.substeps;
    float h = PE_DT / (float)substeps;
    int n = 0, m = 0;
    for (int i = 0; i < world.linkSlots; i++) {
        const PeLink *k = &world.link[i];
        if (!k->active) continue;
        /* An anchored link hangs from a wall slot, which sits still at the origin; the anchor
         * is its offset. */
        float ax = 0, ay = 0, bx, by, angle;
        if (k->a < PE_MAX_BODIES) track_position(&world, k->a, alpha, &ax, &ay, &angle);
        track_position(&world, k->b, alpha, &bx, &by, &angle);
        ax += k->ox;
        ay += k->oy;
        if (k->breakForce > 0) {
            /* peak is the largest impulse of one substep in the last step, and the link breaks
             * once it passes breakForce * h: show how close it came. */
            float load = clamp01(k->peak / (k->breakForce * h));
            m = put_line(loadData, m, PE_MAX_LINKS, ax, ay, bx, by, LINK_WIDTH, load, DEMO_STYLE_NORMAL);
        } else {
            int style = k->kind == PE_LINK_SPRING ? DEMO_STYLE_DASHED : DEMO_STYLE_NORMAL;
            n = put_line(linkData, n, PE_MAX_LINKS, ax, ay, bx, by, LINK_WIDTH, 0.72f, style);
        }
    }
    demo_kit_layer(links, DEMO_LINES, n, linkData, DEMO_PAL_HEAT, 0);
    demo_kit_layer(loads, DEMO_LINES, m, loadData, DEMO_PAL_STRESS, 0);
}

static void pack_bodies(DemoLayer *l, float alpha)
{
    static const int palette[COLOUR_COUNT] = {DEMO_PAL_MATERIAL, DEMO_PAL_SPEED, DEMO_PAL_STRESS};
    int colour = (int)params[CIRCLES_P_COLOUR].value;
    float scale = track_pressure_scale();
    int dragged = world.drag.active ? world.drag.slot : -1;
    int n = 0;
    for (int slot = 0; slot < world.slotCount; slot++) {
        PeId id = pe_id_at(&world, slot);
        if (!id) continue; /* IF-3: empty slots never reach the page */
        const PeBody *b = &world.body[slot];
        float x, y, angle;
        track_position(&world, slot, alpha, &x, &y, &angle);
        float value;
        if (colour == COLOUR_SPEED) {
            value = clamp01(sqrtf(b->vx * b->vx + b->vy * b->vy) / SPEED_TOP);
        } else if (colour == COLOUR_PRESSURE) {
            value = clamp01(sqrtf(track_pressure(slot) / scale)); /* square root: light loads show */
        } else {
            value = (float)world.material[slot] / 15.0f; /* DEMO_PAL_MATERIAL takes round(value * 15) */
        }
        int style = slot == dragged             ? DEMO_STYLE_SELECTED
                    : pe_is_asleep(&world, id) ? DEMO_STYLE_STATIC
                                               : DEMO_STYLE_NORMAL;
        n = put_point(bodyData, n, PE_MAX_BODIES, x, y, b->radius, angle, value, style);
    }
    demo_kit_layer(l, DEMO_POINTS, n, bodyData, palette[colour], DEMO_FLAG_RING);
}

static void pack_marks(DemoLayer *l, float alpha)
{
    int n = 0;
    /* Belts: a marker every metre, moving with the surface. Taken at the blended time, so they
     * move as smoothly as the circles. */
    double t = ((double)world.stepCount - 1.0 + (double)alpha) * (double)PE_DT;
    for (int i = 0; i < world.segmentCount; i++) {
        const PeSegment *s = &world.segment[i];
        float speed = world.belt[i];
        if (!s->active || speed == 0) continue;
        float ex = s->bx - s->ax, ey = s->by - s->ay, len = sqrtf(ex * ex + ey * ey);
        float shift = (float)fmod(t * (double)speed, 1.0);
        if (shift < 0) shift += 1;
        for (float d = shift; d < len; d += 1)
            n = put_point(markData, n, MAX_MARKS, s->ax + ex * d / len, s->ay + ey * d / len, BELT_MARK, 0, 0.8f,
                          DEMO_STYLE_NORMAL);
    }
    /* Attractors: a soft glow as wide as the core where their pull is softened. */
    for (int i = 0; i < world.attractorSlots; i++) {
        if (!world.attractorOn[i]) continue;
        const PeAttractor *a = &world.attractor[i];
        float x = a->x, y = a->y, angle;
        if (a->body) {
            if (!pe_get(&world, a->body)) continue;
            track_position(&world, (int)(a->body & 0xFFFF), alpha, &x, &y, &angle);
        }
        n = put_point(markData, n, MAX_MARKS, x, y, 1.5f * a->softening, 0, 0.85f, DEMO_STYLE_GHOST);
    }
    /* Motors: a small dot on each driven wheel; the ring's spoke already shows it turn. */
    for (int i = 0; i < world.motorCount; i++) {
        const PeMotor *mo = &world.motor[i];
        const PeBody *b = pe_get(&world, mo->body);
        if (!b) continue;
        float x, y, angle;
        track_position(&world, (int)(mo->body & 0xFFFF), alpha, &x, &y, &angle);
        n = put_point(markData, n, MAX_MARKS, x, y, 0.45f * b->radius, 0, 0.6f, DEMO_STYLE_GHOST);
    }
    demo_kit_layer(l, DEMO_POINTS, n, markData, DEMO_PAL_HEAT, 0);
}

/* What the current tool would do. Previews end at the latest pointer position, which is
 * fresher than the one the tool last acted on. */
static void pack_ghosts(DemoLayer *lines, DemoLayer *points, float alpha)
{
    const Controls *c = &g.controls;
    float px = g.pointer.x, py = g.pointer.y;
    int n = 0, m = 0;
    if (world.drag.active) { /* the hand's spring, from the circle to the pointer */
        float x, y, angle;
        track_position(&world, world.drag.slot, alpha, &x, &y, &angle);
        n = put_line(ghostLineData, n, MAX_GHOST_LINES, x, y, world.drag.tx, world.drag.ty, GHOST_WIDTH, 1,
                     DEMO_STYLE_GHOST);
    }
    if (c->held && c->tool == TOOL_WALL) {
        float ax = c->x0, ay = c->y0, bx = px, by = py;
        snap_point(&world, &ax, &ay);
        snap_point(&world, &bx, &by);
        n = put_line(ghostLineData, n, MAX_GHOST_LINES, ax, ay, bx, by, WALL_WIDTH, 1, DEMO_STYLE_GHOST);
        m = put_point(ghostPointData, m, MAX_GHOST_POINTS, bx, by, 0.15f, 0, 1, DEMO_STYLE_GHOST);
    } else if (c->held && c->tool == TOOL_ROPE) {
        float xs[MAX_ROPE], ys[MAX_ROPE];
        int k = rope_plan(&world, c->x0, c->y0, px, py, xs, ys);
        n = put_line(ghostLineData, n, MAX_GHOST_LINES, c->x0, c->y0, px, py, GHOST_WIDTH, 1, DEMO_STYLE_GHOST);
        for (int i = 0; i < k; i++)
            m = put_point(ghostPointData, m, MAX_GHOST_POINTS, xs[i], ys[i], ROPE_RADIUS, 0, 1, DEMO_STYLE_GHOST);
    } else if (c->held && c->tool == TOOL_ERASE) {
        m = put_point(ghostPointData, m, MAX_GHOST_POINTS, px, py, ERASE_RADIUS, 0, 1, DEMO_STYLE_GHOST);
    }
    demo_kit_layer(lines, DEMO_LINES, n, ghostLineData, DEMO_PAL_MONO, 0);
    demo_kit_layer(points, DEMO_POINTS, m, ghostPointData, DEMO_PAL_MONO, 0);
}

static bool belts_turning(void)
{
    for (int i = 0; i < world.segmentCount; i++)
        if (world.segment[i].active && world.belt[i] != 0) return true;
    return false;
}

const DemoFrame *demo_frame(void)
{
    DemoFrame *f = &g.frame;
    f->metric_count = 4;
    f->chart_count = 0;
    if (!g.ready) {
        memset(f->metrics, 0, sizeof f->metrics);
        f->changed = 1;
        f->layer_count = 0;
        f->sim_time = 0;
        f->view[0] = f->view[1] = 0;
        f->view[2] = worlds[CIRCLES_LARGE].width;
        f->view[3] = worlds[CIRCLES_LARGE].height;
        return f;
    }

    float alpha = demo_kit_alpha(&g.stepper);
    f->view[0] = 0;
    f->view[1] = 0;
    f->view[2] = world.width;
    f->view[3] = world.height;
    f->sim_time = (float)g.stepper.sim_time;

    pack_walls(&f->layers[CIRCLES_L_WALLS]);
    pack_links(&f->layers[CIRCLES_L_LINKS], &f->layers[CIRCLES_L_LOADS], alpha);
    pack_bodies(&f->layers[CIRCLES_L_BODIES], alpha);
    pack_marks(&f->layers[CIRCLES_L_MARKS], alpha);
    pack_ghosts(&f->layers[CIRCLES_L_GHOST_LINES], &f->layers[CIRCLES_L_GHOST_POINTS], alpha);
    f->layer_count = CIRCLES_LAYERS;

    f->metrics[0] = (float)world.bodyCount;
    f->metrics[1] = (float)world.awakeCount;
    f->metrics[2] = (float)world.stats.contacts;
    f->metrics[3] = g.physicsMs;

    /* Unchanged once nothing can move: every circle asleep, no pointer down, no belt turning
     * and nothing set (WAT-8 for circles). A few frames more after that, so the picture drawn
     * last is the settled state rather than a blend half way into the final step. */
    bool busy = g.dirty || world.awakeCount > 0 || g.pointer.down || belts_turning();
    if (busy) g.quiet = 0;
    else if (g.quiet <= QUIET_FRAMES) g.quiet++;
    f->changed = g.quiet <= QUIET_FRAMES;
    g.dirty = false;
    return f;
}
