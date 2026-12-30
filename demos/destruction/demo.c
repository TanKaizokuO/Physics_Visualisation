/* demo.c: the destruction demo (SPEC 10.5, small version) behind shared/demo.h.
 *
 * Walls, towers and a bridge of bonded circles (bonds.c) on the circle engine,
 * with a large wrecking ball on a rope. Only the engine's public API is used.
 *
 * World units are metres; the view is 16 x 9 m with y up. One engine step of
 * PE_DT = 1/60 s per fixed step, so positions are blended between the last two
 * steps for drawing (TIME-4).
 *
 * Layers, in drawing order:
 *   0 circles  DEMO_POINTS, flag RING, palette MATERIAL: bonded circles,
 *              loose ones (no bonds left) and thrown ones in three colours;
 *              sleeping ones STATIC, the dragged one SELECTED
 *   1 bonds    DEMO_LINES, palette STRESS: value = load / breaking force
 *   2 rope     DEMO_LINES, palette MONO
 *   3 ball     DEMO_POINTS, flag RING, palette MATERIAL
 *   4 ghost    DEMO_POINTS, palette MATERIAL, style GHOST: the circle being
 *              aimed with the Throw tool
 *   5 guide    DEMO_LINES, palette MONO, style DASHED: the throw's aim
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "bonds.h"
#include "demo.h"
#include "demo_kit.h"
#include "pe.h"

/* ---- Fixed choices -------------------------------------------------------------- */

#define WORLD_W 16.0f
#define WORLD_H 9.0f

#define MAX_THROWN    16    /* thrown circles; the oldest goes when there are more */
#define THROW_RADIUS  0.2f
#define THROW_GAIN    3.0f  /* 1/s: launch speed per metre dragged             */
#define THROW_MAX     25.0f /* m/s                                             */
#define EXPLODE_RADIUS 2.5f
#define EXPLODE_SPEED  12.0f
#define HAND_REACH    0.3f  /* m: the Hand grabs the nearest circle this close */

#define BOND_WIDTH 0.035f
#define ROPE_WIDTH 0.04f
#define VALUE_BONDED (3.0f / 15.0f) /* MATERIAL palette entries                */
#define VALUE_LOOSE  (2.0f / 15.0f)
#define VALUE_THROWN (6.0f / 15.0f)
#define VALUE_BALL   (12.0f / 15.0f)
#define VALUE_ROPE   0.7f

enum { SCENE_WALL, SCENE_TOWERS, SCENE_BRIDGE, SCENE_COUNT };
enum { P_TOOL, P_STRENGTH, P_BALL, P_GRAVITY, P_COUNT };
enum { TOOL_BALL, TOOL_THROW, TOOL_HAND };
enum { A_RESET, A_EXPLODE };
enum { L_CIRCLES, L_BONDS, L_ROPE, L_BALL, L_GHOST, L_GUIDE, L_COUNT };
enum { M_CIRCLES, M_BONDS, M_BROKEN, M_PHYSICS, M_COUNT };

