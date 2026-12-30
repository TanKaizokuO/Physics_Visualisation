/* demo.c: the soft-body demo behind shared/demo.h.
 *
 * Pressure soft bodies (blob.c) on the circle engine: rings of circles joined
 * by springs, filled with a 2D ideal gas, P = nRT / A. Only the engine's public
 * API is used.
 *
 * World units are metres; the view is 12 x 6.75 m with y up. The fixed step is
 * SB_DT = 1/480 s of real time (one engine step in slow motion, see blob.h),
 * shorter than 1/60 s, so positions need no blending (TIME-4).
 *
 * Layers, in drawing order:
 *   0 fill    DEMO_TRIANGLES, palette MATERIAL, style GHOST: each intact blob as
 *             a fan from its centre, in the blob's colour
 *   1 skin    DEMO_LINES, palette STRESS: edges, value = stretch towards bursting
 *   2 circles DEMO_POINTS, palette MATERIAL: the skin circles; held ones SELECTED
 *   3 forces  DEMO_LINES, palette HEAT: the gas force on each circle (overlay)
 *   4 walls   DEMO_LINES, palette MONO: shelves, bin, piston, pedestal, spike
 *   5 ghost   DEMO_POINTS, palette MONO, style GHOST: the Poke finger, the
 *             Inflate and Deflate cursor
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "blob.h"
#include "demo.h"
#include "demo_kit.h"
#include "pe.h"
#include "rng.h"

/* ---- Fixed choices -------------------------------------------------------------- */

#define WORLD_W 12.0f
#define WORLD_H 6.75f

#define GRAB_REACH   1.0f   /* m: Drag takes the nearest circle this close            */
#define GRAB_HZ      3.0f   /* Drag: frequency of the pull on the blob                 */
#define GRAB_ZETA    0.7f
#define FORCE_CAP    1500.0f /* m/s^2: most a tool may accelerate one circle           */
#define POKE_R       0.25f  /* m: the finger                                           */
#define POKE_K       400.0f /* N/m per circle                                          */
#define POKE_C       6.0f   /* N s/m per circle, on approach only                      */
#define GAS_RATE     0.8f   /* 1/s: Inflate and Deflate change the gas by e^(rate t)   */
#define GAS_MIN      0.05f
#define GAS_MAX      12.0f
#define SPIKE_TOUCH  0.012f /* m: a circle this close to the spike pops its blob        */
#define PISTON_T     14.0f  /* s: one squeeze and release                              */
#define SMOOTH_T     0.1f   /* s: time constant of the measured pressure on the chart  */
#define VALVE_T      0.25f  /* s: the gas follows the Pressure slider this slowly, so a
                             * jump of the slider does not shock a skin into bursting */
#define TRACE_CAP    720    /* chart points: 12 s at 60 a second                       */

#define SKIN_WIDTH   0.03f
#define WALL_WIDTH   0.07f
#define FORCE_SCALE  0.015f /* m per N for the force arrows                            */
#define FORCE_MAX    0.6f
#define FORCE_WIDTH  0.022f
#define MAX_WALLS    16

enum { SCENE_BOUNCE, SCENE_SQUEEZE, SCENE_PILE, SCENE_BALLOON, SCENE_COUNT };
enum { P_TOOL, P_PRESSURE, P_STIFFNESS, P_DAMPING, P_GRAVITY, P_FORCES, P_COUNT };
enum { TOOL_DRAG, TOOL_POKE, TOOL_INFLATE, TOOL_DEFLATE };
enum { A_RESET, A_POP };
enum { L_FILL, L_SKIN, L_NODES, L_FORCES, L_WALLS, L_GHOST, L_COUNT };
enum { M_PRESSURE, M_AREA, M_NRT, M_GAUGE, M_EDGE, M_EDGE_FORCE, M_BLOBS, M_PHYSICS, M_COUNT };

