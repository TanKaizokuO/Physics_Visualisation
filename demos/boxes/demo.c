/* demo.c: the boxes demo (SPEC 10.5, full version) behind shared/demo.h.
 *
 * Rigid boxes and the convex pieces cut from them, on the engine in rb.c,
 * written for this demo. World units are metres; the room is 16 m wide with
 * walls, a floor and a ceiling at 12 m, and the view shows it up to 9 m. One
 * fixed step of 1/60 s (with `Substeps` substeps inside rb_step), so poses are
 * blended between the last two steps for drawing (TIME-4).
 *
 * Layers, in drawing order:
 *   0 static     DEMO_TRIANGLES, palette MONO: floor, walls, slope, ramp, hook
 *   1 bodies     DEMO_TRIANGLES, palette MATERIAL: sleeping bodies STATIC,
 *                the dragged one SELECTED
 *   2 outlines   DEMO_LINES, palette MONO: every polygon's edges
 *   3 lines      DEMO_LINES, palette MONO: the weight's rod, the drag spring,
 *                and the Cut and Throw guides (DASHED)
 *   4 ghost      DEMO_TRIANGLES, style GHOST: the box being aimed with Throw
 *   5 joints     DEMO_POINTS, palette STRESS: load / breaking force
 *                (overlay "Joint loads")
 *   6 contacts   DEMO_POINTS, palette HEAT: contact points by force
 *                (overlay "Contact points")
 *   7 normals    DEMO_LINES, palette HEAT: their normals
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "boxes.h"
#include "demo.h"
#include "demo_kit.h"
#include "rb.h"
#include "rng.h"

#define PI  3.14159265358979323846
#define DEG (PI / 180.0)

/* ---- Fixed choices ------------------------------------------------------------------ */

#define STEP        (1.0 / 60.0)
#define ROOM_W      16.0
#define ROOM_H      12.0
#define VIEW_X0     (-0.3f)
#define VIEW_Y0     (-0.3f)
#define VIEW_X1     16.3f
#define VIEW_Y1     9.0f

#define DENSITY         1.0   /* kg/m^2: boxes, bricks, dominoes            */
#define DENSITY_THROWN  2.0
#define DENSITY_WEIGHT  6.0
#define STATIC_FRICTION 1.0   /* pairs take the smaller coefficient, so a body's own value rules */

#define MAX_THROWN     16
#define THROW_HALF     0.2    /* m: half the side of a thrown box           */
#define THROW_GAIN     3.0    /* 1/s: launch speed per metre dragged        */
#define THROW_MAX      25.0   /* m/s                                        */
#define EXPLODE_RADIUS 2.5
#define EXPLODE_SPEED  10.0
#define PICK_REACH     0.3
#define MAX_CUTS       24     /* bodies one Cut stroke may split            */

/* Pyramid (also used by the autoplay keys in INFO) */
#define PYR_ROWS  10
#define PYR_BOX   0.5
#define PYR_PITCH 0.52
#define PYR_X     8.0

/* Breakable wall: running bond, 10 bricks of 0.5 x 0.25 m per row */
#define WALL_X0    6.6
#define WALL_ROWS  14
#define WALL_COLS  10
#define BRICK_W    0.5
#define BRICK_H    0.25
#define JOINT_INSET 0.03
#define PIVOT_X    6.4
#define PIVOT_Y    8.6
#define ROD_LEN    6.0
#define WEIGHT_R   0.55

/* Slope */
#define SLOPE_RUN  9.0
#define SLOPE_BOX  0.25       /* half side                                  */

/* Drawing */
#define OUTLINE_W    0.02f
#define LINE_W       0.025f
#define JOINT_R      0.025f
#define CONTACT_R    0.03f
#define NORMAL_LEN   0.15f
#define STATIC_VALUE 0.24f
#define STATIC_EDGE  0.40f
#define EDGE_VALUE   0.05f

enum { SCENE_PYRAMID, SCENE_STACK, SCENE_DOMINO, SCENE_WALL, SCENE_SLOPE, SCENE_COUNT };
enum { P_TOOL, P_GRAVITY, P_FRICTION, P_RESTITUTION, P_SUBSTEPS, P_ITERATIONS, P_SLEEPING, P_STRENGTH, P_SLOPE,
       P_SHOW_CONTACTS, P_SHOW_JOINTS, P_COUNT };
enum { TOOL_DRAG, TOOL_THROW, TOOL_CUT, TOOL_EXPLODE };
enum { A_RESET, A_EXPLODE };
enum { L_STATIC, L_BODIES, L_OUTLINES, L_LINES, L_GHOST, L_JOINTS, L_CONTACTS, L_NORMALS, L_COUNT };
enum { M_BODIES, M_ASLEEP, M_CONTACTS, M_JOINTS, M_MASS, M_ENERGY, M_MOMENTUM, M_HEIGHT, M_TAN, M_PHYSICS,
       M_IMPACTS, M_COUNT };
enum { C_HEIGHT, C_ENERGY, C_FALLEN, C_JOINTS, C_SLIDE }; /* index into "charts" */

_Static_assert((int)SCENE_COUNT == (int)BOXES_SCENE_COUNT, "boxes.h scene list");
_Static_assert((int)P_COUNT == (int)BOXES_P_COUNT, "boxes.h parameter list");

/* MATERIAL palette entries (index / 15) */
enum { COL_STEEL = 0, COL_AMBER = 1, COL_CYAN = 2, COL_CORAL = 3, COL_GREEN = 4, COL_YELLOW = 6, COL_BLUE = 7,
       COL_PINK = 8, COL_MINT = 9, COL_COPPER = 10, COL_SILVER = 11, COL_BRICK = 12, COL_TEAL = 13, COL_SAND = 14 };

/* The friction of each slope box, from the bottom. */
static const double SLOPE_MU[4] = { 0.2, 0.4, 0.6, 0.8 };
static const int SLOPE_COL[4] = { COL_CYAN, COL_GREEN, COL_AMBER, COL_CORAL };