static const char INFO[] =
    "{\"abi\":2,\"id\":\"destruction\",\"name\":\"Destruction\","
    "\"summary\":\"Walls, towers and a bridge of bonded circles to knock down with a wrecking ball.\","
    "\"hint\":\"Drag to pull the wrecking ball back, then let it go\","
    "\"about\":\"Structures of circles packed in a triangular pattern, every touching pair joined by "
    "a breakable bond, on the same circle engine as the Circles demo. A bond is a stiff, critically "
    "damped spring link; touching circles also push on each other through ordinary contacts, so "
    "bonds mostly carry tension, like mortar. After each 1/60 s step a bond's force is read from "
    "the solver (its largest impulse in one substep divided by the substep length) and the bond "
    "breaks if that passes its strength. Tests: a bonded tower stands for 60 s without losing a "
    "bond, a hanging strip breaks at the load its bonds predict, and momentum survives a collision. "
    "Limits: circles only, so pieces are bumpy, and a bond's strength does not depend on its "
    "direction.\","
    "\"world\":{\"x0\":0,\"y0\":0,\"x1\":16,\"y1\":9},"
    "\"scenes\":[{\"id\":0,\"name\":\"Wall\"},{\"id\":1,\"name\":\"Towers\"},"
    "{\"id\":2,\"name\":\"Bridge\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Wrecking ball\",\"Throw\","
    "\"Hand\"],\"default\":0},"
    "{\"id\":1,\"name\":\"Bond strength\",\"kind\":\"range\",\"unit\":\"N\",\"min\":2,\"max\":400,"
    "\"step\":1,\"default\":50,\"restart\":false},"
    "{\"id\":2,\"name\":\"Ball radius\",\"kind\":\"range\",\"unit\":\"m\",\"min\":0.3,\"max\":1.5,"
    "\"step\":0.05,\"default\":0.6,\"restart\":true},"
    "{\"id\":3,\"name\":\"Gravity\",\"kind\":\"range\",\"unit\":\"m/s\\u00b2\",\"min\":0,"
    "\"max\":20,\"step\":0.01,\"default\":9.81,\"restart\":false}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Wrecking ball\",\"hint\":\"Drag anywhere to pull the ball; "
    "let go to swing it\"},"
    "{\"id\":1,\"name\":\"Throw\",\"hint\":\"Drag to aim, let go to throw a circle\"},"
    "{\"id\":2,\"name\":\"Hand\",\"hint\":\"Drag any circle\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Reset\"},{\"id\":1,\"name\":\"Explode\"}],"
    "\"metrics\":[{\"name\":\"Circles\",\"unit\":\"\"},{\"name\":\"Bonds\",\"unit\":\"\"},"
    "{\"name\":\"Broken\",\"unit\":\"\"},{\"name\":\"Physics\",\"unit\":\"ms\"}]}";

/* min, max, value, default, restart, integer. Static values, so set and get
 * work before demo_init. */
static DemoParam params[P_COUNT] = {
    [P_TOOL]     = {0.0f, 2.0f, 0.0f, 0.0f, 0, 1},
    [P_STRENGTH] = {2.0f, 400.0f, 50.0f, 50.0f, 0, 0},
    [P_BALL]     = {0.3f, 1.5f, 0.6f, 0.6f, 1, 0},
    [P_GRAVITY]  = {0.0f, 20.0f, 9.81f, 9.81f, 0, 0},
};

/* ---- State ---------------------------------------------------------------------- */

static PeWorld world; /* about 16 MB: the reason for destruction_MEMORY_MB */
static DxBonds bonds;

static struct {
    int         inited;
    int         scene;
    uint32_t    seed;
    DemoStepper stepper;
    DemoPointerState ptr[DEMO_KIT_MAX_POINTERS];
    int   matBrick, matBall, matThrown;
    PeId  ball, rope;
    float anchorX, anchorY;
    PeId  thrown[MAX_THROWN];
    int   thrownNext;
    int   tool;               /* tool in use since the press, or -1             */
    float pressX, pressY;
    float ballRadius;         /* the radius this scene was built with           */
    int   dirty;
} g = {.tool = -1};

/* Previous step's positions and angles, by body slot, for blending. */
static float prevX[PE_MAX_BODIES], prevY[PE_MAX_BODIES], prevA[PE_MAX_BODIES];
static PeId  pieces[DX_MAX_PIECES];
static uint8_t bondsOf[PE_MAX_BODIES];

#define CIRCLE_ITEMS (DX_MAX_PIECES + MAX_THROWN + 8)
static float circleBuf[CIRCLE_ITEMS * DEMO_POINT_FLOATS];
static float bondBuf[DX_MAX_BONDS * DEMO_LINE_FLOATS];
static float ropeBuf[DEMO_LINE_FLOATS];
static float ballBuf[DEMO_POINT_FLOATS];
static float ghostBuf[DEMO_POINT_FLOATS];
static float guideBuf[DEMO_LINE_FLOATS];
static DemoFrame frame;

PeWorld *destruction_world(void) { return &world; }
DxBonds *destruction_bonds(void) { return &bonds; }

static int slot_of(PeId id) { return (int)(id & 0xFFFFu); }