static const char INFO[] =
    "{\"abi\":2,\"id\":\"softbody\",\"name\":\"Soft bodies\","
    "\"summary\":\"Jelly blobs and a balloon: rings of circles on springs, filled with an ideal gas.\","
    "\"hint\":\"Drag a blob and throw it\","
    "\"about\":\"Each blob is a ring of circles joined by springs on the circle engine, filled with a 2D "
    "ideal gas. Its pressure is P = nRT/A, with A the area of the ring from the shoelace formula, and every "
    "edge of length L is pushed outward with force P\\u00b7L\\u00b7n\\u0302, shared by its two circles. That "
    "force is the exact gradient of the gas energy, so a blob keeps its momentum. The engine runs in 1/480 s "
    "steps so the gas force acts smoothly. The chart reads the pressure back from the skin, contact and tool "
    "forces (2D virial theorem) and plots it against 1/A beside the ideal-gas line. Tests: a slow squeeze "
    "follows P\\u00b7A = nRT, momentum is kept, a free blob settles at the predicted size, and no circle "
    "leaves its ring. Limits: no bending stiffness, and the gas is isothermal and has no mass.\","
    "\"world\":{\"x0\":0,\"y0\":0,\"x1\":12,\"y1\":6.75},"
    "\"scenes\":[{\"id\":0,\"name\":\"Bouncing blobs\"},{\"id\":1,\"name\":\"Squeeze\"},"
    "{\"id\":2,\"name\":\"Pile of jelly\"},{\"id\":3,\"name\":\"Balloon\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Drag\",\"Poke\",\"Inflate\","
    "\"Deflate\"],\"default\":0},"
    "{\"id\":1,\"name\":\"Pressure nRT/A0\",\"kind\":\"range\",\"unit\":\"N/m\",\"min\":0,\"max\":400,"
    "\"step\":1,\"default\":70,\"restart\":false},"
    "{\"id\":2,\"name\":\"Spring stiffness\",\"kind\":\"range\",\"unit\":\"N/m\",\"min\":200,\"max\":5000,"
    "\"step\":10,\"default\":1500,\"restart\":false},"
    "{\"id\":3,\"name\":\"Damping\",\"kind\":\"range\",\"unit\":\"1/s\",\"min\":0,\"max\":10,"
    "\"step\":0.1,\"default\":1.5,\"restart\":false},"
    "{\"id\":4,\"name\":\"Gravity\",\"kind\":\"range\",\"unit\":\"m/s\\u00b2\",\"min\":0,"
    "\"max\":20,\"step\":0.01,\"default\":9.81,\"restart\":false},"
    "{\"id\":5,\"name\":\"Gas forces\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Drag\",\"hint\":\"Drag a blob; let go to throw it\"},"
    "{\"id\":1,\"name\":\"Poke\",\"hint\":\"Press a finger into the jelly\"},"
    "{\"id\":2,\"name\":\"Inflate\",\"hint\":\"Hold on a blob to pump gas in\"},"
    "{\"id\":3,\"name\":\"Deflate\",\"hint\":\"Hold on a blob to let gas out\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Reset\"},{\"id\":1,\"name\":\"Pop\"}],"
    "\"metrics\":[{\"name\":\"Pressure\",\"unit\":\"N/m\"},{\"name\":\"Area\",\"unit\":\"m\\u00b2\"},"
    "{\"name\":\"nRT\",\"unit\":\"J\"},{\"name\":\"Measured pressure\",\"unit\":\"N/m\"},"
    "{\"name\":\"Edge length\",\"unit\":\"m\"},{\"name\":\"Edge force\",\"unit\":\"N\"},"
    "{\"name\":\"Blobs\",\"unit\":\"\"},{\"name\":\"Physics\",\"unit\":\"ms\"}],"
    "\"charts\":[{\"title\":\"Pressure against 1/area\",\"x\":\"1/A (1/m\\u00b2)\",\"y\":\"P (N/m)\","
    "\"series\":[\"Measured from forces\",\"Ideal gas nRT/A\"]},"
    "{\"title\":\"P\\u00b7A over time\",\"x\":\"Time (s)\",\"y\":\"P\\u00b7A (J)\","
    "\"series\":[\"Measured P\\u00b7A\",\"nRT\"]}],"
    "\"equations\":[{\"text\":\"P\\u00b7A = nRT\",\"metrics\":[0,1,2]},"
    "{\"text\":\"F = P\\u00b7L\\u00b7n\\u0302\",\"metrics\":[5,0,4]},"
    "{\"text\":\"2PA = \\u2212\\u03a3 q\\u00b7F(skin, contacts) \\u2212 \\u03a3 m u\\u00b2\",\"metrics\":[3]}],"
    "\"autoplay\":{\"loop_s\":8,\"keys\":["
    "{\"t\":0,\"x\":5.6,\"y\":2.5,\"b\":0},{\"t\":1.2,\"x\":5.6,\"y\":0.7,\"b\":0},"
    "{\"t\":1.3,\"x\":5.6,\"y\":0.7,\"b\":1},{\"t\":2.3,\"x\":6.4,\"y\":3.6,\"b\":1},"
    "{\"t\":2.55,\"x\":7.4,\"y\":4.6,\"b\":1},{\"t\":2.6,\"x\":7.4,\"y\":4.6,\"b\":0},"
    "{\"t\":3.8,\"x\":3.0,\"y\":1.2,\"b\":0},{\"t\":4.6,\"x\":3.0,\"y\":0.6,\"b\":0},"
    "{\"t\":4.7,\"x\":3.0,\"y\":0.6,\"b\":1},{\"t\":5.7,\"x\":4.2,\"y\":3.4,\"b\":1},"
    "{\"t\":5.95,\"x\":5.0,\"y\":4.4,\"b\":1},{\"t\":6.0,\"x\":5.0,\"y\":4.4,\"b\":0},"
    "{\"t\":8.0,\"x\":5.6,\"y\":2.5,\"b\":0}]}}";