static const char INFO[] =
    "{\"abi\":2,\"id\":\"boxes\",\"name\":\"Boxes\","
    "\"summary\":\"Stacks, dominoes and a jointed brick wall of rigid boxes to drag, throw, slice and blow "
    "up.\","
    "\"hint\":\"Drag a box, or pick Cut and drag a line through one\","
    "\"about\":\"Rigid boxes, and the convex pieces cut from them, on a small engine written for this demo. "
    "Collisions use the separating axis test, then clip one edge against the other's face for up to two "
    "contact points. Sequential impulses with warm starting solve the contacts, with Coulomb friction and "
    "restitution; overlap is removed with split impulses, so the correction adds no energy. Each 1/60 s step "
    "has four substeps. Pin joints break when their force passes a set strength. Cutting splits a body into "
    "two with exactly the same total mass and the same momentum. Tests: the friction threshold on a slope, "
    "momentum in a collision, a ten-box stack, joint breaking and cutting. Limits: polygons only, and no "
    "continuous collision for very thin, very fast pieces.\","
    "\"world\":{\"x0\":-0.3,\"y0\":-0.3,\"x1\":16.3,\"y1\":9},"
    "\"scenes\":[{\"id\":0,\"name\":\"Box pyramid\"},{\"id\":1,\"name\":\"Tall stack\"},"
    "{\"id\":2,\"name\":\"Domino run\"},{\"id\":3,\"name\":\"Breakable wall\"},{\"id\":4,\"name\":\"Slope\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Drag\",\"Throw\",\"Cut\",\"Explode\"],"
    "\"default\":0},"
    "{\"id\":1,\"name\":\"Gravity\",\"kind\":\"range\",\"unit\":\"m/s\\u00b2\",\"min\":0,\"max\":20,"
    "\"step\":0.01,\"default\":9.81,\"restart\":false},"
    "{\"id\":2,\"name\":\"Friction\",\"kind\":\"range\",\"unit\":\"\",\"min\":0,\"max\":1.2,\"step\":0.01,"
    "\"default\":0.6,\"restart\":false},"
    "{\"id\":3,\"name\":\"Restitution\",\"kind\":\"range\",\"unit\":\"\",\"min\":0,\"max\":0.9,\"step\":0.01,"
    "\"default\":0.1,\"restart\":false},"
    "{\"id\":4,\"name\":\"Substeps\",\"kind\":\"range\",\"unit\":\"\",\"min\":1,\"max\":8,\"step\":1,"
    "\"default\":4,\"restart\":false},"
    "{\"id\":5,\"name\":\"Iterations\",\"kind\":\"range\",\"unit\":\"\",\"min\":1,\"max\":30,\"step\":1,"
    "\"default\":8,\"restart\":false},"
    "{\"id\":6,\"name\":\"Sleeping\",\"kind\":\"toggle\",\"default\":1},"
    "{\"id\":7,\"name\":\"Joint strength\",\"kind\":\"range\",\"unit\":\"N\",\"min\":5,\"max\":2000,"
    "\"step\":1,\"default\":40,\"restart\":false},"
    "{\"id\":8,\"name\":\"Slope angle\",\"kind\":\"range\",\"unit\":\"\\u00b0\",\"min\":5,\"max\":40,"
    "\"step\":0.5,\"default\":30,\"restart\":true},"
    "{\"id\":9,\"name\":\"Contact points\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true},"
    "{\"id\":10,\"name\":\"Joint loads\",\"kind\":\"toggle\",\"default\":1,\"overlay\":true}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Drag\",\"hint\":\"Drag a box; let go to fling it\"},"
    "{\"id\":1,\"name\":\"Throw\",\"hint\":\"Drag to aim, let go to throw a box\"},"
    "{\"id\":2,\"name\":\"Cut\",\"hint\":\"Drag a line right through a box to split it in two\"},"
    "{\"id\":3,\"name\":\"Explode\",\"hint\":\"Tap to push everything nearby outwards\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Reset\"},{\"id\":1,\"name\":\"Explode\"}],"
    "\"metrics\":[{\"name\":\"Bodies\",\"unit\":\"\"},{\"name\":\"Asleep\",\"unit\":\"\"},"
    "{\"name\":\"Contact points\",\"unit\":\"\"},{\"name\":\"Joints\",\"unit\":\"\"},"
    "{\"name\":\"Total mass\",\"unit\":\"kg\"},{\"name\":\"Energy\",\"unit\":\"J\"},"
    "{\"name\":\"Momentum\",\"unit\":\"kg m/s\"},{\"name\":\"Highest corner\",\"unit\":\"m\"},"
    "{\"name\":\"tan \\u03b8 of the slope\",\"unit\":\"\"},{\"name\":\"Physics\",\"unit\":\"ms\"},"
    "{\"name\":\"Impacts\",\"unit\":\"\"}],"
    "\"charts\":["
    "{\"title\":\"Stack height\",\"x\":\"Time (s)\",\"y\":\"Height (m)\","
    "\"series\":[\"Highest corner\",\"At the start\"]},"
    "{\"title\":\"Energy\",\"x\":\"Time (s)\",\"y\":\"Energy (J)\",\"series\":[\"Kinetic + potential\"]},"
    "{\"title\":\"Dominoes down\",\"x\":\"Time (s)\",\"y\":\"Fallen\",\"series\":[\"Tilted past 45\\u00b0\"]},"
    "{\"title\":\"Joints holding\",\"x\":\"Time (s)\",\"y\":\"Joints\",\"series\":[\"Intact\"]},"
    "{\"title\":\"Slide of the \\u03bc = 0.2 box\",\"x\":\"Time (s)\",\"y\":\"Distance (m)\","
    "\"series\":[\"Measured\",\"\\u00bd g (sin \\u03b8 \\u2212 \\u03bc cos \\u03b8) t\\u00b2\"]}],"
    "\"equations\":["
    "{\"text\":\"A box on a slope slides only when tan \\u03b8 > \\u03bc\",\"metrics\":[8]},"
    "{\"text\":\"Coulomb friction at every contact point: |\\u03bb\\u209c| \\u2264 \\u03bc \\u03bb\\u2099\","
    "\"metrics\":[2]},"
    "{\"text\":\"Contact impulse: \\u03bb\\u2099 \\u2190 max(\\u03bb\\u2099 \\u2212 m\\u2099 (v\\u2099 \\u2212 "
    "v*), 0), never pulling\",\"metrics\":[2]},"
    "{\"text\":\"E = \\u03a3 \\u00bd m v\\u00b2 + \\u00bd I \\u03c9\\u00b2 + m g y\",\"metrics\":[5]},"
    "{\"text\":\"p = \\u03a3 m v, kept by every impulse pair\",\"metrics\":[6]},"
    "{\"text\":\"A joint breaks when |\\u03bb| / h > F_break\",\"metrics\":[3]},"
    "{\"text\":\"Cut: m\\u2081 + m\\u2082 = m exactly; v\\u1d62 = v + \\u03c9 \\u00d7 (c\\u1d62 \\u2212 c)\","
    "\"metrics\":[0,4]}],"
    "\"autoplay\":{\"loop_s\":9,\"keys\":["
    "{\"t\":0,\"x\":8,\"y\":6,\"b\":0},{\"t\":0.6,\"x\":8,\"y\":4.75,\"b\":0},"
    "{\"t\":0.8,\"x\":8,\"y\":4.75,\"b\":1},{\"t\":1.8,\"x\":10.5,\"y\":7,\"b\":1},"
    "{\"t\":2.4,\"x\":12.5,\"y\":6,\"b\":1},{\"t\":2.5,\"x\":12.8,\"y\":5.8,\"b\":0},"
    "{\"t\":3.4,\"x\":5.66,\"y\":1.2,\"b\":0},{\"t\":3.6,\"x\":5.66,\"y\":0.25,\"b\":0},"
    "{\"t\":3.8,\"x\":5.66,\"y\":0.25,\"b\":1},{\"t\":5,\"x\":2,\"y\":0.6,\"b\":1},"
    "{\"t\":5.2,\"x\":1.8,\"y\":0.6,\"b\":0},{\"t\":9,\"x\":8,\"y\":6,\"b\":0}]}}";

