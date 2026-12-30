/* demo.c: the tearing cloth demo (SPEC 10.3) behind shared/demo.h.
 *
 * The physics is cloth.c, a small XPBD solver written for this demo rather
 * than the circle engine's ropes. The spec says to try the ropes first and to
 * switch to XPBD if threads stretch more than 5%; see README.md for why the
 * XPBD solver was chosen directly.
 *
 * World units are metres; the view is 16 x 9 m with y up. Fixed steps of
 * 1/60 s, each split into CLOTH_SUBSTEPS substeps, with positions blended
 * between the last two steps for drawing (TIME-4).
 *
 * Layers, in drawing order:
 *   0 fixtures  DEMO_LINES, palette MONO, style STATIC: curtain rod, flag pole,
 *               net posts
 *   1 fill      DEMO_TRIANGLES, palette MONO: two triangles per cell, each
 *               shown while all three of its links are whole
 *   2 threads   DEMO_LINES, palette STRESS: value = force / breaking force
 *   3 nodes     DEMO_POINTS, palette MONO: pinned nodes STATIC, the held node
 *               SELECTED
 *   4 discs     DEMO_POINTS, palette MATERIAL: the circles
 *   5 ghost     DEMO_POINTS, palette MATERIAL, style GHOST: the circle being
 *               aimed with the Throw tool
 *   6 guide     DEMO_LINES, palette MONO: the throw's aim (DASHED) or the
 *               last stroke of the Cut tool (GHOST)
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "cloth.h"
#include "demo.h"
#include "demo_kit.h"
#include "rng.h"

/* ---- Fixed choices -------------------------------------------------------------- */

#define WORLD_W 16.0f
#define WORLD_H 9.0f
#define STEP    (1.0 / 60.0)

#define SHEET_NX 40 /* SPEC 10.3: 40 x 25 nodes for the curtain                */
#define SHEET_NY 25
#define FLAG_NX  28 /* the flag is smaller, so it streams clear of the floor    */
#define FLAG_NY  16
#define NET_NY   5  /* the net is a band as wide as the curtain                 */
#define NET_SPAN 8.5f /* m between the net's posts; its threads are 9.75 m long */
#define NET_DROP 1.0f /* m: the scene's circles start this far above the net    */
#define FLAG_WIND 18.0f /* m/s, set by the flag scene                           */

#define PICK_RADIUS  0.6f  /* m: how close a press must be to grab a node       */
#define THROW_GAIN   3.0f  /* 1/s: launch speed per metre dragged               */
#define THROW_MAX    20.0f /* m/s                                               */
#define THROW_RADIUS 0.35f
#define DROP_COUNT   4

#define THREAD_WIDTH  0.03f
#define NODE_DRAW     0.035f
#define PIN_DRAW      0.07f
#define FIXTURE_WIDTH 0.09f
#define FILL_VALUE    0.24f /* MONO brightness of the cloth                     */
#define NODE_VALUE    0.85f
#define FIXTURE_VALUE 0.55f
#define GHOST_VALUE   (9.0f / 15.0f)

enum { SCENE_CURTAIN, SCENE_FLAG, SCENE_NET, SCENE_COUNT };
enum { P_TOOL, P_STRENGTH, P_WIND, P_GRAVITY, P_COUNT };
enum { TOOL_PULL, TOOL_CUT, TOOL_THROW };
enum { A_RESET, A_DROP };
enum { L_FIXTURES, L_FILL, L_THREADS, L_NODES, L_DISCS, L_GHOST, L_GUIDE, L_COUNT };
enum { M_THREADS, M_TORN, M_PEAK, M_PHYSICS, M_COUNT };

#define MAX_FIXTURES 4