/* min, max, value, default, restart, integer. Static values, so set and get
 * work before demo_init. */
static DemoParam params[P_COUNT] = {
    [P_TOOL]      = {0.0f, 3.0f, 0.0f, 0.0f, 0, 1},
    [P_PRESSURE]  = {0.0f, 400.0f, 70.0f, 70.0f, 0, 0},
    [P_STIFFNESS] = {200.0f, 5000.0f, 1500.0f, 1500.0f, 0, 0},
    [P_DAMPING]   = {0.0f, 10.0f, 1.5f, 1.5f, 0, 0},
    [P_GRAVITY]   = {0.0f, 20.0f, 9.81f, 9.81f, 0, 0},
    [P_FORCES]    = {0.0f, 1.0f, 0.0f, 0.0f, 0, 1},
};

/* ---- State ---------------------------------------------------------------------- */

static PeWorld world; /* about 16 MB: the reason for softbody_MEMORY_MB */
static SbSoft soft;

typedef struct Deco { float ax, ay, bx, by; } Deco; /* drawn-only lines (rods) */

static struct {
    int         inited;
    int         scene;
    uint32_t    seed;
    DemoStepper stepper;
    DemoPointerState ptr[DEMO_KIT_MAX_POINTERS];
    long  steps;              /* engine steps since the scene was loaded             */
    int   dirty;
    int   focus;              /* blob shown in metrics and charts                    */
    /* tools */
    int   tool;               /* tool in use since the press, or -1                  */
    int   grab[3], grabCount;
    float grabOx[3], grabOy[3];
    int   target;             /* Inflate / Deflate: the blob being pumped, or -1      */
    float px, py, pvx, pvy;   /* pointer for this demo_advance, clamped              */
    /* scene furniture */
    int   piston;             /* segment index, or -1                                */
    float pistonHi, pistonLo, pistonY;
    int   spike[2];           /* segment indices of the spike's two sides, or -1     */
    int   decoCount;
    Deco  deco[4];
    /* every blob's measured pressure and area, smoothed over SMOOTH_T */
    int   seeded;
    float gaugeS[SB_MAX_BLOBS], areaS[SB_MAX_BLOBS];
    float traceNRT;           /* nRT of the focus blob when its pressure line began  */
} g = {.tool = -1, .target = -1, .piston = -1, .spike = {-1, -1}};

static float pvXY[2 * TRACE_CAP], paXY[2 * TRACE_CAP], nrtXY[2 * TRACE_CAP], refXY[4];
static DemoKitTrace pvTrace = {pvXY, TRACE_CAP, 0, DEMO_KIT_TRACE_SCROLL, 1, 0};
static DemoKitTrace paTrace = {paXY, TRACE_CAP, 0, DEMO_KIT_TRACE_SCROLL, 1, 0};
static DemoKitTrace nrtTrace = {nrtXY, TRACE_CAP, 0, DEMO_KIT_TRACE_SCROLL, 1, 0};

static float fillBuf[SB_MAX_NODES * DEMO_TRI_FLOATS];
static float skinBuf[SB_MAX_NODES * DEMO_LINE_FLOATS];
static float nodeBuf[SB_MAX_NODES * DEMO_POINT_FLOATS];
static float forceBuf[SB_MAX_NODES * DEMO_LINE_FLOATS];
static float wallBuf[(PE_MAX_SEGMENTS + 4) * DEMO_LINE_FLOATS];
static float ghostBuf[DEMO_POINT_FLOATS];
static uint8_t held[SB_MAX_NODES];
static DemoFrame frame;

PeWorld *softbody_world(void) { return &world; }
SbSoft *softbody_soft(void) { return &soft; }

static int slot_of(PeId id) { return (int)(id & 0xFFFFu); }
static const PeBody *node_body(int e) { return &world.body[slot_of(soft.node[e])]; }

/* MATERIAL palette values for the blobs: 16 fixed colours, value = index / 15. */
static float colour_of(int k)
{
    static const int pick[8] = {6, 3, 9, 12, 4, 10, 7, 13};
    return (float)pick[k % 8] / 15.0f;
}

/* ---- Scenes --------------------------------------------------------------------- */

static void add_wall(float ax, float ay, float bx, float by)
{
    pe_add_segment(&world, ax, ay, bx, by, 0);
}

static void add_deco(float ax, float ay, float bx, float by)
{
    if (g.decoCount >= 4) return;
    g.deco[g.decoCount++] = (Deco){ax, ay, bx, by};
}

static void clear_traces(void)
{
    demo_kit_trace_reset(&pvTrace);
    demo_kit_trace_reset(&paTrace);
    demo_kit_trace_reset(&nrtTrace);
    g.traceNRT = 0.0f;
}

static void set_focus(int k)
{
    if (k < 0 || k >= soft.blobCount || k == g.focus) return;
    g.focus = k;
    clear_traces();
}