/* min, max, value, default, restart, integer. Static, so set and get work
 * before demo_init. Must match "params" in INFO. */
static DemoParam params[P_COUNT] = {
    [P_TOOL]          = { 0.0f, 3.0f, 0.0f, 0.0f, 0, 1 },
    [P_GRAVITY]       = { 0.0f, 20.0f, 9.81f, 9.81f, 0, 0 },
    [P_FRICTION]      = { 0.0f, 1.2f, 0.6f, 0.6f, 0, 0 },
    [P_RESTITUTION]   = { 0.0f, 0.9f, 0.1f, 0.1f, 0, 0 },
    [P_SUBSTEPS]      = { 1.0f, 8.0f, 4.0f, 4.0f, 0, 1 },
    [P_ITERATIONS]    = { 1.0f, 30.0f, 8.0f, 8.0f, 0, 1 },
    [P_SLEEPING]      = { 0.0f, 1.0f, 1.0f, 1.0f, 0, 1 },
    [P_STRENGTH]      = { 5.0f, 2000.0f, 40.0f, 40.0f, 0, 0 },
    [P_SLOPE]         = { 5.0f, 40.0f, 30.0f, 30.0f, 1, 0 },
    [P_SHOW_CONTACTS] = { 0.0f, 1.0f, 0.0f, 0.0f, 0, 1 },
    [P_SHOW_JOINTS]   = { 0.0f, 1.0f, 1.0f, 1.0f, 0, 1 },
};

/* ---- State ------------------------------------------------------------------------------ */

static RbWorld world; /* about 3.6 MB */

static struct {
    int              inited;
    int              scene;
    uint32_t         seed;
    DemoStepper      stepper;
    DemoPointerState ptr;
    int              tool;            /* tool in use since the press, or -1  */
    double           press_x, press_y;
    int              thrown_slot[MAX_THROWN];
    int              thrown_tag[MAX_THROWN];
    int              thrown_next;
    int              thrown_serial;
    double           h0;              /* highest corner at the start         */
    double           slope_angle;     /* rad, as built                       */
    int              slide_body;      /* the mu = 0.2 box on the slope       */
    double           slide_x0, slide_y0;
    int              slide_on;
    int              hook;            /* the wall scene's pivot body         */
    int              dirty;
} g = { .tool = -1 };

