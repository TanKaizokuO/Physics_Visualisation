/* demo.c: the destruction demo (SPEC 10.5, small version) behind shared/demo.h.
 *
 * Walls, towers and a bridge of bonded circles (bonds.c) on the circle engine,
 * with a large wrecking ball on a rope. Only the engine's public API is used.
 *
 * World units are metres; the view is 16 x 9 m with y up. One engine step of
 * PE_DT = 1/60 s per fixed step, so positions are blended between the last two
 * steps for drawing (TIME-4).
 *
 * Layers, in drawing order. All seven are in every frame, empty when unused,
 * so renderers can keep one buffer per layer:
 *   0 circles  DEMO_POINTS, flag RING, palette MATERIAL: bonded circles,
 *              loose ones (no bonds left) and thrown ones in three colours,
 *              the Strip test's heavy grip in a fourth; sleeping ones STATIC,
 *              the dragged one SELECTED
 *   1 bonds    DEMO_LINES, palette STRESS: value = load / breaking force;
 *              with "Show contact forces" on, palette DIVERGE instead:
 *              0.5 + 0.5 * load / scale for a bond in tension (orange),
 *              0.5 - 0.5 * load / scale for one being squeezed (blue), where
 *              scale is its breaking force (the Bond strength; for the strip's
 *              unbreakable bonds, the Bond strength value too)
 *   2 rope     DEMO_LINES, palette MONO
 *   3 ball     DEMO_POINTS, flag RING, palette MATERIAL
 *   4 ghost    DEMO_POINTS, palette MATERIAL, style GHOST: the circle being
 *              aimed with the Throw tool
 *   5 guide    DEMO_LINES, palette MONO, style DASHED: the throw's aim
 *   6 contacts DEMO_LINES, palette DIVERGE: with "Show contact forces" on,
 *              one line per pushing contact, centre to centre (or centre to
 *              the touching point for a wall), value 0.5 - 0.5 * force / scale
 *              (compression is blue), force = normal impulse of the last
 *              substep / h; empty when off. The scale is the Bond strength,
 *              so bonds and contacts share one colour scale.
 *
 * Charts (indexes into the "charts" list of INFO), recorded once per fixed
 * step in step_once, never per frame:
 *   Wall, Towers, Bridge: 0 the most loaded bond in % of its strength over the
 *       last 20 s, measured before breaking, against the 100% line; 1 the bonds
 *       still whole.
 *   Strip test: 2 the vertical force the bonds under the top row carry
 *       (sum of load * cos angle) against the weight hung below them, and the
 *       predicted breaking load sum(F_break * cos angle) as a line.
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
#define VALUE_GRIP   0.0f           /* steel: the Strip test's heavy grip          */
#define VALUE_ROPE   0.7f

#define CONTACT_WIDTH 0.025f /* narrower than a bond, so a squeezed bond shows round it */
/* Contact lines drawn at most. A scene holds at most DX_MAX_PIECES + MAX_THROWN
 * + 1 bodies (about 2,070); equal circles in a plane touch at most six others,
 * so about three contacts each, plus the walls and the ball's ring: well under
 * this. Any beyond it are left out of the overlay. */
#define MAX_CONTACT_LINES 8192

/* Strip test scene: the strip of test.c's headline check, centred in the world. */
#define STRIP_X0 7.5f
#define STRIP_Y0 4.0f
#define STRIP_RAMP_S 12.0 /* s: gravity reaches the predicted breaking value after this */

/* Chart traces: points recorded per fixed step. */
#define WINDOW_S   20.0f /* s shown by the time charts                          */
#define TIME_CAP   1200  /* 20 s at one point per 1/60 s step                    */
#define STRIP_CAP  1024  /* the strip's whole run (about 720 steps), thinned if longer */

enum { SCENE_WALL, SCENE_TOWERS, SCENE_BRIDGE, SCENE_STRIP, SCENE_COUNT };
enum { P_TOOL, P_STRENGTH, P_BALL, P_GRAVITY, P_FORCES, P_COUNT };
enum { TOOL_BALL, TOOL_THROW, TOOL_HAND };
enum { A_RESET, A_EXPLODE };
enum { L_CIRCLES, L_BONDS, L_ROPE, L_BALL, L_GHOST, L_GUIDE, L_CONTACTS, L_COUNT };
enum { M_CIRCLES, M_BONDS, M_BROKEN, M_PHYSICS, M_PEAK, M_HUNG, M_PREDICT, M_IMPACTS, M_COUNT };
enum { C_PEAK, C_INTACT, C_STRIP };