/* A blob resting on height `floor`: centre one equilibrium radius plus a circle above. */
static float resting_y(float floorY, float R0)
{
    int n = sb_ring_size(R0);
    float L0 = sb_rest_edge(R0, n);
    float L = sb_equilibrium_edge(n, L0, soft.pressure * sb_rest_area(R0, n), soft.stiffness);
    return floorY + L / (2.0f * sinf(3.14159265f / (float)n)) + SB_RADIUS + 0.01f;
}

static void load_scene(int scene)
{
    pe_init(&world, WORLD_W, WORLD_H);
    world.sleeping = false; /* a sleeping circle has no mass, and the gas acts on every one */
    world.gravityY = world.lastGravityY = -SB_A_TO_ENGINE(params[P_GRAVITY].value);
    world.materials[0].friction = 0.6f;
    soft.pressure = params[P_PRESSURE].value;
    soft.stiffness = params[P_STIFFNESS].value;
    soft.damping = params[P_DAMPING].value;
    soft.burst = 1;
    sb_reset(&soft, &world, 0.5f);
    g.steps = 0;
    g.tool = -1;
    g.grabCount = 0;
    g.target = -1;
    g.piston = -1;
    g.spike[0] = g.spike[1] = -1;
    g.decoCount = 0;
    g.focus = 0;
    g.seeded = 0;
    clear_traces();
    Rng rng;
    rng_seed(&rng, g.seed);

    switch (scene) {
    case SCENE_BOUNCE:
        /* Two slanted shelves; one blob resting on the floor, four dropped. */
        add_wall(0.0f, 3.6f, 3.2f, 2.6f);
        add_wall(8.6f, 2.2f, 12.0f, 3.2f);
        sb_add_blob(&soft, &world, 5.6f, resting_y(0.0f, 0.6f), 0.6f, 0, 0.0f, 0.0f, colour_of(0));
        sb_add_blob(&soft, &world, 1.4f, 5.2f, 0.5f, 0, 1.2f, 0.0f, colour_of(1));
        sb_add_blob(&soft, &world, 3.9f, 4.4f, 0.4f, 0, 0.5f, 1.0f, colour_of(2));
        sb_add_blob(&soft, &world, 7.8f, 5.6f, 0.45f, 0, -0.8f, 0.0f, colour_of(3));
        sb_add_blob(&soft, &world, 10.4f, 5.4f, 0.55f, 0, -0.5f, 0.5f, colour_of(4));
        break;
    case SCENE_SQUEEZE: {
        /* One large blob on the floor under a wide piston plate that goes slowly
         * down and up again (PISTON_T), squeezing it to about a quarter of its
         * height. */
        const float R0 = 1.0f, y = resting_y(0.0f, R0);
        sb_add_blob(&soft, &world, 6.0f, y, R0, 0, 0.0f, 0.0f, colour_of(0));
        g.pistonHi = 2.0f * y + 0.25f;
        g.pistonLo = 0.75f;
        g.pistonY = g.pistonHi;
        g.piston = pe_add_segment(&world, 3.4f, g.pistonY, 8.6f, g.pistonY, 0);
        add_deco(6.0f, g.pistonY, 6.0f, WORLD_H);
        break;
    }
    case SCENE_PILE:
        /* Sixteen small blobs of random sizes dropped into a bin. */
        add_wall(3.0f, 0.0f, 3.0f, 3.2f);
        add_wall(9.0f, 0.0f, 9.0f, 3.2f);
        for (int row = 0; row < 4; row++)
            for (int col = 0; col < 4; col++) {
                float R0 = rng_range(&rng, 0.32f, 0.42f);
                float x = 3.9f + 1.4f * (float)col + (row & 1 ? 0.2f : -0.2f) + rng_range(&rng, -0.08f, 0.08f);
                float y = row == 0 ? resting_y(0.0f, R0) : 0.6f + 1.05f * (float)row;
                sb_add_blob(&soft, &world, x, y, R0, 0, 0.0f, 0.0f, colour_of(row * 4 + col));
            }
        break;
    default: { /* SCENE_BALLOON */
        /* A balloon on a little table under a spike: more pressure, or the
         * Inflate tool, and it grows into the spike and pops. */
        add_wall(4.9f, 0.6f, 7.1f, 0.6f);
        add_wall(5.0f, 0.0f, 5.0f, 0.6f);
        add_wall(7.0f, 0.0f, 7.0f, 0.6f);
        const float R0 = 0.9f;
        sb_add_blob(&soft, &world, 6.0f, resting_y(0.6f, R0), R0, 0, 0.0f, 0.0f, colour_of(3));
        const float tipY = 3.37f, topY = 3.92f;
        g.spike[0] = pe_add_segment(&world, 5.82f, topY, 6.0f, tipY, 0);
        g.spike[1] = pe_add_segment(&world, 6.0f, tipY, 6.18f, topY, 0);
        add_wall(5.82f, topY, 6.18f, topY);
        add_deco(6.0f, topY, 6.0f, WORLD_H);
        break;
    }
    }
    sb_update_shapes(&soft, &world);
}