static void remember(PeId id)
{
    const PeBody *b = pe_get(&world, id);
    if (!b) return;
    int s = slot_of(id);
    prevX[s] = b->x;
    prevY[s] = b->y;
    prevA[s] = world.angle[s];
}

/* ---- Scenes --------------------------------------------------------------------- */

/* Builds one block of bonded circles from cell (0,0) at (x0, y0). */
static void build(float x0, float y0, int cols, int rows, DxCellFn cell)
{
    int n = dx_lattice(&world, x0, y0, cols, rows, DX_RADIUS, g.matBrick, cell, NULL, pieces, DX_MAX_PIECES);
    dx_bond_all(&world, &bonds, pieces, n, params[P_STRENGTH].value);
}

/* Bridge: two piers five circles wide under a deck six rows deep. u is the
 * cell's position along the row in diameters, so odd rows line up too. */
#define BRIDGE_DECK 18
static int bridge_cell(int i, int j, void *ctx)
{
    (void)ctx;
    const float u = (float)i + 0.5f * (float)(j & 1);
    const int pier = (u >= 4.0f && u <= 8.0f) || (u >= 31.0f && u <= 35.0f);
    return j >= BRIDGE_DECK || pier ? g.matBrick : -1;
}

/* The ball on a rope from (ax, ay), let go at `angle` radians from straight
 * down (positive: to the left), at rest. */
static void add_ball(float ax, float ay, float length, float angle)
{
    const float r = g.ballRadius;
    PeBodyDef d = pe_body_def(ax - length * sinf(angle), ay - length * cosf(angle), r);
    d.material = (uint8_t)g.matBall;
    g.ball = pe_spawn(&world, &d);
    PeLinkDef rope = {.a = 0, .b = g.ball, .anchorX = ax, .anchorY = ay, .length = length,
                      .kind = PE_LINK_ROPE, .breakForce = 0.0f};
    g.rope = g.ball ? pe_add_link(&world, &rope) : 0;
    g.anchorX = ax;
    g.anchorY = ay;
}

static void load_scene(int scene)
{
    pe_init(&world, WORLD_W, WORLD_H);
    world.substeps = DX_SUBSTEPS;
    world.gravityY = world.lastGravityY = -params[P_GRAVITY].value;
    g.matBrick = pe_add_material(&world, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = 1.0f});
    g.matBall = pe_add_material(&world, (PeMaterial){.friction = 0.4f, .restitution = 0.1f, .density = 5.0f});
    g.matThrown = pe_add_material(&world, (PeMaterial){.friction = 0.5f, .restitution = 0.2f, .density = 3.0f});
    dx_bonds_reset(&bonds);
    memset(g.thrown, 0, sizeof g.thrown);
    g.thrownNext = 0;
    g.tool = -1;
    g.ball = g.rope = 0;
    g.ballRadius = params[P_BALL].value; /* "restart": read only here */
    const float r = g.ballRadius, y0 = DX_RADIUS;

    switch (scene) {
    case SCENE_WALL: {
        /* A wall 14 circles wide and 28 rows high, a lower one behind it, and
         * the ball already swinging at the first. */
        const float wallX = 6.4f;
        build(wallX, y0, 14, 28, NULL);
        build(11.6f, y0, 8, 20, NULL);
        const float ax = wallX - DX_RADIUS - 0.15f - r, ay = 8.7f, length = 5.7f;
        /* As far back as 60 degrees, but the ball must start inside the world. */
        float s = (ax - r - 0.1f) / length;
        s = s > 0.866f ? 0.866f : s < 0.0f ? 0.0f : s;
        add_ball(ax, ay, length, asinf(s));
        break;
    }
    case SCENE_TOWERS:
        /* Three slender towers, the tallest 40 rows (6.9 m); the ball hangs
         * still beside them. */
        build(6.8f, y0, 5, 34, NULL);
        build(9.0f, y0, 7, 26, NULL);
        build(12.0f, y0, 5, 40, NULL);
        add_ball(4.2f, 8.8f, 5.0f, 0.0f);
        break;
    default: /* SCENE_BRIDGE */
        build(4.1f, y0, 40, BRIDGE_DECK + 6, bridge_cell);
        add_ball(8.0f, 8.9f, 2.0f, 0.0f);
        break;
    }

    for (int s = 0; s < world.slotCount; s++) {
        PeId id = pe_id_at(&world, s);
        if (id) remember(id);
    }
}