static const char INFO[] =
    "{\"abi\":2,\"id\":\"cloth\",\"name\":\"Tearing cloth\","
    "\"summary\":\"A sheet of threads to pull, cut and tear, with circles to throw at it.\","
    "\"hint\":\"Drag the cloth to pull it; yank hard to tear it\","
    "\"about\":\"A sheet of 40 by 25 nodes joined by threads, solved with XPBD (extended "
    "position-based dynamics): each 1/60 s step is split into 16 substeps, and every link is "
    "projected once per substep. Threads resist only stretching; soft diagonal and bending links "
    "keep the weave from folding up in its own plane. A thread breaks when the force it carries, "
    "read from its Lagrange multiplier as lambda/h^2 and averaged over a step, passes the "
    "strength setting. The tests compare a hanging chain with the exact catenary, the tension at "
    "the top of a chain with the weight below it, and the load that breaks a thread with its "
    "setting. Limits: the cloth lives in the plane and never collides with itself.\","
    "\"world\":{\"x0\":0,\"y0\":0,\"x1\":16,\"y1\":9},"
    "\"scenes\":[{\"id\":0,\"name\":\"Curtain\"},{\"id\":1,\"name\":\"Flag in wind\"},"
    "{\"id\":2,\"name\":\"Net\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Pull\",\"Cut\",\"Throw\"],"
    "\"default\":0},"
    "{\"id\":1,\"name\":\"Strength\",\"kind\":\"range\",\"unit\":\"N\",\"min\":2,\"max\":60,"
    "\"step\":0.5,\"default\":20,\"restart\":false},"
    "{\"id\":2,\"name\":\"Wind\",\"kind\":\"range\",\"unit\":\"m/s\",\"min\":0,\"max\":30,"
    "\"step\":0.5,\"default\":0,\"restart\":false},"
    "{\"id\":3,\"name\":\"Gravity\",\"kind\":\"range\",\"unit\":\"m/s\\u00b2\",\"min\":0,"
    "\"max\":20,\"step\":0.01,\"default\":9.81,\"restart\":false}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Pull\",\"hint\":\"Drag a point of the cloth; yank to tear\"},"
    "{\"id\":1,\"name\":\"Cut\",\"hint\":\"Swipe across threads to cut them\"},"
    "{\"id\":2,\"name\":\"Throw\",\"hint\":\"Drag to aim, let go to throw a circle\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Reset sheet\"},{\"id\":1,\"name\":\"Drop circles\"}],"
    "\"metrics\":[{\"name\":\"Threads\",\"unit\":\"\"},{\"name\":\"Torn\",\"unit\":\"\"},"
    "{\"name\":\"Peak load\",\"unit\":\"%\"},{\"name\":\"Physics\",\"unit\":\"ms\"}]}";

/* min, max, value, default, restart, integer. Static values, so set and get
 * work before demo_init. */
static DemoParam params[P_COUNT] = {
    [P_TOOL]     = {0.0f, 2.0f, 0.0f, 0.0f, 0, 1},
    [P_STRENGTH] = {2.0f, 60.0f, 20.0f, 20.0f, 0, 0},
    [P_WIND]     = {0.0f, 30.0f, 0.0f, 0.0f, 0, 0},
    [P_GRAVITY]  = {0.0f, 20.0f, 9.81f, 9.81f, 0, 0},
};

/* ---- State ---------------------------------------------------------------------- */

static Cloth cloth;

static struct {
    int         inited;
    int         scene;
    uint32_t    seed;
    Rng         rng;
    DemoStepper stepper;
    DemoPointerState ptr[DEMO_KIT_MAX_POINTERS];
    int   tool;               /* tool in use since the press, or -1             */
    float pressX, pressY;     /* where the Throw tool's press happened          */
    float cutX, cutY;         /* end of the cut so far                          */
    float trail[4];           /* last stroke of the cut, for the guide layer    */
    int   hasTrail;
    float fixture[MAX_FIXTURES][4];
    int   fixtureCount;
    int   dirty;              /* something changed since the last frame        */
} g = {.tool = -1};

static float fixtureBuf[MAX_FIXTURES * DEMO_LINE_FLOATS];
static float fillBuf[CLOTH_MAX_TRIS * DEMO_TRI_FLOATS];
static float threadBuf[CLOTH_MAX_LINKS * DEMO_LINE_FLOATS];
static float nodeBuf[CLOTH_MAX_NODES * DEMO_POINT_FLOATS];
static float discBuf[CLOTH_MAX_DISCS * DEMO_POINT_FLOATS];
static float ghostBuf[DEMO_POINT_FLOATS];
static float guideBuf[DEMO_LINE_FLOATS];
static DemoFrame frame;

Cloth *cloth_demo(void) { return &cloth; }

/* ---- Scenes --------------------------------------------------------------------- */