/* Chart traces, filled once per step (never from the wall clock). */
#define TRACE_CAP 1024
static float trace_a_buf[2 * TRACE_CAP], trace_b_buf[2 * TRACE_CAP], trace_e_buf[2 * TRACE_CAP];
static DemoKitTrace trace_a = { trace_a_buf, TRACE_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static DemoKitTrace trace_b = { trace_b_buf, TRACE_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static DemoKitTrace trace_e = { trace_e_buf, TRACE_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0 };

/* Layer data: static, sized for the worst case, packed with live items only. */
#define MAX_STATIC 16
static float static_buf[MAX_STATIC * (RB_MAX_VERTS - 2) * DEMO_TRI_FLOATS];
static float body_buf[RB_MAX_BODIES * (RB_MAX_VERTS - 2) * DEMO_TRI_FLOATS];
static float outline_buf[RB_MAX_BODIES * RB_MAX_VERTS * DEMO_LINE_FLOATS];
static float line_buf[8 * DEMO_LINE_FLOATS];
static float ghost_buf[2 * DEMO_TRI_FLOATS];
static float joint_buf[RB_MAX_JOINTS * DEMO_POINT_FLOATS];
static float contact_buf[2 * RB_MAX_ARBITERS * DEMO_POINT_FLOATS];
static float normal_buf[2 * RB_MAX_ARBITERS * DEMO_LINE_FLOATS];
static DemoFrame frame;

RbWorld *boxes_world(void) { return &world; }

/* ---- Bodies -------------------------------------------------------------------------------- */

static double friction_param(void) { return params[P_FRICTION].value; }
static double restitution_param(void) { return params[P_RESTITUTION].value; }

static int add_static_box(double x, double y, double hw, double hh, double angle)
{
    return rb_add_box(&world, RB_STATIC, x, y, hw, hh, angle, 0.0, STATIC_FRICTION, 0.0);
}

static int add_box(double x, double y, double hw, double hh, double angle, double density, int color, int tag)
{
    const int i = rb_add_box(&world, RB_DYNAMIC, x, y, hw, hh, angle, density, friction_param(),
                             restitution_param());
    if (i >= 0) {
        world.body[i].color = color;
        world.body[i].tag = tag;
    }
    return i;
}

static int is_slope_box(const RbBody *b) { return b->tag >= BOXES_TAG_SLOPE && b->tag < BOXES_TAG_SLOPE + 4; }
static int is_domino(const RbBody *b) { return b->tag >= BOXES_TAG_DOMINO && b->tag < BOXES_TAG_SLOPE; }

/* The room: floor, walls and ceiling. */
static void add_room(void)
{
    add_static_box(0.5 * ROOM_W, -0.5, 0.5 * ROOM_W + 1.0, 0.5, 0.0);
    add_static_box(-0.25, 0.5 * ROOM_H, 0.25, 0.5 * ROOM_H, 0.0);
    add_static_box(ROOM_W + 0.25, 0.5 * ROOM_H, 0.25, 0.5 * ROOM_H, 0.0);
    add_static_box(0.5 * ROOM_W, ROOM_H + 0.25, 0.5 * ROOM_W + 0.5, 0.25, 0.0);
}

/* A right-triangle wedge on the floor from x0 to x0 + run, high end at x0. */
static int add_wedge(double x0, double run, double height)
{
    const double xy[6] = { 0.0, 0.0, run, 0.0, 0.0, height };
    return rb_add_polygon(&world, RB_STATIC, xy, 3, x0, 0.0, 0.0, 0.0, STATIC_FRICTION, 0.0);
}

/* ---- Scenes ---------------------------------------------------------------------------------- */

static void scene_pyramid(void)
{
    static const int row_col[PYR_ROWS] = { COL_AMBER, COL_CORAL, COL_YELLOW, COL_GREEN, COL_CYAN,
                                           COL_BLUE,  COL_PINK,  COL_MINT,   COL_COPPER, COL_TEAL };
    const double h = 0.5 * PYR_BOX;
    for (int r = 0; r < PYR_ROWS; r++) {
        const int n = PYR_ROWS - r;
        for (int i = 0; i < n; i++) {
            const double x = PYR_X + ((double)i - 0.5 * (double)(n - 1)) * PYR_PITCH;
            add_box(x, h + PYR_BOX * r, h, h, 0.0, DENSITY, row_col[r], 0);
        }
    }
}

/* Three columns: 10 boxes of 0.6 m, 15 of 0.5 m and 20 of 0.4 m (8 m), each
 * box off centre by up to 1 cm at random (seeded). */
static void scene_stack(Rng *rng)
{
    static const double col_x[3] = { 3.5, 8.0, 12.5 }, half[3] = { 0.3, 0.25, 0.2 };
    static const int count[3] = { 10, 15, 20 }, col[3] = { COL_AMBER, COL_CYAN, COL_CORAL };
    for (int c = 0; c < 3; c++) {
        for (int i = 0; i < count[c]; i++) {
            const double dx = (double)rng_range(rng, -0.01f, 0.01f);
            add_box(col_x[c] + dx, half[c] * (2 * i + 1), half[c], half[c], 0.0, DENSITY, (i & 1) ? COL_SAND : col[c],
                    BOXES_TAG_STACK);
        }
    }
}

/* An octagon rolls down a ramp into 22 dominoes, each 9% taller than the last
 * (0.35 m to 2.1 m), which end on a small pile of boxes. */
static void scene_domino(void)
{
    const double run = 2.4, height = 1.8;
    add_wedge(0.0, run, height);
    const double th = atan2(height, run), ux = cos(th), uy = -sin(th), nx = sin(th), ny = cos(th);
    const double r = 0.22, apothem = r * cos(PI / 8.0);
    const double d = 0.45; /* along the incline from its top */
    const int ball = rb_add_regular(&world, RB_DYNAMIC, ux * d + nx * (apothem + 0.002),
                                    height + uy * d + ny * (apothem + 0.002), r, 8, -th, DENSITY, friction_param(),
                                    restitution_param());
    if (ball >= 0) world.body[ball].color = COL_STEEL;

    double x = 3.2, h = 0.35;
    for (int i = 0; i < 22; i++) {
        double t = h / 7.0;
        if (t < 0.05) t = 0.05;
        add_box(x, 0.5 * h, 0.5 * t, 0.5 * h, 0.0, DENSITY, (i & 1) ? COL_BLUE : COL_CYAN, BOXES_TAG_DOMINO + i);
        x += 0.5 * h;
        h *= 1.09;
    }
    /* a pile for the last one to fall on */
    const double b = 0.2;
    for (int r2 = 0; r2 < 3; r2++)
        for (int i = 0; i < 3 - r2; i++)
            add_box(14.6 + (i + 0.5 * r2) * (2 * b + 0.02), b + 2 * b * r2, b, b, 0.0, DENSITY, COL_AMBER, 0);
}

/* Bricks in running bond; every pair of bricks that share an edge is held by
 * two breakable joints near the ends of that edge. A heavy octagon on a rigid
 * rod swings into the wall. */
static void scene_wall(Rng *rng)
{
    typedef struct { double x0, x1; int body; } Brick;
    static Brick row[WALL_ROWS][WALL_COLS + 1];
    int nrow[WALL_ROWS];
    const double strength = params[P_STRENGTH].value;
    for (int r = 0; r < WALL_ROWS; r++) {
        const double y = BRICK_H * (r + 0.5);
        int n = 0;
        double x = WALL_X0;
        const int odd = r & 1;
        const int pieces = odd ? WALL_COLS + 1 : WALL_COLS;
        for (int i = 0; i < pieces; i++) {
            const double w = (odd && (i == 0 || i == pieces - 1)) ? 0.5 * BRICK_W : BRICK_W;
            const int col = rng_float(rng) < 0.5f ? COL_BRICK : COL_COPPER;
            row[r][n].x0 = x;
            row[r][n].x1 = x + w;
            row[r][n].body = add_box(x + 0.5 * w, y, 0.5 * w, 0.5 * BRICK_H, 0.0, DENSITY, col, 0);
            n++;
            x += w;
        }
        nrow[r] = n;
    }
    for (int r = 0; r < WALL_ROWS; r++) {
        const double yb = BRICK_H * r, yt = BRICK_H * (r + 1);
        for (int i = 0; i + 1 < nrow[r]; i++) { /* side by side */
            const int a = row[r][i].body, b = row[r][i + 1].body;
            if (a < 0 || b < 0) continue;
            rb_add_joint(&world, a, b, row[r][i].x1, yb + JOINT_INSET, strength);
            rb_add_joint(&world, a, b, row[r][i].x1, yt - JOINT_INSET, strength);
        }
        if (r + 1 >= WALL_ROWS) continue;
        for (int i = 0; i < nrow[r]; i++) /* one on the other */
            for (int k = 0; k < nrow[r + 1]; k++) {
                const double o0 = fmax(row[r][i].x0, row[r + 1][k].x0), o1 = fmin(row[r][i].x1, row[r + 1][k].x1);
                const int a = row[r][i].body, b = row[r + 1][k].body;
                if (o1 - o0 < 0.05 || a < 0 || b < 0) continue;
                rb_add_joint(&world, a, b, o0 + JOINT_INSET, yt, strength);
                rb_add_joint(&world, a, b, o1 - JOINT_INSET, yt, strength);
            }
    }
    /* the weight, let go from 60 degrees */
    g.hook = add_static_box(PIVOT_X, PIVOT_Y + 0.1, 0.15, 0.1, 0.0);
    const double phi = 60.0 * DEG;
    const int wt = rb_add_regular(&world, RB_DYNAMIC, PIVOT_X - ROD_LEN * sin(phi), PIVOT_Y - ROD_LEN * cos(phi),
                                  WEIGHT_R, 8, 0.0, DENSITY_WEIGHT, friction_param(), restitution_param());
    if (wt >= 0) {
        world.body[wt].color = COL_STEEL;
        world.body[wt].tag = BOXES_TAG_WEIGHT;
        rb_add_joint(&world, g.hook, wt, PIVOT_X, PIVOT_Y, 0.0);
    }
}

/* Four boxes on a slope of the set angle, their friction 0.2, 0.4, 0.6 and
 * 0.8 from the bottom; the slope's own coefficient is 1, so each box's rules. */
static void scene_slope(void)
{
    const double th = params[P_SLOPE].value * DEG;
    const double height = SLOPE_RUN * tan(th);
    add_wedge(0.0, SLOPE_RUN, height);
    g.slope_angle = th;
    const double ux = cos(th), uy = -sin(th), nx = sin(th), ny = cos(th);
    static const double from_top[4] = { 5.8, 4.2, 2.6, 1.0 };
    for (int k = 0; k < 4; k++) {
        const double d = from_top[k], lift = SLOPE_BOX + 0.001;
        const int i = rb_add_box(&world, RB_DYNAMIC, ux * d + nx * lift, height + uy * d + ny * lift, SLOPE_BOX,
                                 SLOPE_BOX, -th, DENSITY, SLOPE_MU[k], restitution_param());
        if (i < 0) continue;
        world.body[i].color = SLOPE_COL[k];
        world.body[i].tag = BOXES_TAG_SLOPE + k;
        if (k == 0) {
            g.slide_body = i;
            g.slide_x0 = world.body[i].x;
            g.slide_y0 = world.body[i].y;
            g.slide_on = 1;
        }
    }
}

static double highest_corner(void)
{
    double top = 0.0;
    for (int i = 0; i < world.body_count; i++) {
        const RbBody *b = &world.body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        for (int k = 0; k < b->n; k++) top = fmax(top, b->wy[k]);
    }
    return top;
}

static int dominoes_down(void)
{
    int n = 0;
    for (int i = 0; i < world.body_count; i++) {
        const RbBody *b = &world.body[i];
        if (b->alive && b->type == RB_DYNAMIC && is_domino(b) && b->c < 0.70710678) n++;
    }
    return n;
}

static void apply_world_params(void)
{
    world.gx = 0.0;
    world.gy = -params[P_GRAVITY].value;
    world.substeps = (int)params[P_SUBSTEPS].value;
    world.iterations = (int)params[P_ITERATIONS].value;
    world.sleeping = params[P_SLEEPING].value > 0.5f;
}

static void load_scene(void)
{
    rb_world_init(&world);
    world.dt = STEP;
    apply_world_params();
    Rng rng;
    rng_seed(&rng, g.seed);
    g.tool = -1;
    g.slide_on = 0;
    g.slide_body = -1;
    g.hook = -1;
    g.thrown_next = 0;
    for (int k = 0; k < MAX_THROWN; k++) g.thrown_slot[k] = -1;
    add_room();
    switch (g.scene) {
    case SCENE_PYRAMID: scene_pyramid(); break;
    case SCENE_STACK: scene_stack(&rng); break;
    case SCENE_DOMINO: scene_domino(); break;
    case SCENE_WALL: scene_wall(&rng); break;
    default: scene_slope(); break;
    }
    g.h0 = highest_corner();
    demo_kit_trace_reset(&trace_a);
    demo_kit_trace_reset(&trace_b);
    demo_kit_trace_reset(&trace_e);
}

/* ---- Charts ---------------------------------------------------------------------------------- */

static void record(void)
{
    const float t = (float)world.sim_time;
    demo_kit_trace_push(&trace_e, t, (float)rb_energy(&world));
    switch (g.scene) {
    case SCENE_PYRAMID:
    case SCENE_STACK:
        demo_kit_trace_push(&trace_a, t, (float)highest_corner());
        demo_kit_trace_push(&trace_b, t, (float)g.h0);
        break;
    case SCENE_DOMINO: demo_kit_trace_push(&trace_a, t, (float)dominoes_down()); break;
    case SCENE_WALL: demo_kit_trace_push(&trace_a, t, (float)world.joints_alive); break;
    default: {
        if (!g.slide_on) break;
        const RbBody *b = g.slide_body >= 0 ? &world.body[g.slide_body] : NULL;
        const int held = world.drag.active && world.drag.body == g.slide_body;
        /* until the box reaches the foot of the slope, or is cut, held or gone */
        if (!b || !b->alive || b->tag != BOXES_TAG_SLOPE || held || b->x > SLOPE_RUN - 0.4) {
            g.slide_on = 0;
            break;
        }
        const double th = g.slope_angle, ux = cos(th), uy = -sin(th);
        const double s = (b->x - g.slide_x0) * ux + (b->y - g.slide_y0) * uy;
        double a = -world.gy * (sin(th) - SLOPE_MU[0] * cos(th));
        if (a < 0.0) a = 0.0;
        demo_kit_trace_push(&trace_a, t, (float)s);
        demo_kit_trace_push(&trace_b, t, (float)(0.5 * a * world.sim_time * world.sim_time));
        break;
    }
    }
}

static void pack_charts(DemoFrame *f)
{
    f->chart_count = 0;
    DemoChart *c;
    switch (g.scene) {
    case SCENE_PYRAMID:
    case SCENE_STACK:
        c = demo_kit_chart(f, C_HEIGHT, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, trace_a.xy, trace_a.count);
        demo_kit_chart_series(c, trace_b.xy, trace_b.count);
        break;
    case SCENE_DOMINO:
        c = demo_kit_chart(f, C_FALLEN, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, trace_a.xy, trace_a.count);
        break;
    case SCENE_WALL:
        c = demo_kit_chart(f, C_JOINTS, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, trace_a.xy, trace_a.count);
        break;
    default:
        c = demo_kit_chart(f, C_SLIDE, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, trace_a.xy, trace_a.count);
        demo_kit_chart_series(c, trace_b.xy, trace_b.count);
        break;
    }
    c = demo_kit_chart(f, C_ENERGY, 0.0f, 0.0f, 0.0f, 0.0f);
    demo_kit_chart_series(c, trace_e.xy, trace_e.count);
}

/* ---- Tools (IF-1, IF-2) ---------------------------------------------------------------------- */

/* Tools see the pointer clamped to the room, so nothing is made outside it. */
static double clamp_x(double x) { return fmin(fmax(x, 0.0), ROOM_W); }
static double clamp_y(double y) { return fmin(fmax(y, 0.0), ROOM_H); }

static void throw_box(double x, double y)
{
    double vx = (x - g.press_x) * THROW_GAIN, vy = (y - g.press_y) * THROW_GAIN;
    const double v = sqrt(vx * vx + vy * vy);
    if (v > THROW_MAX) {
        vx *= THROW_MAX / v;
        vy *= THROW_MAX / v;
    }
    /* the oldest thrown box goes, if it is still the one we threw */
    const int old = g.thrown_slot[g.thrown_next];
    if (old >= 0 && old < world.body_count && world.body[old].alive && world.body[old].tag == g.thrown_tag[g.thrown_next])
        rb_remove_body(&world, old);
    g.thrown_slot[g.thrown_next] = -1;
    const double r = THROW_HALF + 0.01;
    const double sx = fmin(fmax(g.press_x, r), ROOM_W - r), sy = fmin(fmax(g.press_y, r), ROOM_H - r);
    const int tag = BOXES_TAG_THROWN + (g.thrown_serial++ % 1000000);
    const int id = add_box(sx, sy, THROW_HALF, THROW_HALF, 0.0, DENSITY_THROWN, COL_PINK, tag);
    if (id < 0) return;
    world.body[id].vx = vx;
    world.body[id].vy = vy;
    g.thrown_slot[g.thrown_next] = id;
    g.thrown_tag[g.thrown_next] = tag;
    g.thrown_next = (g.thrown_next + 1) % MAX_THROWN;
}

static void begin_tool(int tool, double x, double y)
{
    g.tool = -1;
    switch (tool) {
    case TOOL_DRAG: {
        const int id = rb_pick(&world, x, y, PICK_REACH);
        if (id < 0) return;
        rb_drag_begin(&world, id, x, y);
        break;
    }
    case TOOL_EXPLODE:
        rb_explode(&world, x, y, EXPLODE_RADIUS, EXPLODE_SPEED);
        return; /* one-off: nothing to follow */
    default:
        g.press_x = x;
        g.press_y = y;
        break;
    }
    g.tool = tool;
}

static void end_tool(double x, double y)
{
    switch (g.tool) {
    case TOOL_THROW: throw_box(x, y); break;
    case TOOL_CUT: rb_cut_segment(&world, g.press_x, g.press_y, x, y, MAX_CUTS); break;
    case TOOL_DRAG: rb_drag_end(&world); break;
    default: break;
    }
    g.tool = -1;
}

static void apply_tools(void)
{
    DemoPointerState *p = &g.ptr;
    const double x = clamp_x(p->x), y = clamp_y(p->y);
    if (p->pressed) {
        /* A release and a new press between two calls: finish the old stroke first. */
        if (g.tool >= 0) end_tool(x, y);
        const int tool = p->press_buttons == DEMO_BUTTON_SECONDARY ? TOOL_DRAG : (int)params[P_TOOL].value;
        begin_tool(tool, clamp_x(p->press_x), clamp_y(p->press_y));
        g.dirty = 1;
    }
    if (g.tool == TOOL_DRAG && (p->down || p->released)) rb_drag_move(&world, x, y);
    if (p->released && !p->down && g.tool >= 0) {
        end_tool(x, y);
        g.dirty = 1;
    }
    /* the engine drops a drag when its body is cut or removed */
    if (g.tool == TOOL_DRAG && !world.drag.active) g.tool = -1;
    demo_kit_pointer_consume(p);
}

static void cancel_tool(void)
{
    if (g.tool == TOOL_DRAG) rb_drag_end(&world);
    g.tool = -1;
}

/* ---- Stepping -------------------------------------------------------------------------------- */

static void step_once(void *ctx)
{
    (void)ctx;
    rb_step(&world);
    record();
}

static void explode_middle(void)
{
    double sx = 0.0, sy = 0.0, m = 0.0;
    for (int i = 0; i < world.body_count; i++) {
        const RbBody *b = &world.body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        sx += b->m * b->x;
        sy += b->m * b->y;
        m += b->m;
    }
    const double x = m > 0.0 ? sx / m : 0.5 * ROOM_W, y = m > 0.0 ? sy / m : 1.0;
    rb_explode(&world, x, fmax(y - 0.5, 0.05), EXPLODE_RADIUS * 1.6, EXPLODE_SPEED);
}

/* ---- The nine functions ---------------------------------------------------------------------- */

int demo_abi(void) { return DEMO_ABI; }

const char *demo_info(void) { return INFO; }

int demo_init(uint32_t seed, int scene)
{
    if (scene < 0 || scene >= SCENE_COUNT) return 0;
    g.seed = seed;
    g.scene = scene;
    demo_kit_stepper_reset(&g.stepper, STEP);
    demo_kit_pointer_consume(&g.ptr); /* a press from before the reset is stale */
    load_scene();
    g.inited = 1;
    g.dirty = 1;
    return 1;
}

float demo_advance(float seconds, float budget_ms)
{
    if (!g.inited) return 0.0f;
    apply_tools();
    const float done = demo_kit_advance(&g.stepper, seconds, budget_ms, step_once, NULL);
    if (g.stepper.last_steps > 0) g.dirty = 1;
    return done;
}

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id != 0) return; /* one tool at a time: the mouse or first finger */
    demo_kit_pointer(&g.ptr, x, y, buttons);
    g.dirty = 1;
}