/* ---- Tools (IF-1, IF-2) ------------------------------------------------------------- */

static void cancel_tool(void)
{
    if (g.tool == TOOL_BALL || g.tool == TOOL_HAND) pe_drag_end(&world);
    g.tool = -1;
}

/* The circle under (x, y), or the nearest within HAND_REACH. */
static PeId hand_pick(float x, float y)
{
    PeId id = pe_pick(&world, x, y);
    if (id) return id;
    PeId found[16];
    int n = pe_query_circle(&world, x, y, HAND_REACH, found, 16);
    float best = INFINITY;
    for (int k = 0; k < n; k++) {
        const PeBody *b = pe_get(&world, found[k]);
        float d = hypotf(b->x - x, b->y - y) - b->radius;
        if (d < best) {
            best = d;
            id = found[k];
        }
    }
    return id;
}

static void begin_tool(int tool, float x, float y)
{
    g.tool = -1;
    if (tool == TOOL_BALL) {
        if (!pe_get(&world, g.ball) || !pe_drag_begin(&world, g.ball, x, y)) return;
    } else if (tool == TOOL_HAND) {
        PeId id = hand_pick(x, y);
        if (!id || !pe_drag_begin(&world, id, x, y)) return;
    } else {
        g.pressX = x;
        g.pressY = y;
    }
    g.tool = tool;
}

static void throw_circle(float x, float y)
{
    float vx = (x - g.pressX) * THROW_GAIN, vy = (y - g.pressY) * THROW_GAIN;
    float v = sqrtf(vx * vx + vy * vy);
    if (v > THROW_MAX) {
        vx *= THROW_MAX / v;
        vy *= THROW_MAX / v;
    }
    const float r = THROW_RADIUS;
    PeId old = g.thrown[g.thrownNext];
    if (old) pe_destroy(&world, old); /* stale handles are ignored */
    PeBodyDef d = pe_body_def(fminf(fmaxf(g.pressX, r), WORLD_W - r), fminf(fmaxf(g.pressY, r), WORLD_H - r), r);
    d.vx = vx;
    d.vy = vy;
    d.material = (uint8_t)g.matThrown;
    PeId id = pe_spawn(&world, &d);
    g.thrown[g.thrownNext] = id;
    g.thrownNext = (g.thrownNext + 1) % MAX_THROWN;
    if (id) remember(id);
}

/* Pointer positions may lie anywhere; tools see them clamped to a margin
 * around the world, so no later product can overflow. */
static float clamp_x(float x) { return fminf(fmaxf(x, -1.0f), WORLD_W + 1.0f); }
static float clamp_y(float y) { return fminf(fmaxf(y, -1.0f), WORLD_H + 1.0f); }

static void end_tool(float x, float y)
{
    if (g.tool == TOOL_THROW) throw_circle(x, y);
    else if (g.tool >= 0) pe_drag_end(&world); /* the body keeps its velocity: a fling */
    g.tool = -1;
}

static void apply_tools(void)
{
    DemoPointerState *p = &g.ptr[0];
    const float x = clamp_x(p->x), y = clamp_y(p->y);
    if (p->pressed) {
        /* A release and a new press between two calls: finish the old stroke first,
         * or a missed press would leave the old body held by the engine's drag. */
        if (g.tool >= 0) end_tool(x, y);
        begin_tool((int)params[P_TOOL].value, clamp_x(p->press_x), clamp_y(p->press_y));
    }
    if ((g.tool == TOOL_BALL || g.tool == TOOL_HAND) && (p->down || p->released)) pe_drag_move(&world, x, y);
    /* Only a pointer that is up now ends the tool; a release before a new press was handled above. */
    if (p->released && !p->down && g.tool >= 0) end_tool(x, y);
    /* The engine ends a drag by itself when the body is destroyed. */
    if ((g.tool == TOOL_BALL || g.tool == TOOL_HAND) && !world.drag.active) g.tool = -1;
    demo_kit_pointer_consume(p);
}