/* ---- Tools (IF-1, IF-2) ------------------------------------------------------------- */

static float clamp_x(float x) { return fminf(fmaxf(x, -1.0f), WORLD_W + 1.0f); }
static float clamp_y(float y) { return fminf(fmaxf(y, -1.0f), WORLD_H + 1.0f); }

/* The node nearest to (x, y): of the blob containing the point if there is one,
 * else of any blob within `reach`. -1 if none. */
static int nearest_node(float x, float y, float reach)
{
    int inside = sb_blob_at(&soft, &world, x, y);
    int best = -1;
    float bd = reach * reach;
    for (int k = 0; k < soft.blobCount; k++) {
        if (inside >= 0 && k != inside) continue;
        const SbBlob *b = &soft.blob[k];
        for (int i = 0; i < b->count; i++) {
            const PeBody *p = node_body(b->first + i);
            float d = (p->x - x) * (p->x - x) + (p->y - y) * (p->y - y);
            if (d < bd || (inside >= 0 && best < 0)) {
                bd = d;
                best = b->first + i;
            }
        }
    }
    return best;
}

static int blob_of_node(int e) { return e < 0 ? -1 : soft.blobOf[slot_of(soft.node[e])] - 1; }

/* The blob Inflate or Deflate acts on at (x, y): the one containing it, or the
 * nearest within GRAB_REACH; never a popped one. */
static int pump_target(float x, float y)
{
    int k = sb_blob_at(&soft, &world, x, y);
    if (k < 0) k = blob_of_node(nearest_node(x, y, GRAB_REACH));
    return k >= 0 && !soft.blob[k].popped ? k : -1;
}

static void end_tool(void)
{
    g.tool = -1;
    g.grabCount = 0;
    g.target = -1;
}

static void begin_tool(int tool, float x, float y)
{
    end_tool();
    if (tool == TOOL_DRAG) {
        int e = nearest_node(x, y, GRAB_REACH);
        if (e < 0) return;
        const int k = blob_of_node(e);
        const SbBlob *b = &soft.blob[k];
        const int i = e - b->first;
        const int pick[3] = {e, b->first + (i + 1) % b->count, b->first + (i + b->count - 1) % b->count};
        const PeBody *c = node_body(e);
        for (int j = 0; j < 3; j++) {
            const PeBody *p = node_body(pick[j]);
            g.grab[j] = pick[j];
            g.grabOx[j] = p->x - c->x;
            g.grabOy[j] = p->y - c->y;
        }
        g.grabCount = 3;
        set_focus(k);
    } else if (tool == TOOL_INFLATE || tool == TOOL_DEFLATE) {
        g.target = pump_target(x, y);
        if (g.target >= 0) set_focus(g.target);
    }
    g.tool = tool;
}

static void apply_tools(void)
{
    DemoPointerState *p = &g.ptr[0];
    g.px = clamp_x(p->x);
    g.py = clamp_y(p->y);
    g.pvx = fminf(fmaxf(p->vx, -20.0f), 20.0f);
    g.pvy = fminf(fmaxf(p->vy, -20.0f), 20.0f);
    if (p->pressed) begin_tool((int)params[P_TOOL].value, clamp_x(p->press_x), clamp_y(p->press_y));
    /* Only a pointer that is up now ends the tool; a release before a new press was handled above. */
    if (p->released && !p->down && g.tool >= 0) end_tool();
    demo_kit_pointer_consume(p);
}

static void cap_force(float *fx, float *fy, float most)
{
    float f = sqrtf(*fx * *fx + *fy * *fy);
    if (f > most) {
        *fx *= most / f;
        *fy *= most / f;
    }
}