void demo_set_param(int id, float value)
{
    if (!demo_kit_param_set(params, P_COUNT, id, value)) return; /* also rejects bad ids */
    g.dirty = 1;
    if (!g.inited || params[id].restart) return; /* kept for the next demo_init */
    switch (id) {
    case P_TOOL: cancel_tool(); break;
    case P_GRAVITY:
    case P_SUBSTEPS:
    case P_ITERATIONS:
    case P_SLEEPING:
        apply_world_params();
        rb_wake_all(&world);
        break;
    case P_FRICTION:
    case P_RESTITUTION:
        for (int i = 0; i < world.body_count; i++) {
            RbBody *b = &world.body[i];
            if (!b->alive || b->type != RB_DYNAMIC) continue;
            if (id == P_RESTITUTION) b->restitution = restitution_param();
            else if (!is_slope_box(b)) b->friction = friction_param();
        }
        rb_wake_all(&world);
        break;
    case P_STRENGTH:
        for (int k = 0; k < world.joint_count; k++) {
            RbJoint *j = &world.joint[k];
            if (j->alive && j->break_force > 0.0) j->break_force = params[P_STRENGTH].value;
        }
        rb_wake_all(&world); /* a sleeping wall must feel a weaker joint now */
        break;
    default: break;
    }
}