static void add_fixture(float x0, float y0, float x1, float y1)
{
    if (g.fixtureCount >= MAX_FIXTURES) return;
    float *f = g.fixture[g.fixtureCount++];
    f[0] = x0;
    f[1] = y0;
    f[2] = x1;
    f[3] = y1;
}

/* Circles dropped from the top of the world, one in each of DROP_COUNT bands
 * across the sheet so that they never start inside each other. */
static void drop_circles(int count)
{
    const float x0 = 3.2f, x1 = WORLD_W - 3.2f, band = (x1 - x0) / (float)count;
    for (int k = 0; k < count; k++) {
        float r = rng_range(&g.rng, 0.25f, 0.4f);
        float x = x0 + band * ((float)k + rng_range(&g.rng, 0.3f, 0.7f));
        float y = WORLD_H - r - 0.05f - (float)(k & 1) * 0.6f;
        cloth_add_disc(&cloth, x, y, 0.0f, 0.0f, r);
    }
}

/* Builds `scene` from scratch with the current parameter values. */
static void load_scene(int scene)
{
    cloth_reset(&cloth, WORLD_W, WORLD_H);
    rng_seed(&g.rng, ((uint64_t)g.seed << 4) ^ (uint64_t)scene);
    g.fixtureCount = 0;
    g.tool = -1;
    g.hasTrail = 0;

    const float strength = params[P_STRENGTH].value;
    const float width = (float)(SHEET_NX - 1) * CLOTH_SPACING; /* 9.75 m */
    ClothSheet s = {
        .nx = SHEET_NX, .ny = SHEET_NY, .dx = CLOTH_SPACING, .dy = CLOTH_SPACING,
        .breakForce = strength, .shearCompliance = CLOTH_SHEAR_COMPLIANCE,
        .bendCompliance = CLOTH_BEND_COMPLIANCE, .tris = 1,
    };
    int first;
    switch (scene) {
    case SCENE_CURTAIN:
        /* Hung by its whole top row from a rod. */
        s.x0 = 0.5f * (WORLD_W - width);
        s.yTop = 8.4f;
        first = cloth_build_sheet(&cloth, &s);
        for (int i = 0; i < SHEET_NX; i++) cloth_pin(&cloth, first + i);
        add_fixture(s.x0 - 0.3f, s.yTop, s.x0 + width + 0.3f, s.yTop);
        break;
    case SCENE_FLAG:
        /* Sewn to a pole along its left edge; the scene turns the wind on.
         * Each row then hangs from its own pin like a chain blown sideways,
         * so the flag streams out at an angle and the gusts ripple it. */
        s.nx = FLAG_NX;
        s.ny = FLAG_NY;
        s.x0 = 1.0f;
        s.yTop = 8.4f;
        first = cloth_build_sheet(&cloth, &s);
        for (int j = 0; j < FLAG_NY; j++) cloth_pin(&cloth, first + j * FLAG_NX);
        add_fixture(s.x0, 0.0f, s.x0, s.yTop + 0.3f);
        break;
    default: /* SCENE_NET */
        /* A band hung between two posts that stand closer than its length,
         * so it starts slack and sags into a hammock. A net has no bending
         * stiffness and no fill; its shear links rest at the laid-out
         * (squeezed) cell shape, so they start unstressed. */
        s.ny = NET_NY;
        s.x0 = 0.5f * (WORLD_W - NET_SPAN);
        s.dx = NET_SPAN / (float)(SHEET_NX - 1);
        s.yTop = 4.6f;
        s.bendCompliance = 0.0f;
        s.tris = 0;
        first = cloth_build_sheet(&cloth, &s);
        for (int j = 0; j < NET_NY; j++) {
            cloth_pin(&cloth, first + j * SHEET_NX);
            cloth_pin(&cloth, first + j * SHEET_NX + SHEET_NX - 1);
        }
        add_fixture(s.x0, 0.0f, s.x0, s.yTop + 0.2f);
        add_fixture(s.x0 + NET_SPAN, 0.0f, s.x0 + NET_SPAN, s.yTop + 0.2f);
        /* Three circles a short drop above the net, so it catches them at
         * the default strength; Drop circles sends more from the top. */
        for (int k = 0; k < 3; k++) {
            float r = rng_range(&g.rng, 0.25f, 0.35f);
            float x = WORLD_W * 0.5f + ((float)k - 1.0f) * 2.2f + rng_range(&g.rng, -0.3f, 0.3f);
            cloth_add_disc(&cloth, x, s.yTop + NET_DROP + r + (float)k * 0.7f, 0.0f, 0.0f, r);
        }
        break;
    }
}