/* Forces of the tool in use for one step, into soft.toolX/Y (real newtons). */
static void tool_forces(void)
{
    const float m = soft.mass, cap = m * FORCE_CAP;
    if (g.tool == TOOL_DRAG && g.grabCount > 0) {
        /* A critically damped pull towards the pointer, sized for the blob's mass
         * shared by the held circles; the damping is capped so the explicit step
         * stays stable. */
        const SbBlob *b = &soft.blob[blob_of_node(g.grab[0])];
        const float meff = m * (float)b->count / (float)g.grabCount, w = 2.0f * 3.14159265f * GRAB_HZ;
        const float k = meff * w * w, c = fminf(meff * 2.0f * GRAB_ZETA * w, m / SB_DT);
        for (int j = 0; j < g.grabCount; j++) {
            const int e = g.grab[j];
            const PeBody *p = node_body(e);
            float fx = k * (g.px + g.grabOx[j] - p->x) + c * (g.pvx - SB_V_FROM_ENGINE(p->vx));
            float fy = k * (g.py + g.grabOy[j] - p->y) + c * (g.pvy - SB_V_FROM_ENGINE(p->vy));
            cap_force(&fx, &fy, cap);
            soft.toolX[e] += fx;
            soft.toolY[e] += fy;
        }
    } else if (g.tool == TOOL_POKE) {
        /* A round finger: circles inside it are pushed out along the radius. */
        const float reach = POKE_R + SB_RADIUS;
        for (int e = 0; e < soft.nodeCount; e++) {
            const PeBody *p = node_body(e);
            float dx = p->x - g.px, dy = p->y - g.py, d2 = dx * dx + dy * dy;
            if (d2 >= reach * reach || d2 < 1e-12f) continue;
            float d = sqrtf(d2), nx = dx / d, ny = dy / d;
            float vn = (SB_V_FROM_ENGINE(p->vx) - g.pvx) * nx + (SB_V_FROM_ENGINE(p->vy) - g.pvy) * ny;
            float f = POKE_K * (reach - d) - (vn < 0.0f ? POKE_C * vn : 0.0f);
            f = fminf(fmaxf(f, 0.0f), cap);
            soft.toolX[e] += f * nx;
            soft.toolY[e] += f * ny;
        }
    } else if (g.tool == TOOL_INFLATE || g.tool == TOOL_DEFLATE) {
        if (g.target < 0 || soft.blob[g.target].popped) {
            g.target = pump_target(g.px, g.py);
            if (g.target >= 0) set_focus(g.target);
        }
        if (g.target >= 0) {
            SbBlob *b = &soft.blob[g.target];
            float rate = g.tool == TOOL_INFLATE ? GAS_RATE : -GAS_RATE;
            b->gas = fminf(fmaxf(b->gas * expf(rate * SB_DT), GAS_MIN), GAS_MAX);
        }
    }
}

/* ---- Stepping ------------------------------------------------------------------------ */

static float seg_distance(const PeSegment *s, float x, float y)
{
    float ex = s->bx - s->ax, ey = s->by - s->ay, l2 = ex * ex + ey * ey;
    float t = l2 > 0.0f ? ((x - s->ax) * ex + (y - s->ay) * ey) / l2 : 0.0f;
    t = fminf(fmaxf(t, 0.0f), 1.0f);
    float dx = s->ax + t * ex - x, dy = s->ay + t * ey - y;
    return sqrtf(dx * dx + dy * dy);
}

/* Balloon: a circle touching the spike tears its blob next to it. */
static void check_spike(void)
{
    if (g.spike[0] < 0) return;
    for (int k = 0; k < soft.blobCount; k++) {
        const SbBlob *b = &soft.blob[k];
        if (b->popped) continue;
        for (int i = 0; i < b->count; i++) {
            const PeBody *p = node_body(b->first + i);
            float d = fminf(seg_distance(&world.segment[g.spike[0]], p->x, p->y),
                            seg_distance(&world.segment[g.spike[1]], p->x, p->y));
            if (d > SB_RADIUS + SPIKE_TOUCH) continue;
            sb_pop(&soft, &world, k, i);
            set_focus(k);
            break;
        }
    }
}

static void move_piston(void)
{
    if (g.piston < 0) return;
    const double t = (double)g.steps * SB_DT, phase = 0.5 * (1.0 - cos(2.0 * 3.14159265358979 * t / PISTON_T));
    g.pistonY = g.pistonHi - (g.pistonHi - g.pistonLo) * (float)phase;
    PeSegment *s = &world.segment[g.piston];
    s->ay = s->by = g.pistonY;
    pe_wake_all(&world); /* pe.h: after moving a segment directly */
    g.deco[0].ay = g.pistonY;
}

static void step_once(void *ctx)
{
    (void)ctx;
    soft.pressure += (params[P_PRESSURE].value - soft.pressure) * (1.0f - expf(-SB_DT / VALVE_T));
    soft.damping = params[P_DAMPING].value;
    world.gravityY = -SB_A_TO_ENGINE(params[P_GRAVITY].value);
    move_piston();
    tool_forces();
    sb_step(&soft, &world);
    check_spike();
    g.steps++;

    /* Measured pressure and area of every blob, smoothed over SMOOTH_T, so a
     * blob that becomes the focus already has a settled value. */
    const float a = SB_DT / (SMOOTH_T + SB_DT);
    for (int k = 0; k < soft.blobCount; k++) {
        if (!g.seeded) { /* assigned, not blended: x + (y - x) need not round to y */
            g.gaugeS[k] = soft.blob[k].gauge;
            g.areaS[k] = soft.blob[k].area;
        }
        g.gaugeS[k] += a * (soft.blob[k].gauge - g.gaugeS[k]);
        g.areaS[k] += a * (soft.blob[k].area - g.areaS[k]);
    }
    g.seeded = 1;

    /* The focus blob's charts, 60 points a second. */
    if (g.focus >= soft.blobCount || soft.blob[g.focus].popped) return;
    const SbBlob *b = &soft.blob[g.focus];
    const float gs = g.gaugeS[g.focus], as = g.areaS[g.focus];
    if (g.steps % SB_SLOW != 0 || !(as > 0.0f)) return;
    /* A new amount of gas starts a new line on the pressure chart. */
    if (!(fabsf(b->nRT - g.traceNRT) <= 0.005f * g.traceNRT)) {
        demo_kit_trace_reset(&pvTrace);
        g.traceNRT = b->nRT;
    }
    const float t = (float)((double)g.steps * SB_DT);
    demo_kit_trace_push(&pvTrace, 1.0f / as, gs);
    demo_kit_trace_push(&paTrace, t, gs * as);
    demo_kit_trace_push(&nrtTrace, t, b->nRT);
}