float demo_get_param(int id) { return demo_kit_param_get(params, P_COUNT, id); }

void demo_action(int id)
{
    if (!g.inited) return;
    if (id == A_RESET) load_scene();
    else if (id == A_EXPLODE) explode_middle();
    else return;
    g.dirty = 1;
}

/* ---- Frame ----------------------------------------------------------------------------------- */

static float *put_line(float *o, double xa, double ya, double xb, double yb, float width, float value, int style)
{
    o[0] = (float)xa;
    o[1] = (float)ya;
    o[2] = (float)xb;
    o[3] = (float)yb;
    o[4] = width;
    o[5] = value;
    o[6] = (float)style;
    return o + DEMO_LINE_FLOATS;
}

static float *put_point(float *o, double x, double y, float radius, float value, int style)
{
    o[0] = (float)x;
    o[1] = (float)y;
    o[2] = radius;
    o[3] = 0.0f;
    o[4] = value;
    o[5] = (float)style;
    return o + DEMO_POINT_FLOATS;
}

static float *put_corner(float *o, double x, double y, float value, int style)
{
    o[0] = (float)x;
    o[1] = (float)y;
    o[2] = value;
    o[3] = (float)style;
    return o + 4;
}

/* The pose a body is drawn at: blended between the last two steps (TIME-4). */
static void draw_pose(const RbBody *b, double t, double *x, double *y, double *c, double *s)
{
    if (b->type != RB_DYNAMIC || (b->px == b->x && b->py == b->y && b->pa == b->a)) {
        *x = b->x;
        *y = b->y;
        *c = b->c;
        *s = b->s;
        return;
    }
    *x = b->px + (b->x - b->px) * t;
    *y = b->py + (b->y - b->py) * t;
    const double a = b->pa + (b->a - b->pa) * t;
    *c = cos(a);
    *s = sin(a);
}