/* The equations name h = 1/480 s. */
_Static_assert(DX_SUBSTEPS == 8, "the equation text in INFO gives h = (1/60 s) / 8 = 1/480 s");

/* Autoplay in the Wall scene, with the Wrecking ball tool. The scene starts
 * with the ball let go 58 degrees back; the pointer catches it at once, pulls it
 * up and back to the left, holds it, and lets go, so the ball swings into the
 * wall (about 1.4 s later), then watches. In later loops the press grabs the
 * ball wherever it is, from anywhere, as the tool does. Each key: t (s), x, y
 * (m), buttons held from that key to the next. Written once here, for INFO
 * and for test.c. */
#define AUTOPLAY_LOOP_S 6.5
#define AUTOPLAY_KEYS(FIRST, NEXT)  \
    FIRST(0.0, 1.6, 6.6, 0)         \
    NEXT(0.3, 0.9, 5.4, 0)          \
    NEXT(0.35, 0.9, 5.4, 1)         \
    NEXT(1.1, 0.8, 5.9, 1)          \
    NEXT(1.7, 0.8, 5.9, 0)          \
    NEXT(3.2, 4.0, 6.4, 0)          \
    NEXT(6.5, 3.0, 7.0, 0)

#define DX_STR_(x) #x
#define DX_STR(x) DX_STR_(x)
#define KEY_JSON_FIRST(t, x, y, b) "{\"t\":" #t ",\"x\":" #x ",\"y\":" #y ",\"b\":" #b "}"
#define KEY_JSON_NEXT(t, x, y, b) "," KEY_JSON_FIRST(t, x, y, b)
#define KEY_FLOATS(t, x, y, b) (float)(t), (float)(x), (float)(y), (float)(b),

static const char INFO[] =
    "{\"abi\":2,\"id\":\"destruction\",\"name\":\"Destruction\","
    "\"summary\":\"Walls, towers and a bridge of bonded circles to knock down with a wrecking ball.\","
    "\"hint\":\"Drag to pull the wrecking ball back, then let it go\","
    "\"about\":\"Structures of circles packed in a triangular pattern, every touching pair joined by "
    "a breakable bond, on the same circle engine as the Circles demo. A bond is a stiff, critically "
    "damped spring link; touching circles also push on each other through ordinary contacts, so "
    "bonds mostly carry tension, like mortar. After each 1/60 s step a bond's force is read from "
    "the solver (its largest impulse in one substep divided by the substep length) and the bond "
    "breaks if that passes its strength. The Strip test scene hangs a weight from a strip of bonds and "
    "raises gravity until it tears, charting the force in the top bonds against the weight and the "
    "predicted breaking load. Tests: a bonded tower stands for 60 s without losing a "
    "bond, a hanging strip breaks at the load its bonds predict, and momentum survives a collision. "
    "Limits: circles only, so pieces are bumpy, and a bond's strength does not depend on its "
    "direction.\","
    "\"world\":{\"x0\":0,\"y0\":0,\"x1\":16,\"y1\":9},"
    "\"scenes\":[{\"id\":0,\"name\":\"Wall\"},{\"id\":1,\"name\":\"Towers\"},"
    "{\"id\":2,\"name\":\"Bridge\"},{\"id\":3,\"name\":\"Strip test\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Wrecking ball\",\"Throw\","
    "\"Hand\"],\"default\":0},"
    "{\"id\":1,\"name\":\"Bond strength\",\"kind\":\"range\",\"unit\":\"N\",\"min\":2,\"max\":400,"
    "\"step\":1,\"default\":50,\"restart\":false},"
    "{\"id\":2,\"name\":\"Ball radius\",\"kind\":\"range\",\"unit\":\"m\",\"min\":0.3,\"max\":1.5,"
    "\"step\":0.05,\"default\":0.6,\"restart\":true},"
    "{\"id\":3,\"name\":\"Gravity\",\"kind\":\"range\",\"unit\":\"m/s\\u00b2\",\"min\":0,"
    "\"max\":20,\"step\":0.01,\"default\":9.81,\"restart\":false},"
    "{\"id\":4,\"name\":\"Show contact forces\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Wrecking ball\",\"hint\":\"Drag anywhere to pull the ball; "
    "let go to swing it\"},"
    "{\"id\":1,\"name\":\"Throw\",\"hint\":\"Drag to aim, let go to throw a circle\"},"
    "{\"id\":2,\"name\":\"Hand\",\"hint\":\"Drag any circle\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Reset\"},{\"id\":1,\"name\":\"Explode\"}],"
    "\"metrics\":[{\"name\":\"Circles\",\"unit\":\"\"},{\"name\":\"Bonds\",\"unit\":\"\"},"
    "{\"name\":\"Broken\",\"unit\":\"\"},{\"name\":\"Physics\",\"unit\":\"ms\"},"
    "{\"name\":\"Highest bond load\",\"unit\":\"%\"},{\"name\":\"Weight hung\",\"unit\":\"N\"},"
    "{\"name\":\"Predicted break\",\"unit\":\"N\"},{\"name\":\"Impacts\",\"unit\":\"\"}],"
    "\"charts\":["
    "{\"title\":\"Highest bond load\",\"x\":\"Time (s)\",\"y\":\"% of strength\","
    "\"series\":[\"Most loaded bond\",\"Breaks at 100%\"]},"
    "{\"title\":\"Bonds intact\",\"x\":\"Time (s)\",\"y\":\"Bonds\",\"series\":[\"Intact\"]},"
    "{\"title\":\"Strip: bond force vs weight hung\",\"x\":\"Weight hung (N)\",\"y\":\"Force (N)\","
    "\"series\":[\"Top-row bonds, \\u03a3 F\\u00b7cos \\u03b8\",\"Predicted breaking load\"]}],"
    "\"equations\":["
    "{\"text\":\"F = J_peak \\u00f7 h   (h = 1/480 s); a bond breaks when F > F_break\",\"metrics\":[4]},"
    "{\"text\":\"W_break = \\u03a3 F_break \\u00b7 cos \\u03b8 = 10 \\u00b7 F_break \\u00b7 cos 30\\u00b0\","
    "\"metrics\":[5,6]}],"
    "\"autoplay\":{\"loop_s\":" DX_STR(AUTOPLAY_LOOP_S) ",\"keys\":["
    AUTOPLAY_KEYS(KEY_JSON_FIRST, KEY_JSON_NEXT) "]}}";