static int pop_one(void)
{
    if (g.focus < soft.blobCount && sb_pop(&soft, &world, g.focus, -1)) return 1;
    int best = -1;
    for (int k = 0; k < soft.blobCount; k++)
        if (!soft.blob[k].popped && (best < 0 || soft.blob[k].pressure > soft.blob[best].pressure)) best = k;
    if (best < 0) return 0;
    sb_pop(&soft, &world, best, -1);
    set_focus(best);
    return 1;
}

/* ---- The nine functions -------------------------------------------------------------- */

int demo_abi(void) { return DEMO_ABI; }

const char *demo_info(void) { return INFO; }

int demo_init(uint32_t seed, int scene)
{
    if (scene < 0 || scene >= SCENE_COUNT) return 0;
    g.seed = seed;
    g.scene = scene;
    demo_kit_stepper_reset(&g.stepper, SB_DT);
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
    if (id == P_STIFFNESS) {
        soft.stiffness = params[P_STIFFNESS].value;
        soft.stiffnessStale = 1; /* applied by the next step */
    } else if (id == P_TOOL) {
        end_tool();
    }
}

float demo_get_param(int id) { return demo_kit_param_get(params, P_COUNT, id); }

void demo_action(int id)
{
    if (!g.inited) return;
    if (id == A_RESET) load_scene(g.scene);
    else if (id == A_POP) pop_one();
    else return;
    g.dirty = 1;
}

/* ---- Frame ------------------------------------------------------------------------------ */

static float *line_item(float *o, float ax, float ay, float bx, float by, float width, float value, int style)
{
    o[0] = ax;
    o[1] = ay;
    o[2] = bx;
    o[3] = by;
    o[4] = width;
    o[5] = value;
    o[6] = (float)style;
    return o + DEMO_LINE_FLOATS;
}