/* ---- Stepping ------------------------------------------------------------------------ */

static void step_once(void *ctx)
{
    (void)ctx;
    world.gravityY = -params[P_GRAVITY].value;
    for (int s = 0; s < world.slotCount; s++) {
        prevX[s] = world.body[s].x;
        prevY[s] = world.body[s].y;
        prevA[s] = world.angle[s];
    }
    pe_step(&world);
    dx_measure(&world, &bonds);
    dx_break(&world, &bonds);
}

static void explode(void)
{
    /* At the middle of what is still bonded, or of everything if nothing is. */
    double sx = 0.0, sy = 0.0;
    int n = 0;
    for (int k = 0; k < bonds.count; k++) {
        if (!bonds.live[k]) continue;
        const PeBody *b = pe_get(&world, bonds.a[k]);
        if (!b) continue;
        sx += b->x;
        sy += b->y;
        n++;
    }
    float x = n ? (float)(sx / n) : 0.5f * WORLD_W, y = n ? (float)(sy / n) : 0.25f * WORLD_H;
    pe_explode(&world, x, y, EXPLODE_RADIUS, EXPLODE_SPEED);
}

/* ---- The nine functions -------------------------------------------------------------- */

int demo_abi(void) { return DEMO_ABI; }

const char *demo_info(void) { return INFO; }

int demo_init(uint32_t seed, int scene)
{
    if (scene < 0 || scene >= SCENE_COUNT) return 0;
    g.seed = seed; /* no scene uses randomness yet; kept for the interface */
    g.scene = scene;
    demo_kit_stepper_reset(&g.stepper, PE_DT);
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
    if (!g.inited) return; /* stored; demo_init reads it */
    if (id == P_STRENGTH) {
        dx_set_strength(&bonds, params[P_STRENGTH].value);
        pe_wake_all(&world); /* sleeping structures must feel a weaker bond now */
    } else if (id == P_TOOL) {
        cancel_tool();
    }
}

float demo_get_param(int id) { return demo_kit_param_get(params, P_COUNT, id); }

void demo_action(int id)
{
    if (!g.inited) return;
    if (id == A_RESET) load_scene(g.scene);
    else if (id == A_EXPLODE) explode();
    else return;
    g.dirty = 1;
}

/* ---- Frame ------------------------------------------------------------------------------ */

static float lerp(float a, float b, float t) { return a + (b - a) * t; }