/* ---- Tools (IF-1, IF-2) ------------------------------------------------------------- */

static void cancel_tool(void)
{
    if (g.tool == TOOL_PULL) cloth_release(&cloth);
    g.tool = -1;
    g.hasTrail = 0;
}

static void begin_tool(int tool, float x, float y)
{
    g.tool = -1;
    switch (tool) {
    case TOOL_PULL: {
        int node = cloth_nearest_node(&cloth, x, y, PICK_RADIUS);
        if (node < 0) return;
        cloth_grab(&cloth, node);
        cloth_grab_move(&cloth, x, y);
        break;
    }
    case TOOL_CUT:
        g.cutX = x;
        g.cutY = y;
        break;
    default: /* TOOL_THROW */
        g.pressX = x;
        g.pressY = y;
        break;
    }
    g.tool = tool;
}

static void drag_tool(float x, float y)
{
    if (g.tool == TOOL_PULL) {
        cloth_grab_move(&cloth, x, y);
    } else if (g.tool == TOOL_CUT) {
        if (x == g.cutX && y == g.cutY) return;
        cloth_cut(&cloth, g.cutX, g.cutY, x, y);
        g.trail[0] = g.cutX;
        g.trail[1] = g.cutY;
        g.trail[2] = x;
        g.trail[3] = y;
        g.hasTrail = 1;
        g.cutX = x;
        g.cutY = y;
    }
}

static void end_tool(float x, float y)
{
    if (g.tool == TOOL_PULL) {
        cloth_release(&cloth);
    } else if (g.tool == TOOL_THROW) {
        float vx = (x - g.pressX) * THROW_GAIN, vy = (y - g.pressY) * THROW_GAIN;
        float v = sqrtf(vx * vx + vy * vy);
        if (v > THROW_MAX) {
            vx *= THROW_MAX / v;
            vy *= THROW_MAX / v;
        }
        float r = THROW_RADIUS;
        float cx = fminf(fmaxf(g.pressX, r), WORLD_W - r), cy = fminf(fmaxf(g.pressY, r), WORLD_H - r);
        cloth_add_disc(&cloth, cx, cy, vx, vy, r);
    }
    g.tool = -1;
    g.hasTrail = 0;
}

/* Reads pointer 0 once per demo_advance. A press and release that both
 * happened since the last call still count as a tap. */
/* Pointer positions may lie anywhere; tools see them clamped to a margin
 * around the world, so no later product can overflow. */
static float clamp_x(float x) { return fminf(fmaxf(x, -1.0f), WORLD_W + 1.0f); }
static float clamp_y(float y) { return fminf(fmaxf(y, -1.0f), WORLD_H + 1.0f); }

static void apply_tools(void)
{
    DemoPointerState *p = &g.ptr[0];
    const float x = clamp_x(p->x), y = clamp_y(p->y);
    if (p->pressed) {
        /* A release and a new press since the last call: drop the old tool
         * first (its release point is gone), so a held node is never left
         * kinematic. */
        if (g.tool >= 0) cancel_tool();
        begin_tool((int)params[P_TOOL].value, clamp_x(p->press_x), clamp_y(p->press_y));
    }
    if (g.tool >= 0 && (p->down || p->released)) drag_tool(x, y);
    /* Only a pointer that is up now ends the tool: a release followed by a
     * new press leaves the new press running. */
    if (p->released && !p->down && g.tool >= 0) end_tool(x, y);
    demo_kit_pointer_consume(p);
}

/* ---- Stepping ------------------------------------------------------------------------ */

static void step_once(void *ctx)
{
    (void)ctx;
    cloth.gravity = params[P_GRAVITY].value;
    cloth.wind = params[P_WIND].value;
    cloth_step(&cloth, (float)STEP);
}

static void apply_strength(void)
{
    const float f = params[P_STRENGTH].value;
    for (int k = 0; k < cloth.linkCount; k++)
        if (cloth.link[k].kind == CLOTH_THREAD) cloth.link[k].breakForce = f;
}