const DemoFrame *demo_frame(void)
{
    memset(held, 0, sizeof held);
    if (g.tool == TOOL_DRAG)
        for (int j = 0; j < g.grabCount; j++) held[g.grab[j]] = 1;
    const int arrows = params[P_FORCES].value > 0.5f;

    int nf = 0, ns = 0, nn = 0, na = 0;
    for (int k = 0; k < soft.blobCount; k++) {
        const SbBlob *b = &soft.blob[k];
        const int n = b->count;
        for (int i = 0; i < n; i++) {
            const int e = b->first + i, en = b->first + (i + 1) % n;
            const PeBody *p = node_body(e), *q = node_body(en);
            if (!b->popped) {
                float *t = &fillBuf[nf++ * DEMO_TRI_FLOATS];
                const float cs[6] = {b->cx, b->cy, p->x, p->y, q->x, q->y};
                for (int c = 0; c < 3; c++) {
                    t[4 * c + 0] = cs[2 * c];
                    t[4 * c + 1] = cs[2 * c + 1];
                    t[4 * c + 2] = b->colour;
                    t[4 * c + 3] = (float)DEMO_STYLE_GHOST;
                }
            }
            if (soft.link[e]) {
                float dx = q->x - p->x, dy = q->y - p->y;
                float stretch = (sqrtf(dx * dx + dy * dy) / b->L0 - 1.0f) / (SB_BURST - 1.0f);
                stretch = fminf(fmaxf(stretch, 0.0f), 1.0f);
                line_item(&skinBuf[ns++ * DEMO_LINE_FLOATS], p->x, p->y, q->x, q->y, SKIN_WIDTH, stretch,
                          DEMO_STYLE_NORMAL);
            }
            float *o = &nodeBuf[nn++ * DEMO_POINT_FLOATS];
            o[0] = p->x;
            o[1] = p->y;
            o[2] = p->radius;
            o[3] = 0.0f;
            o[4] = b->colour;
            o[5] = (float)(held[e] ? DEMO_STYLE_SELECTED : DEMO_STYLE_NORMAL);
            if (arrows && !b->popped) {
                float fx = soft.gasX[e] * FORCE_SCALE, fy = soft.gasY[e] * FORCE_SCALE;
                cap_force(&fx, &fy, FORCE_MAX);
                line_item(&forceBuf[na++ * DEMO_LINE_FLOATS], p->x, p->y, p->x + fx, p->y + fy, FORCE_WIDTH, 0.75f,
                          DEMO_STYLE_NORMAL);
            }
        }
    }

    int nw = 0;
    for (int s = 0; s < world.segmentCount; s++) {
        const PeSegment *sg = &world.segment[s];
        if (!sg->active) continue;
        line_item(&wallBuf[nw++ * DEMO_LINE_FLOATS], sg->ax, sg->ay, sg->bx, sg->by, WALL_WIDTH, 0.55f,
                  DEMO_STYLE_NORMAL);
    }
    for (int d = 0; d < g.decoCount; d++)
        line_item(&wallBuf[nw++ * DEMO_LINE_FLOATS], g.deco[d].ax, g.deco[d].ay, g.deco[d].bx, g.deco[d].by,
                  WALL_WIDTH * 0.6f, 0.4f, DEMO_STYLE_NORMAL);

    int ng = 0;
    if (g.tool == TOOL_POKE || g.tool == TOOL_INFLATE || g.tool == TOOL_DEFLATE) {
        ghostBuf[0] = g.px;
        ghostBuf[1] = g.py;
        ghostBuf[2] = g.tool == TOOL_POKE ? POKE_R : 0.15f;
        ghostBuf[3] = 0.0f;
        ghostBuf[4] = g.tool == TOOL_DEFLATE ? 0.45f : 0.9f;
        ghostBuf[5] = (float)DEMO_STYLE_GHOST;
        ng = 1;
    }

    DemoLayer *L = frame.layers;
    demo_kit_layer(&L[L_FILL], DEMO_TRIANGLES, nf, fillBuf, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&L[L_SKIN], DEMO_LINES, ns, skinBuf, DEMO_PAL_STRESS, 0);
    demo_kit_layer(&L[L_NODES], DEMO_POINTS, nn, nodeBuf, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&L[L_FORCES], DEMO_LINES, na, forceBuf, DEMO_PAL_HEAT, 0);
    demo_kit_layer(&L[L_WALLS], DEMO_LINES, nw, wallBuf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_GHOST], DEMO_POINTS, ng, ghostBuf, DEMO_PAL_MONO, 0);
    frame.layer_count = L_COUNT;

    /* Metrics of the focus blob. */
    const SbBlob *b = g.focus < soft.blobCount ? &soft.blob[g.focus] : NULL;
    int intact = 0;
    for (int k = 0; k < soft.blobCount; k++) intact += !soft.blob[k].popped;
    frame.metric_count = M_COUNT;
    frame.metrics[M_PRESSURE] = b ? b->pressure : 0.0f;
    frame.metrics[M_AREA] = b ? b->area : 0.0f;
    frame.metrics[M_NRT] = b ? b->nRT : 0.0f;
    frame.metrics[M_GAUGE] = b && !b->popped && g.seeded ? g.gaugeS[g.focus] : 0.0f;
    frame.metrics[M_EDGE] = b ? b->meanEdge : 0.0f;
    frame.metrics[M_EDGE_FORCE] = b ? b->pressure * b->meanEdge : 0.0f;
    frame.metrics[M_BLOBS] = (float)intact;
    frame.metrics[M_PHYSICS] = g.stepper.last_ms;

    /* Charts: measured pressure against 1/A with the ideal-gas line through the
     * same range, and P A against time with nRT. */
    frame.chart_count = 0;
    DemoChart *c = demo_kit_chart(&frame, 0, 0.0f, 0.0f, 0.0f, 0.0f);
    demo_kit_chart_series(c, pvTrace.xy, pvTrace.count);
    int nref = 0;
    if (b && !b->popped && b->area > 0.0f) {
        float lo = INFINITY, hi = -INFINITY;
        for (int i = 0; i < pvTrace.count; i++) {
            lo = fminf(lo, pvXY[2 * i]);
            hi = fmaxf(hi, pvXY[2 * i]);
        }
        if (pvTrace.count == 0) lo = hi = 1.0f / b->area;
        float pad = fmaxf(0.05f * (hi - lo), 0.05f * hi);
        lo = fmaxf(lo - pad, 0.0f);
        hi += pad;
        refXY[0] = lo;
        refXY[1] = b->nRT * lo;
        refXY[2] = hi;
        refXY[3] = b->nRT * hi;
        nref = 2;
    }
    demo_kit_chart_series(c, refXY, nref);
    c = demo_kit_chart(&frame, 1, 0.0f, 0.0f, 0.0f, 0.0f);
    demo_kit_chart_series(c, paTrace.xy, paTrace.count);
    demo_kit_chart_series(c, nrtTrace.xy, nrtTrace.count);

    frame.sim_time = (float)g.stepper.sim_time;
    frame.view[0] = 0.0f;
    frame.view[1] = 0.0f;
    frame.view[2] = WORLD_W;
    frame.view[3] = WORLD_H;
    frame.changed = g.dirty;
    g.dirty = 0;
    return &frame;
}