const DemoFrame *demo_frame(void)
{
    const float t = demo_kit_alpha(&g.stepper);
    const int dragged = world.drag.active ? world.drag.slot : -1;

    /* bonds, and how many each circle still has */
    memset(bondsOf, 0, (size_t)world.slotCount);
    int nb = 0;
    for (int k = 0; k < bonds.count; k++) {
        if (!bonds.live[k]) continue;
        const PeBody *A = pe_get(&world, bonds.a[k]), *B = pe_get(&world, bonds.b[k]);
        if (!A || !B) continue;
        const int sa = slot_of(bonds.a[k]), sb = slot_of(bonds.b[k]);
        bondsOf[sa]++;
        bondsOf[sb]++;
        float stress = bonds.breakForce[k] > 0.0f ? bonds.load[k] / bonds.breakForce[k] : 0.0f;
        stress = stress < 0.0f ? 0.0f : stress > 1.0f ? 1.0f : stress;
        float *o = &bondBuf[nb++ * DEMO_LINE_FLOATS];
        o[0] = lerp(prevX[sa], A->x, t);
        o[1] = lerp(prevY[sa], A->y, t);
        o[2] = lerp(prevX[sb], B->x, t);
        o[3] = lerp(prevY[sb], B->y, t);
        o[4] = BOND_WIDTH;
        o[5] = stress;
        o[6] = (float)DEMO_STYLE_NORMAL;
    }

    /* circles: every live body but the ball */
    int nc = 0;
    const int ballSlot = pe_get(&world, g.ball) ? slot_of(g.ball) : -1;
    for (int s = 0; s < world.slotCount && nc < CIRCLE_ITEMS; s++) {
        PeId id = pe_id_at(&world, s);
        if (!id || s == ballSlot) continue;
        const PeBody *b = &world.body[s];
        float value = world.material[s] == g.matThrown ? VALUE_THROWN : bondsOf[s] ? VALUE_BONDED : VALUE_LOOSE;
        int style = s == dragged ? DEMO_STYLE_SELECTED : pe_is_asleep(&world, id) ? DEMO_STYLE_STATIC
                                                                                  : DEMO_STYLE_NORMAL;
        float *o = &circleBuf[nc++ * DEMO_POINT_FLOATS];
        o[0] = lerp(prevX[s], b->x, t);
        o[1] = lerp(prevY[s], b->y, t);
        o[2] = b->radius;
        o[3] = lerp(prevA[s], world.angle[s], t);
        o[4] = value;
        o[5] = (float)style;
    }

    /* the ball and its rope */
    int nball = 0, nrope = 0;
    if (ballSlot >= 0) {
        const PeBody *b = &world.body[ballSlot];
        const float x = lerp(prevX[ballSlot], b->x, t), y = lerp(prevY[ballSlot], b->y, t);
        ballBuf[0] = x;
        ballBuf[1] = y;
        ballBuf[2] = b->radius;
        ballBuf[3] = lerp(prevA[ballSlot], world.angle[ballSlot], t);
        ballBuf[4] = VALUE_BALL;
        ballBuf[5] = (float)(ballSlot == dragged ? DEMO_STYLE_SELECTED : DEMO_STYLE_NORMAL);
        nball = 1;
        if (pe_get_link(&world, g.rope)) {
            ropeBuf[0] = g.anchorX;
            ropeBuf[1] = g.anchorY;
            ropeBuf[2] = x;
            ropeBuf[3] = y;
            ropeBuf[4] = ROPE_WIDTH;
            ropeBuf[5] = VALUE_ROPE;
            ropeBuf[6] = (float)DEMO_STYLE_NORMAL;
            nrope = 1;
        }
    }

    /* the throw being aimed */
    int nghost = 0;
    if (g.tool == TOOL_THROW) {
        ghostBuf[0] = g.pressX;
        ghostBuf[1] = g.pressY;
        ghostBuf[2] = THROW_RADIUS;
        ghostBuf[3] = 0.0f;
        ghostBuf[4] = VALUE_THROWN;
        ghostBuf[5] = (float)DEMO_STYLE_GHOST;
        guideBuf[0] = g.pressX;
        guideBuf[1] = g.pressY;
        guideBuf[2] = clamp_x(g.ptr[0].x);
        guideBuf[3] = clamp_y(g.ptr[0].y);
        guideBuf[4] = 0.04f;
        guideBuf[5] = 0.8f;
        guideBuf[6] = (float)DEMO_STYLE_DASHED;
        nghost = 1;
    }

    DemoLayer *L = frame.layers;
    demo_kit_layer(&L[L_CIRCLES], DEMO_POINTS, nc, circleBuf, DEMO_PAL_MATERIAL, DEMO_FLAG_RING);
    demo_kit_layer(&L[L_BONDS], DEMO_LINES, nb, bondBuf, DEMO_PAL_STRESS, 0);
    demo_kit_layer(&L[L_ROPE], DEMO_LINES, nrope, ropeBuf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_BALL], DEMO_POINTS, nball, ballBuf, DEMO_PAL_MATERIAL, DEMO_FLAG_RING);
    demo_kit_layer(&L[L_GHOST], DEMO_POINTS, nghost, ghostBuf, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&L[L_GUIDE], DEMO_LINES, nghost, guideBuf, DEMO_PAL_MONO, 0);
    frame.layer_count = L_COUNT;

    frame.metric_count = M_COUNT;
    frame.chart_count = 0;
    frame.metrics[M_CIRCLES] = (float)world.bodyCount;
    frame.metrics[M_BONDS] = (float)bonds.alive;
    frame.metrics[M_BROKEN] = (float)bonds.broken;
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