/* ---- The nine functions -------------------------------------------------------------- */

int demo_abi(void) { return DEMO_ABI; }

const char *demo_info(void) { return INFO; }

int demo_init(uint32_t seed, int scene)
{
    if (scene < 0 || scene >= SCENE_COUNT) return 0;
    g.seed = seed;
    g.scene = scene;
    /* The one parameter a scene sets on purpose: the flag needs wind, the
     * others start in still air. */
    params[P_WIND].value = scene == SCENE_FLAG ? FLAG_WIND : 0.0f;
    demo_kit_stepper_reset(&g.stepper, STEP);
    for (int i = 0; i < DEMO_KIT_MAX_POINTERS; i++) demo_kit_pointer_consume(&g.ptr[i]);
    load_scene(scene);
    g.inited = 1;
    g.dirty = 1;
    return 1;
}

float demo_advance(float seconds, float budget_ms)
{
    if (!g.inited) return 0.0f;
    apply_tools();
    float done = demo_kit_advance(&g.stepper, seconds, budget_ms, step_once, NULL);
    if (seconds > 0.0f) g.dirty = 1;
    return done;
}

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id < 0 || id >= DEMO_KIT_MAX_POINTERS) return;
    demo_kit_pointer(&g.ptr[id], x, y, buttons);
    g.dirty = 1;
}

void demo_set_param(int id, float value)
{
    if (!demo_kit_param_set(params, P_COUNT, id, value)) return;
    g.dirty = 1;
    if (id == P_STRENGTH) apply_strength();
    if (id == P_TOOL) cancel_tool();
}

float demo_get_param(int id) { return demo_kit_param_get(params, P_COUNT, id); }

void demo_action(int id)
{
    if (!g.inited) return;
    if (id == A_RESET) {
        load_scene(g.scene); /* parameters stay as the user left them */
    } else if (id == A_DROP) {
        drop_circles(DROP_COUNT);
    } else {
        return;
    }
    g.dirty = 1;
}

/* ---- Frame ------------------------------------------------------------------------------ */

static float lerp(float a, float b, float t) { return a + (b - a) * t; }