static const float AUTOPLAY[] = {AUTOPLAY_KEYS(KEY_FLOATS, KEY_FLOATS)};

/* min, max, value, default, restart, integer. Static values, so set and get
 * work before demo_init. */
static DemoParam params[P_COUNT] = {
    [P_TOOL]     = {0.0f, 2.0f, 0.0f, 0.0f, 0, 1},
    [P_STRENGTH] = {2.0f, 400.0f, 50.0f, 50.0f, 0, 0},
    [P_BALL]     = {0.3f, 1.5f, 0.6f, 0.6f, 1, 0},
    [P_GRAVITY]  = {0.0f, 20.0f, 9.81f, 9.81f, 0, 0},
    [P_FORCES]   = {0.0f, 1.0f, 0.0f, 0.0f, 0, 1},
};

/* ---- State ---------------------------------------------------------------------- */

static PeWorld world; /* about 16 MB: the reason for destruction_MEMORY_MB */
static DxBonds bonds;
static DxStrip strip; /* the Strip test scene's circles and top bonds */

static struct {
    int         inited;
    int         scene;
    uint32_t    seed;
    DemoStepper stepper;
    DemoPointerState ptr[DEMO_KIT_MAX_POINTERS];
    int   matBrick, matBall, matThrown, matGrip; /* matGrip: -1 outside the Strip test */
    PeId  ball, rope;
    float anchorX, anchorY;
    PeId  thrown[MAX_THROWN];
    int   thrownNext;
    int   tool;               /* tool in use since the press, or -1             */
    float pressX, pressY;
    float ballRadius;         /* the radius this scene was built with           */
    int   dirty;
    float peak;               /* last step's most loaded bond, % of its strength */
    /* Strip test */
    double stripG;            /* m/s^2: gravity now, raised by the ramp         */
    double hungMass;          /* kg below the top row still bonded to it        */
    int    stripApart;        /* the grip came off: gravity is held             */
    int    aliveSeen;         /* bonds.alive when hungMass was last found       */
    uint32_t impacts;         /* hard impacts since the scene was built         */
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
static float contactBuf[MAX_CONTACT_LINES * DEMO_LINE_FLOATS];
static DemoFrame frame;

/* Chart data, static (MEM-2), filled once per fixed step. */
static float peakXY[2 * TIME_CAP], intactXY[2 * TIME_CAP], stripXY[2 * STRIP_CAP];
static DemoKitTrace peakTrace = {peakXY, TIME_CAP, 0, DEMO_KIT_TRACE_SCROLL, 1, 0};
static DemoKitTrace intactTrace = {intactXY, TIME_CAP, 0, DEMO_KIT_TRACE_SCROLL, 1, 0};
static DemoKitTrace stripTrace = {stripXY, STRIP_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0};
static float peakRef[4], stripRef[4];

PeWorld *destruction_world(void) { return &world; }
DxBonds *destruction_bonds(void) { return &bonds; }

const float *destruction_autoplay(int *count, float *loop_s)
{
    if (count) *count = (int)(sizeof AUTOPLAY / sizeof AUTOPLAY[0] / 4);
    if (loop_s) *loop_s = (float)AUTOPLAY_LOOP_S;
    return AUTOPLAY;
}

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
    world.gravityY = world.lastGravityY = scene == SCENE_STRIP ? 0.0f : -params[P_GRAVITY].value;
    g.matBrick = pe_add_material(&world, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = 1.0f});
    g.matBall = pe_add_material(&world, (PeMaterial){.friction = 0.4f, .restitution = 0.1f, .density = 5.0f});
    g.matThrown = pe_add_material(&world, (PeMaterial){.friction = 0.5f, .restitution = 0.2f, .density = 3.0f});
    g.matGrip = -1;
    dx_bonds_reset(&bonds);
    memset(g.thrown, 0, sizeof g.thrown);
    g.thrownNext = 0;
    g.tool = -1;
    g.ball = g.rope = 0;
    g.ballRadius = params[P_BALL].value; /* "restart": read only here */
    g.peak = 0.0f;
    g.stripG = 0.0;
    g.hungMass = 0.0;
    g.stripApart = 0;
    g.aliveSeen = 0;
    g.impacts = 0;
    demo_kit_trace_reset(&peakTrace);
    demo_kit_trace_reset(&intactTrace);
    demo_kit_trace_reset(&stripTrace);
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
    case SCENE_STRIP: {
        /* test.c's headline strip, 6 x 14 with a grip of density 40, hung by
         * its top row in the middle of the world, the grip 3.9 m above the
         * floor; nothing touches it. Gravity starts at 0 and step_once raises
         * it (the Gravity slider does not act here). Sleeping is off, as in
         * the test. The ball hangs still, 3 m to the left of the strip, so
         * every tool has something to work on. */
        world.sleeping = false;
        g.matGrip = pe_add_material(
            &world, (PeMaterial){.friction = 0.6f, .restitution = 0.05f, .density = DX_STRIP_GRIP_DENSITY});
        dx_strip_build(&world, &bonds, &strip, STRIP_X0, STRIP_Y0, g.matBrick, g.matGrip,
                       params[P_STRENGTH].value);
        g.hungMass = strip.hung;
        g.aliveSeen = bonds.alive;
        add_ball(3.0f, 8.8f, 4.5f, 0.0f);
        break;
    }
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