static void to_world(double x, double y, double c, double s, double lx, double ly, double *wx, double *wy)
{
    *wx = x + c * lx - s * ly;
    *wy = y + s * lx + c * ly;
}

static void pack_layers(DemoFrame *f)
{
    const double t = demo_kit_alpha(&g.stepper);
    const int dragged = world.drag.active ? world.drag.body : -1;
    float *so = static_buf, *bo = body_buf, *oo = outline_buf;
    int ns = 0, nb = 0, no = 0, nstatic = 0;

    for (int i = 0; i < world.body_count; i++) {
        const RbBody *b = &world.body[i];
        if (!b->alive) continue;
        double x, y, c, s, vx[RB_MAX_VERTS], vy[RB_MAX_VERTS];
        draw_pose(b, t, &x, &y, &c, &s);
        for (int k = 0; k < b->n; k++) to_world(x, y, c, s, b->lx[k], b->ly[k], &vx[k], &vy[k]);
        const int stat = b->type == RB_STATIC;
        if (stat && nstatic >= MAX_STATIC) continue;
        if (stat) nstatic++;
        const float value = stat ? STATIC_VALUE : (float)b->color / 15.0f;
        const int style = stat ? DEMO_STYLE_NORMAL
                               : i == dragged ? DEMO_STYLE_SELECTED : b->asleep ? DEMO_STYLE_STATIC : DEMO_STYLE_NORMAL;
        for (int k = 1; k + 1 < b->n; k++) {
            float *o = stat ? so : bo;
            o = put_corner(o, vx[0], vy[0], value, style);
            o = put_corner(o, vx[k], vy[k], value, style);
            o = put_corner(o, vx[k + 1], vy[k + 1], value, style);
            if (stat) {
                so = o;
                ns++;
            } else {
                bo = o;
                nb++;
            }
        }
        for (int k = 0; k < b->n; k++) {
            const int k2 = (k + 1) % b->n;
            oo = put_line(oo, vx[k], vy[k], vx[k2], vy[k2], OUTLINE_W, stat ? STATIC_EDGE : EDGE_VALUE,
                          DEMO_STYLE_NORMAL);
            no++;
        }
    }

    /* rods (unbreakable joints to a static body), the drag spring, tool guides */
    float *lo = line_buf;
    int nl = 0;
    for (int k = 0; k < world.joint_count && nl < 4; k++) {
        const RbJoint *j = &world.joint[k];
        if (!j->alive || j->break_force > 0.0) continue;
        const RbBody *A = &world.body[j->a], *B = &world.body[j->b];
        double ax, ay, ac, as, bx, by, bc, bs, px, py;
        draw_pose(A, t, &ax, &ay, &ac, &as);
        draw_pose(B, t, &bx, &by, &bc, &bs);
        to_world(ax, ay, ac, as, j->lax, j->lay, &px, &py);
        lo = put_line(lo, px, py, bx, by, 0.05f, 0.75f, DEMO_STYLE_NORMAL);
        nl++;
    }
    if (dragged >= 0) {
        const RbBody *b = &world.body[dragged];
        double x, y, c, s, px, py;
        draw_pose(b, t, &x, &y, &c, &s);
        to_world(x, y, c, s, world.drag.lx, world.drag.ly, &px, &py);
        lo = put_line(lo, px, py, world.drag.tx, world.drag.ty, LINE_W, 0.9f, DEMO_STYLE_DASHED);
        nl++;
    }
    int nghost = 0;
    if (g.tool == TOOL_CUT || g.tool == TOOL_THROW) {
        const double x = clamp_x(g.ptr.x), y = clamp_y(g.ptr.y);
        lo = put_line(lo, g.press_x, g.press_y, x, y, LINE_W, 0.95f, DEMO_STYLE_DASHED);
        nl++;
        if (g.tool == TOOL_THROW) {
            const double h = THROW_HALF, cx = g.press_x, cy = g.press_y;
            const float v = (float)COL_PINK / 15.0f;
            float *o = ghost_buf;
            o = put_corner(o, cx - h, cy - h, v, DEMO_STYLE_GHOST);
            o = put_corner(o, cx + h, cy - h, v, DEMO_STYLE_GHOST);
            o = put_corner(o, cx + h, cy + h, v, DEMO_STYLE_GHOST);
            o = put_corner(o, cx - h, cy - h, v, DEMO_STYLE_GHOST);
            o = put_corner(o, cx + h, cy + h, v, DEMO_STYLE_GHOST);
            put_corner(o, cx - h, cy + h, v, DEMO_STYLE_GHOST);
            nghost = 2;
        }
    }

    /* joints, coloured by load over strength (unbreakable ones read 0) */
    int nj = 0;
    if (params[P_SHOW_JOINTS].value > 0.5f) {
        float *jo = joint_buf;
        for (int k = 0; k < world.joint_count; k++) {
            const RbJoint *j = &world.joint[k];
            if (!j->alive) continue;
            const RbBody *B = &world.body[j->b];
            double x, y, c, s, px, py;
            draw_pose(B, t, &x, &y, &c, &s);
            to_world(x, y, c, s, j->lbx, j->lby, &px, &py);
            double v = j->break_force > 0.0 ? j->load / j->break_force : 0.0;
            v = v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
            jo = put_point(jo, px, py, JOINT_R, (float)v, DEMO_STYLE_NORMAL);
            nj++;
        }
    }

    /* contact points and normals, by force (the last substep's impulse) */
    int nc = 0;
    if (params[P_SHOW_CONTACTS].value > 0.5f) {
        int na;
        const RbArbiter *list = rb_arbiters(&world, &na);
        const double h = world.dt / (world.substeps > 0 ? world.substeps : 1);
        float *co = contact_buf, *no2 = normal_buf;
        for (int k = 0; k < na && nc < 2 * RB_MAX_ARBITERS; k++) {
            const RbArbiter *r = &list[k];
            for (int q = 0; q < r->count; q++) {
                const RbContact *ct = &r->c[q];
                if (ct->sep > RB_LINEAR_SLOP) continue; /* speculative only: not touching */
                double v = sqrt(fmax(ct->pn, 0.0) / h / 20.0);
                v = 0.35 + 0.65 * (v > 1.0 ? 1.0 : v);
                co = put_point(co, ct->x, ct->y, CONTACT_R, (float)v, DEMO_STYLE_NORMAL);
                no2 = put_line(no2, ct->x, ct->y, ct->x + NORMAL_LEN * r->nx, ct->y + NORMAL_LEN * r->ny, 0.015f,
                               (float)v, DEMO_STYLE_NORMAL);
                nc++;
            }
        }
    }

    DemoLayer *L = f->layers;
    demo_kit_layer(&L[L_STATIC], DEMO_TRIANGLES, ns, static_buf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_BODIES], DEMO_TRIANGLES, nb, body_buf, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&L[L_OUTLINES], DEMO_LINES, no, outline_buf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_LINES], DEMO_LINES, nl, line_buf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&L[L_GHOST], DEMO_TRIANGLES, nghost, ghost_buf, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&L[L_JOINTS], DEMO_POINTS, nj, joint_buf, DEMO_PAL_STRESS, 0);
    demo_kit_layer(&L[L_CONTACTS], DEMO_POINTS, nc, contact_buf, DEMO_PAL_HEAT, 0);
    demo_kit_layer(&L[L_NORMALS], DEMO_LINES, nc, normal_buf, DEMO_PAL_HEAT, 0);
    f->layer_count = L_COUNT;
}