const DemoFrame *demo_frame(void)
{
    const float t = demo_kit_alpha(&g.stepper);
    const Cloth *c = &cloth;
    static float bx[CLOTH_MAX_NODES], by[CLOTH_MAX_NODES]; /* blended node positions */
    for (int i = 0; i < c->nodeCount; i++) {
        bx[i] = lerp(c->lastX[i], c->x[i], t);
        by[i] = lerp(c->lastY[i], c->y[i], t);
    }

    /* fixtures */
    for (int k = 0; k < g.fixtureCount; k++) {
        float *o = &fixtureBuf[k * DEMO_LINE_FLOATS];
        o[0] = g.fixture[k][0];
        o[1] = g.fixture[k][1];
        o[2] = g.fixture[k][2];
        o[3] = g.fixture[k][3];
        o[4] = FIXTURE_WIDTH;
        o[5] = FIXTURE_VALUE;
        o[6] = (float)DEMO_STYLE_STATIC;
    }

    /* fill: only triangles whose three links are all whole */
    int tris = 0;
    for (int k = 0; k < c->triCount; k++) {
        if (!cloth_tri_alive(c, k)) continue;
        float *o = &fillBuf[tris++ * DEMO_TRI_FLOATS];
        for (int v = 0; v < 3; v++) {
            int n = c->tri[k].node[v];
            o[v * 4 + 0] = bx[n];
            o[v * 4 + 1] = by[n];
            o[v * 4 + 2] = FILL_VALUE;
            o[v * 4 + 3] = (float)DEMO_STYLE_NORMAL;
        }
    }

    /* threads, coloured by how close each is to breaking */
    int threads = 0;
    for (int k = 0; k < c->linkCount; k++) {
        const ClothLink *l = &c->link[k];
        if (!l->alive || l->kind != CLOTH_THREAD) continue;
        float stress = l->breakForce > 0.0f ? l->force / l->breakForce : 0.0f;
        stress = stress < 0.0f ? 0.0f : stress > 1.0f ? 1.0f : stress;
        float *o = &threadBuf[threads++ * DEMO_LINE_FLOATS];
        o[0] = bx[l->a];
        o[1] = by[l->a];
        o[2] = bx[l->b];
        o[3] = by[l->b];
        o[4] = THREAD_WIDTH;
        o[5] = stress;
        o[6] = (float)DEMO_STYLE_NORMAL;
    }

    /* nodes */
    for (int i = 0; i < c->nodeCount; i++) {
        float *o = &nodeBuf[i * DEMO_POINT_FLOATS];
        int style = i == c->grab ? DEMO_STYLE_SELECTED : c->pinned[i] ? DEMO_STYLE_STATIC : DEMO_STYLE_NORMAL;
        o[0] = bx[i];
        o[1] = by[i];
        o[2] = c->pinned[i] ? PIN_DRAW : NODE_DRAW;
        o[3] = 0.0f;
        o[4] = NODE_VALUE;
        o[5] = (float)style;
    }

    /* discs */
    int discs = 0;
    for (int k = 0; k < CLOTH_MAX_DISCS; k++) {
        const ClothDisc *d = &c->disc[k];
        if (!d->alive) continue;
        float *o = &discBuf[discs++ * DEMO_POINT_FLOATS];
        o[0] = lerp(d->lastX, d->x, t);
        o[1] = lerp(d->lastY, d->y, t);
        o[2] = d->r;
        o[3] = 0.0f;
        o[4] = d->tint;
        o[5] = (float)DEMO_STYLE_NORMAL;
    }

    /* tool overlays */
    int ghosts = 0, guides = 0;
    const DemoPointerState *p = &g.ptr[0];
    if (g.tool == TOOL_THROW) {
        ghostBuf[0] = g.pressX;
        ghostBuf[1] = g.pressY;
        ghostBuf[2] = THROW_RADIUS;
        ghostBuf[3] = 0.0f;
        ghostBuf[4] = GHOST_VALUE;
        ghostBuf[5] = (float)DEMO_STYLE_GHOST;
        ghosts = 1;
        guideBuf[0] = g.pressX;
        guideBuf[1] = g.pressY;
        guideBuf[2] = clamp_x(p->x);
        guideBuf[3] = clamp_y(p->y);
        guideBuf[4] = 0.04f;
        guideBuf[5] = 0.8f;
        guideBuf[6] = (float)DEMO_STYLE_DASHED;
        guides = 1;
    } else if (g.tool == TOOL_CUT && g.hasTrail) {
        guideBuf[0] = g.trail[0];
        guideBuf[1] = g.trail[1];
        guideBuf[2] = g.trail[2];
        guideBuf[3] = g.trail[3];
        guideBuf[4] = 0.05f;
        guideBuf[5] = 1.0f;
        guideBuf[6] = (float)DEMO_STYLE_GHOST;
        guides = 1;
    }

    DemoLayer *L = frame.layers;
    demo_kit_layer(&L[L_FIXTURES], DEMO_LINES, g.fixtureCount, fixtureBuf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_FILL], DEMO_TRIANGLES, tris, fillBuf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_THREADS], DEMO_LINES, threads, threadBuf, DEMO_PAL_STRESS, 0);
    demo_kit_layer(&L[L_NODES], DEMO_POINTS, c->nodeCount, nodeBuf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_DISCS], DEMO_POINTS, discs, discBuf, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&L[L_GHOST], DEMO_POINTS, ghosts, ghostBuf, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&L[L_GUIDE], DEMO_LINES, guides, guideBuf, DEMO_PAL_MONO, 0);
    frame.layer_count = L_COUNT;

    frame.metric_count = M_COUNT;
    frame.chart_count = 0;
    frame.metrics[M_THREADS] = (float)c->threadsAlive;
    frame.metrics[M_TORN] = (float)c->threadsBroken;
    frame.metrics[M_PEAK] = 100.0f * c->peakRatio;
    frame.metrics[M_PHYSICS] = g.stepper.last_ms;

    frame.sim_time = (float)g.stepper.sim_time;
    frame.view[0] = 0.0f;
    frame.view[1] = 0.0f;
    frame.view[2] = WORLD_W;
    frame.view[3] = WORLD_H;
    frame.changed = g.dirty;
    g.dirty = 0;
    return &frame;
}