/* Most loaded breakable bond, as a fraction of its strength. */
static float highest_load(void)
{
    float top = 0.0f;
    for (int k = 0; k < bonds.count; k++) {
        if (!bonds.live[k] || !(bonds.breakForce[k] > 0.0f)) continue;
        const float r = bonds.load[k] / bonds.breakForce[k];
        if (r > top) top = r;
    }
    return top;
}

/* Impacts (the last metric), for the page's optional click sound (web/js/sound.js plays the
 * rise of the count from one frame to the next): contacts that took load in a step while
 * closing at IMPACT_SPEED or faster, read after pe_step from the engine's own list of the
 * step's impacts (PeWorld.hit, at most PE_MAX_HITS a step). Only read, so the step is the
 * same with or without it. 1 m/s, the engine's own hitSpeed that fills the list: a wall of
 * bonded circles crumbles gently, and the Circles demo's 2 m/s would count under a third of
 * the Wall's impacts. */
#define IMPACT_SPEED 1.0f

static void count_impacts(void)
{
    for (int i = 0; i < world.hitCount; i++)
        if (world.hit[i].speed >= IMPACT_SPEED) g.impacts++;
}

static void step_once(void *ctx)
{
    (void)ctx;
    const int inStrip = g.scene == SCENE_STRIP;
    if (inStrip) {
        /* Raise gravity so it reaches the predicted breaking value after
         * STRIP_RAMP_S, at the rate the current bond strength gives; hold it
         * once the strip has come apart. */
        if (!g.stripApart && strip.hung > 0.0)
            g.stripG += dx_strip_reference(&bonds, &strip) / strip.hung / STRIP_RAMP_S * g.stepper.dt;
        world.gravityY = -(float)g.stripG;
    } else {
        world.gravityY = -params[P_GRAVITY].value;
    }
    for (int s = 0; s < world.slotCount; s++) {
        prevX[s] = world.body[s].x;
        prevY[s] = world.body[s].y;
        prevA[s] = world.angle[s];
    }
    pe_step(&world);
    count_impacts();
    dx_measure(&world, &bonds);

    /* Charts read the loads before any bond breaks, so the overshoot that
     * breaks a bond shows. x is simulated time at the end of this step. */
    g.peak = 100.0f * highest_load();
    const float t = (float)(g.stepper.sim_time + g.stepper.dt);
    if (inStrip) {
        if (!g.stripApart)
            demo_kit_trace_push(&stripTrace, (float)(g.stripG * g.hungMass),
                                (float)dx_strip_top_force(&world, &bonds, &strip));
    } else {
        demo_kit_trace_push(&peakTrace, t, g.peak);
    }

    dx_break(&world, &bonds);
    if (inStrip && bonds.alive != g.aliveSeen) {
        g.aliveSeen = bonds.alive;
        if (!dx_strip_attached(&bonds, &strip)) g.stripApart = 1;
        g.hungMass = dx_strip_mass(&world, &strip, 1);
    }
    if (!inStrip) demo_kit_trace_push(&intactTrace, t, (float)bonds.alive);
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
static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

/* Largest y (or x, with axis 0) of a trace's points, or `floor` if larger. */
static float trace_max(const DemoKitTrace *tr, int axis, float floor)
{
    float m = floor;
    for (int i = 0; i < tr->count; i++)
        if (tr->xy[2 * i + axis] > m) m = tr->xy[2 * i + axis];
    return m;
}

/* One line per pushing contact, live ones and those parked in sleeping piles
 * (they keep the impulse they had when the pile fell asleep). */
static int pack_contacts(float t, float scale)
{
    const float invH = 1.0f / dx_substep(&world);
    int n = 0;
    for (int pass = 0; pass < 2; pass++) {
        const int from = pass == 0 ? 0 : PE_MAX_CONTACTS - world.parkedCount;
        const int to = pass == 0 ? world.contactCount : PE_MAX_CONTACTS;
        for (int i = from; i < to && n < MAX_CONTACT_LINES; i++) {
            const PeContact *c = &world.contact[i];
            if (!(c->jn > 0.0f)) continue;
            const int sb = c->b, sa = c->a;
            if (!pe_id_at(&world, sb)) continue;
            const float bx = lerp(prevX[sb], world.body[sb].x, t), by = lerp(prevY[sb], world.body[sb].y, t);
            float ax, ay;
            if (sa < PE_MAX_BODIES) {
                if (!pe_id_at(&world, sa)) continue;
                ax = lerp(prevX[sa], world.body[sa].x, t);
                ay = lerp(prevY[sa], world.body[sa].y, t);
            } else {
                /* A wall or segment: from b's centre to where it touches, against
                 * the normal (which points from a to b). */
                const float r = world.body[sb].radius;
                ax = bx - c->nx * r;
                ay = by - c->ny * r;
            }
            float *o = &contactBuf[n++ * DEMO_LINE_FLOATS];
            o[0] = ax;
            o[1] = ay;
            o[2] = bx;
            o[3] = by;
            o[4] = CONTACT_WIDTH;
            o[5] = 0.5f - 0.5f * clamp01(c->jn * invH / scale);
            o[6] = (float)DEMO_STYLE_NORMAL;
        }
    }
    return n;
}

/* The charts of the current scene; see the top of this file. */
static void fill_charts(void)
{
    frame.chart_count = 0;
    if (g.scene == SCENE_STRIP) {
        const float pred = (float)dx_strip_reference(&bonds, &strip);
        const float x1 = trace_max(&stripTrace, 0, 1.2f * pred), y1 = trace_max(&stripTrace, 1, 1.25f * pred);
        stripRef[0] = 0.0f;
        stripRef[1] = pred;
        stripRef[2] = x1;
        stripRef[3] = pred;
        DemoChart *c = demo_kit_chart(&frame, C_STRIP, 0.0f, 0.0f, x1, y1);
        demo_kit_chart_series(c, stripTrace.xy, stripTrace.count);
        demo_kit_chart_series(c, stripRef, 2);
        return;
    }
    /* A 20 s window that fills from the left, then scrolls. */
    const float now = (float)g.stepper.sim_time;
    const float x0 = now > WINDOW_S ? now - WINDOW_S : 0.0f, x1 = x0 + WINDOW_S;
    peakRef[0] = x0;
    peakRef[1] = 100.0f;
    peakRef[2] = x1;
    peakRef[3] = 100.0f;
    DemoChart *c = demo_kit_chart(&frame, C_PEAK, x0, 0.0f, x1, trace_max(&peakTrace, 1, 125.0f));
    demo_kit_chart_series(c, peakTrace.xy, peakTrace.count);
    demo_kit_chart_series(c, peakRef, 2);
    /* y from 0 to just above the bonds made; with none, fitted to the data. */
    c = demo_kit_chart(&frame, C_INTACT, x0, 0.0f, x1, 1.05f * (float)bonds.count);
    demo_kit_chart_series(c, intactTrace.xy, intactTrace.count);
}

const DemoFrame *demo_frame(void)
{
    const float t = demo_kit_alpha(&g.stepper);
    const int dragged = world.drag.active ? world.drag.slot : -1;
    const int forces = params[P_FORCES].value > 0.5f;
    const float strength = params[P_STRENGTH].value;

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
        float stress;
        if (forces) {
            /* Signed: the link's impulse is negative when it pulls the two
             * circles together (tension), positive when it pushes. */
            const PeLink *l = pe_get_link(&world, bonds.link[k]);
            const float scale = bonds.breakForce[k] > 0.0f ? bonds.breakForce[k] : strength;
            const float f = clamp01(bonds.load[k] / scale);
            stress = l && l->j > 0.0f ? 0.5f - 0.5f * f : 0.5f + 0.5f * f;
        } else {
            stress = clamp01(bonds.breakForce[k] > 0.0f ? bonds.load[k] / bonds.breakForce[k] : 0.0f);
        }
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
        float value = world.material[s] == g.matThrown ? VALUE_THROWN
                      : world.material[s] == g.matGrip ? VALUE_GRIP
                      : bondsOf[s]                     ? VALUE_BONDED
                                                       : VALUE_LOOSE;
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

    /* contact forces, only with the overlay on */
    const int nk = forces ? pack_contacts(t, strength) : 0;

    DemoLayer *L = frame.layers;
    demo_kit_layer(&L[L_CIRCLES], DEMO_POINTS, nc, circleBuf, DEMO_PAL_MATERIAL, DEMO_FLAG_RING);
    demo_kit_layer(&L[L_BONDS], DEMO_LINES, nb, bondBuf, forces ? DEMO_PAL_DIVERGE : DEMO_PAL_STRESS, 0);
    demo_kit_layer(&L[L_ROPE], DEMO_LINES, nrope, ropeBuf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_BALL], DEMO_POINTS, nball, ballBuf, DEMO_PAL_MATERIAL, DEMO_FLAG_RING);
    demo_kit_layer(&L[L_GHOST], DEMO_POINTS, nghost, ghostBuf, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&L[L_GUIDE], DEMO_LINES, nghost, guideBuf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_CONTACTS], DEMO_LINES, nk, contactBuf, DEMO_PAL_DIVERGE, 0);
    frame.layer_count = L_COUNT;

    const int inStrip = g.scene == SCENE_STRIP;
    frame.metric_count = M_COUNT;
    frame.metrics[M_CIRCLES] = (float)world.bodyCount;
    frame.metrics[M_BONDS] = (float)bonds.alive;
    frame.metrics[M_BROKEN] = (float)bonds.broken;
    frame.metrics[M_PHYSICS] = g.stepper.last_ms;
    frame.metrics[M_PEAK] = g.peak;
    frame.metrics[M_HUNG] = inStrip ? (float)(g.stripG * g.hungMass) : 0.0f;
    frame.metrics[M_PREDICT] = inStrip ? (float)dx_strip_reference(&bonds, &strip) : 0.0f;
    /* Exact as a float up to 2^24, then it starts again from 0 (the page reads a smaller
     * count as a new one). */
    frame.metrics[M_IMPACTS] = (float)(g.impacts & 0xFFFFFFu);
    fill_charts();

    frame.sim_time = (float)g.stepper.sim_time;
    frame.view[0] = 0.0f;
    frame.view[1] = 0.0f;
    frame.view[2] = WORLD_W;
    frame.view[3] = WORLD_H;
    frame.changed = g.dirty;
    g.dirty = 0;
    return &frame;
}