const DemoFrame *demo_frame(void)
{
    DemoFrame *f = &frame;
    f->metric_count = M_COUNT;
    f->view[0] = VIEW_X0;
    f->view[1] = VIEW_Y0;
    f->view[2] = VIEW_X1;
    f->view[3] = VIEW_Y1;
    if (!g.inited) { /* before demo_init: an empty picture of the room */
        f->changed = 0;
        f->layer_count = 0;
        f->chart_count = 0;
        return f;
    }
    double px, py;
    rb_momentum(&world, &px, &py);
    f->sim_time = (float)g.stepper.sim_time;
    f->metrics[M_BODIES] = (float)rb_dynamic_count(&world);
    f->metrics[M_ASLEEP] = (float)rb_asleep_count(&world);
    f->metrics[M_CONTACTS] = (float)rb_contact_points(&world);
    f->metrics[M_JOINTS] = (float)world.joints_alive;
    f->metrics[M_MASS] = (float)rb_total_mass(&world);
    f->metrics[M_ENERGY] = (float)rb_energy(&world);
    f->metrics[M_MOMENTUM] = (float)sqrt(px * px + py * py);
    f->metrics[M_HEIGHT] = (float)highest_corner();
    f->metrics[M_TAN] = (float)tan(params[P_SLOPE].value * DEG);
    f->metrics[M_PHYSICS] = g.stepper.last_ms;
    /* Impacts: a running count since the scene was built (rb_world_init clears it) of pairs
     * that met at RB_IMPACT_SPEED or faster, for the page's optional click sound
     * (web/js/sound.js plays the rise from one frame to the next). Exact as a float up to
     * 2^24, then it starts again from 0, which the page reads as a new count. */
    f->metrics[M_IMPACTS] = (float)(world.impacts & 0xFFFFFFu);

    f->changed = g.dirty;
    if (g.dirty) { /* otherwise the layers and charts from last time still hold */
        pack_layers(f);
        pack_charts(f);
        g.dirty = 0;
    }
    return f;
}
