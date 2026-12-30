/* demo.c: the pendulum demo, adapting the physics in pendulum.c to the
 * interface in shared/demo.h (SPEC 5, 10.1).
 *
 * This is the first end-to-end demo (SPEC SKL-3), so it is written as the
 * pattern for the others:
 *   - all state is static and nothing is allocated (MEM-2);
 *   - parameters live in a demo_kit table, so demo_set_param and
 *     demo_get_param work before demo_init, and "restart" parameters wait for
 *     the next demo_init;
 *   - demo_advance first applies pointer input once (IF-2), then runs whole
 *     fixed steps through demo_kit_advance (TIME-1..3);
 *   - demo_frame packs only live items (IF-3), and reports changed = 0 when
 *     nothing has moved since the last frame.
 * The steps are much shorter than 1/60 s, so no blending is needed (TIME-4).
 */
#include <math.h>
#include <stdint.h>

#include "demo.h"
#include "demo_kit.h"
#include "pendulum.h"

#define PI  3.14159265358979323846
#define DEG (PI / 180.0)

/* Fixed steps (SPEC 10.1). At 1/960 s RK4's energy error stays far below the
 * 0.01% target; the many-copies scene uses 1/480 s so that 2,000 copies fit in
 * the frame budget. */
#define DT_ONE  (1.0 / 960.0)
#define DT_MANY (1.0 / 480.0)

#define MAX_COPIES 2000
#define TRAIL_LEN  720   /* samples in the ring buffer: 3 s ...            */
#define TRAIL_RATE 240.0 /* ... at 240 samples per simulated second         */

#define START_SINGLE_DEG 90.0  /* the release angle of the period check     */
#define START_DOUBLE_DEG 120.0 /* the release angle of the energy check     */

/* Sizes in metres (world units). */
#define VIEW_MARGIN   1.1
#define BOB_RADIUS    0.07  /* for 1 kg; grows with the cube root of mass   */
#define COPY_RADIUS   0.04
#define ROD_WIDTH     0.03f
#define COPY_WIDTH    0.012f
#define TRAIL_WIDTH   0.02f
#define PIVOT_RADIUS  0.035f
#define PICK_FRACTION 0.15  /* grab radius as a share of the full reach     */
#define PICK_MIN      0.12

enum { SCENE_SINGLE, SCENE_DOUBLE, SCENE_MANY, SCENE_COUNT };
enum { P_L1, P_L2, P_M1, P_M2, P_GRAVITY, P_DAMPING, P_SPREAD, P_COPIES, P_COUNT };
enum { A_CLEAR_TRAIL, A_STOP, A_COUNT };
enum { M_ENERGY, M_COPIES, M_PHYSICS, M_COUNT };
enum { DRAG_NONE = -1, DRAG_UPPER = 0, DRAG_LOWER = 1 };

/* Must match the "params" list in INFO below, entry for entry. */
static DemoParam params[P_COUNT] = {
    /*              min     max      value    default  restart integer */
    [P_L1]      = { 0.3f,   1.5f,    1.0f,    1.0f,    0,      0 },
    [P_L2]      = { 0.3f,   1.5f,    1.0f,    1.0f,    0,      0 },
    [P_M1]      = { 0.1f,   5.0f,    1.0f,    1.0f,    0,      0 },
    [P_M2]      = { 0.1f,   5.0f,    1.0f,    1.0f,    0,      0 },
    [P_GRAVITY] = { 1.0f,   25.0f,   9.81f,   9.81f,   0,      0 },
    [P_DAMPING] = { 0.0f,   2.0f,    0.0f,    0.0f,    0,      0 },
    [P_SPREAD]  = { 1e-4f,  1.0f,    1e-3f,   1e-3f,   1,      0 }, /* degrees, all copies */
    [P_COPIES]  = { 2.0f,   2000.0f, 500.0f,  500.0f,  1,      1 },
};

static const char INFO[] =
    "{\"abi\":2,\"id\":\"pendulum\",\"name\":\"Pendulums\","
    "\"summary\":\"A double pendulum drawing a glowing trail, and hundreds of copies that start "
    "together and then scatter.\","
    "\"hint\":\"Drag a bob to choose where it starts\","
    "\"about\":\"Point masses on rigid, massless rods hang from a fixed pivot. Their equations of "
    "motion come from the Lagrangian; the angles and angular speeds are kept in double precision "
    "and stepped with the classical fourth-order Runge-Kutta method 960 times a second (480 in the "
    "many-copies scene). With no damping the total energy should stay constant, and the test "
    "measures how far it drifts in 60 seconds. The many-copies scene starts hundreds of double "
    "pendulums a tiny angle apart: they move as one, then scatter, because the motion is chaotic. "
    "For the same reason a browser run and a native run part ways after some seconds, although "
    "both are accurate.\","
    "\"world\":{\"x0\":-2.2,\"y0\":-2.2,\"x1\":2.2,\"y1\":2.2},"
    "\"scenes\":[{\"id\":0,\"name\":\"Single pendulum\"},{\"id\":1,\"name\":\"Double pendulum\"},"
    "{\"id\":2,\"name\":\"Many double pendulums\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Upper length\",\"kind\":\"range\",\"unit\":\"m\",\"min\":0.3,\"max\":1.5,"
    "\"step\":0.01,\"default\":1,\"restart\":false},"
    "{\"id\":1,\"name\":\"Lower length\",\"kind\":\"range\",\"unit\":\"m\",\"min\":0.3,\"max\":1.5,"
    "\"step\":0.01,\"default\":1,\"restart\":false},"
    "{\"id\":2,\"name\":\"Upper mass\",\"kind\":\"range\",\"unit\":\"kg\",\"min\":0.1,\"max\":5,"
    "\"step\":0.1,\"default\":1,\"restart\":false},"
    "{\"id\":3,\"name\":\"Lower mass\",\"kind\":\"range\",\"unit\":\"kg\",\"min\":0.1,\"max\":5,"
    "\"step\":0.1,\"default\":1,\"restart\":false},"
    "{\"id\":4,\"name\":\"Gravity\",\"kind\":\"range\",\"unit\":\"m/s\\u00b2\",\"min\":1,\"max\":25,"
    "\"step\":0.01,\"default\":9.81,\"restart\":false},"
    "{\"id\":5,\"name\":\"Damping\",\"kind\":\"range\",\"unit\":\"1/s\",\"min\":0,\"max\":2,"
    "\"step\":0.01,\"default\":0,\"restart\":false},"
    "{\"id\":6,\"name\":\"Starting difference\",\"kind\":\"range\",\"unit\":\"\\u00b0\","
    "\"min\":0.0001,\"max\":1,\"step\":0.0001,\"default\":0.001,\"restart\":true},"
    "{\"id\":7,\"name\":\"Copies\",\"kind\":\"range\",\"unit\":\"\",\"min\":2,\"max\":2000,"
    "\"step\":1,\"default\":500,\"restart\":true}],"
    "\"tool_param\":-1,\"tools\":[],"
    "\"actions\":[{\"id\":0,\"name\":\"Clear trail\"},{\"id\":1,\"name\":\"Stop\"}],"
    "\"metrics\":[{\"name\":\"Energy change\",\"unit\":\"%\"},{\"name\":\"Copies\",\"unit\":\"\"},"
    "{\"name\":\"Physics\",\"unit\":\"ms\"}]}";

static struct {
    int        scene;  /* -1 until the first demo_init                       */
    int        copies; /* live pendulums: 1, or the copies parameter         */
    PendParams pp;     /* the parameter table, in the physics' units         */
    PendState  s[MAX_COPIES];
    double     base_th1, base_th2; /* release angles; copy i adds offset(i) to th1 */
    double     spread;             /* rad between the first and last copy    */
    double     e0;                 /* energy of copy 0 at release, J         */

    DemoStepper      stepper;
    DemoPointerState ptr;
    int              drag;      /* DRAG_NONE, DRAG_UPPER or DRAG_LOWER       */
    int              drag_copy; /* the copy whose bob was grabbed            */

    float trail[TRAIL_LEN][2]; /* positions of the last bob, a ring buffer   */
    int   trail_head;          /* next slot to write                         */
    int   trail_count;
    int   trail_every;         /* steps between samples                      */
    int   trail_tick;

    int       dirty; /* something moved since the last demo_frame            */
    DemoFrame frame;
} g = { .scene = -1, .drag = DRAG_NONE };

/* Layer data. Static, sized for the worst case, packed with live items only. */
static float trail_buf[TRAIL_LEN * DEMO_LINE_FLOATS];
static float rod_buf[2 * MAX_COPIES * DEMO_LINE_FLOATS];
static float bob_buf[2 * MAX_COPIES * DEMO_POINT_FLOATS];
static float pivot_buf[DEMO_POINT_FLOATS];

/* ---- Helpers ------------------------------------------------------------ */

static double reach(void)
{
    return g.pp.arms == 1 ? g.pp.l1 : g.pp.l1 + g.pp.l2;
}

/* Start offset of copy i: copies are spread evenly over `spread`, centred on
 * the base angle, so the middle copy is the one that was asked for. */
static double copy_offset(int i)
{
    if (g.copies < 2) return 0.0;
    return g.spread * ((double)i / (double)(g.copies - 1) - 0.5);
}

static void trail_clear(void)
{
    g.trail_head = 0;
    g.trail_count = 0;
    g.trail_tick = 0;
}

static void trail_push(void)
{
    double b[4];
    pend_bobs(&g.pp, &g.s[0], b);
    g.trail[g.trail_head][0] = (float)b[2];
    g.trail[g.trail_head][1] = (float)b[3];
    g.trail_head = (g.trail_head + 1) % TRAIL_LEN;
    if (g.trail_count < TRAIL_LEN) g.trail_count++;
}

/* Copy the live parameters into the physics. A change of length, mass or
 * gravity changes the energy of the same state, so the energy reference moves
 * with it: the metric shows what the integrator and damping did, never a
 * slider. */
static void load_params(void)
{
    PendParams np;
    np.l1 = params[P_L1].value;
    np.l2 = params[P_L2].value;
    np.m1 = params[P_M1].value;
    np.m2 = params[P_M2].value;
    np.g = params[P_GRAVITY].value;
    np.damping = params[P_DAMPING].value;
    np.arms = g.scene == SCENE_SINGLE ? 1 : 2;
    const int energy_changed = np.l1 != g.pp.l1 || np.l2 != g.pp.l2 || np.m1 != g.pp.m1 ||
                               np.m2 != g.pp.m2 || np.g != g.pp.g || np.arms != g.pp.arms;
    g.pp = np;
    if (energy_changed) g.e0 = pend_energy(&g.pp, &g.s[0]);
}

/* Put every copy at the base angles plus its offset, at rest. */
static void release_from_base(void)
{
    for (int i = 0; i < g.copies; i++) {
        g.s[i].th1 = g.base_th1 + copy_offset(i);
        g.s[i].th2 = g.pp.arms == 2 ? g.base_th2 : 0.0;
        g.s[i].w1 = 0.0;
        g.s[i].w2 = 0.0;
    }
    g.e0 = pend_energy(&g.pp, &g.s[0]);
    trail_clear();
    g.dirty = 1;
}

/* One fixed step of every copy; demo_kit_advance calls it. */
static void step_once(void *ctx)
{
    (void)ctx;
    const double h = g.stepper.dt;
    for (int i = 0; i < g.copies; i++) pend_step_rk4(&g.pp, &g.s[i], h);
    if (g.scene != SCENE_MANY && ++g.trail_tick >= g.trail_every) {
        g.trail_tick = 0;
        trail_push();
    }
}

/* ---- Dragging a bob ------------------------------------------------------ */

/* The bob nearest to (x, y) within grabbing distance, over every live copy. */
static int pick(float x, float y, int *copy)
{
    double r = PICK_FRACTION * reach();
    if (r < PICK_MIN) r = PICK_MIN;
    double best = r * r;
    int found = DRAG_NONE;
    for (int i = 0; i < g.copies; i++) {
        double b[4];
        pend_bobs(&g.pp, &g.s[i], b);
        for (int k = 0; k < g.pp.arms; k++) {
            double dx = b[2 * k] - x, dy = b[2 * k + 1] - y;
            double d2 = dx * dx + dy * dy;
            if (d2 < best) {
                best = d2;
                found = k == 0 ? DRAG_UPPER : DRAG_LOWER;
                *copy = i;
            }
        }
    }
    return found;
}

static void drag_start(float x, float y)
{
    int copy = 0;
    int which = pick(x, y, &copy);
    if (which == DRAG_NONE) return;
    g.drag = which;
    g.drag_copy = copy;
    /* The grabbed copy's angles become the base; drag_to then moves one of
     * them to the pointer and gathers every copy there. The base excludes
     * the copy's own offset, which release_from_base adds back: otherwise
     * every grab of a lower bob would shift all upper arms by offset(copy). */
    g.base_th1 = g.s[copy].th1 - copy_offset(copy);
    g.base_th2 = g.s[copy].th2;
}

/* Turn the held bob towards the pointer, everything at rest. The physics does
 * not run while a bob is held (demo_advance), so letting go releases it from
 * rest at exactly the angle shown. */
static void drag_to(float x, float y)
{
    if (g.drag == DRAG_UPPER) {
        g.base_th1 = atan2((double)x, -(double)y);
    } else {
        /* Names avoid x1/y1: POSIX math.h may declare Bessel functions y0, y1. */
        double ux = g.pp.l1 * sin(g.base_th1), uy = -g.pp.l1 * cos(g.base_th1);
        g.base_th2 = atan2((double)x - ux, -((double)y - uy));
    }
    release_from_base();
}

static void drag_end(void)
{
    g.drag = DRAG_NONE;
    release_from_base(); /* fresh energy reference and trail */
}

/* Pointer input, applied once per demo_advance (IF-2). The flags in the
 * pointer state cover every event since the last call, so a press and release
 * that both came between two frames still count. */
static void apply_input(void)
{
    DemoPointerState *p = &g.ptr;
    if (g.drag != DRAG_NONE && p->released) {
        if (!p->down) drag_to(p->x, p->y); /* the latest event is the release */
        drag_end();
    }
    if (p->pressed && g.drag == DRAG_NONE) drag_start(p->press_x, p->press_y);
    if (g.drag != DRAG_NONE) {
        drag_to(p->x, p->y);
        if (!p->down) drag_end();
    }
    demo_kit_pointer_consume(p);
}

/* ---- Packing the frame ---------------------------------------------------- */

static float *put_line(float *o, double xa, double ya, double xb, double yb, float width,
                       float value, int style)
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

static float *put_point(float *o, double x, double y, double radius, float value, int style)
{
    o[0] = (float)x;
    o[1] = (float)y;
    o[2] = (float)radius;
    o[3] = 0.0f;
    o[4] = value;
    o[5] = (float)style;
    return o + DEMO_POINT_FLOATS;
}

/* The trail, oldest segment first, ending at the bob's current position so it
 * never lags behind the bob. Brightness falls with age; the layer is additive,
 * so a segment that reaches value 0 (black in the heat palette) vanishes. */
static int pack_trail(void)
{
    double b[4];
    pend_bobs(&g.pp, &g.s[0], b);
    const int n = g.trail_count; /* segments: n - 1 between samples, 1 to the bob */
    int idx = (g.trail_head - n + TRAIL_LEN) % TRAIL_LEN;
    float *o = trail_buf;
    for (int k = 0; k < n; k++) {
        const float *a = g.trail[idx];
        idx = (idx + 1) % TRAIL_LEN;
        double xb = k + 1 < n ? g.trail[idx][0] : b[2];
        double yb = k + 1 < n ? g.trail[idx][1] : b[3];
        double age = (double)(n - 1 - k) / TRAIL_LEN; /* 0 newest .. 1 oldest */
        double fade = 1.0 - age;
        o = put_line(o, a[0], a[1], xb, yb, TRAIL_WIDTH, (float)(0.95 * fade * fade),
                     DEMO_STYLE_NORMAL);
    }
    return n;
}

static void pack_layers(DemoFrame *f)
{
    const int many = g.scene == SCENE_MANY;
    const int arms = g.pp.arms;
    int nl = 0;

    if (!many && g.drag == DRAG_NONE && g.trail_count > 0) {
        int n = pack_trail();
        demo_kit_layer(&f->layers[nl++], DEMO_LINES, n, trail_buf, DEMO_PAL_HEAT,
                       DEMO_FLAG_ADDITIVE);
    }

    /* Rods and bobs. One copy is drawn plainly; many copies are drawn
     * semi-transparent (ghost style) and coloured along the spread. */
    float *ro = rod_buf, *bo = bob_buf;
    const double r1 = (many ? COPY_RADIUS : BOB_RADIUS) * cbrt(g.pp.m1);
    const double r2 = (many ? COPY_RADIUS : BOB_RADIUS) * cbrt(g.pp.m2);
    const float width = many ? COPY_WIDTH : ROD_WIDTH;
    for (int i = 0; i < g.copies; i++) {
        double b[4];
        pend_bobs(&g.pp, &g.s[i], b);
        float rod_value = 0.7f, bob_value = 1.0f;
        int style = DEMO_STYLE_NORMAL, style1 = DEMO_STYLE_NORMAL, style2 = DEMO_STYLE_NORMAL;
        if (many) {
            rod_value = bob_value = (float)(0.08 + 0.84 * i / (g.copies - 1));
            style = style1 = style2 = DEMO_STYLE_GHOST;
        } else if (g.drag == DRAG_UPPER) {
            style1 = DEMO_STYLE_SELECTED;
        } else if (g.drag == DRAG_LOWER) {
            style2 = DEMO_STYLE_SELECTED;
        }
        ro = put_line(ro, 0.0, 0.0, b[0], b[1], width, rod_value, style);
        if (arms == 2) ro = put_line(ro, b[0], b[1], b[2], b[3], width, rod_value, style);
        bo = put_point(bo, b[0], b[1], r1, bob_value, style1);
        if (arms == 2) bo = put_point(bo, b[2], b[3], r2, bob_value, style2);
    }
    const int palette = many ? DEMO_PAL_SPECTRUM : DEMO_PAL_MONO;
    demo_kit_layer(&f->layers[nl++], DEMO_LINES, arms * g.copies, rod_buf, palette, 0);
    demo_kit_layer(&f->layers[nl++], DEMO_POINTS, arms * g.copies, bob_buf, palette, 0);

    put_point(pivot_buf, 0.0, 0.0, PIVOT_RADIUS, 0.6f, DEMO_STYLE_STATIC);
    demo_kit_layer(&f->layers[nl++], DEMO_POINTS, 1, pivot_buf, DEMO_PAL_MONO, 0);

    f->layer_count = nl;

    /* Square view around the pivot, big enough for the full reach. It never
     * shrinks below the default pendulum, so a shorter rod looks shorter. */
    double rdef = params[P_L1].def + (arms == 2 ? params[P_L2].def : 0.0f);
    double rv = VIEW_MARGIN * (reach() > rdef ? reach() : rdef);
    f->view[0] = (float)-rv;
    f->view[1] = (float)-rv;
    f->view[2] = (float)rv;
    f->view[3] = (float)rv;
}

/* ---- The nine interface functions ----------------------------------------- */

int demo_abi(void)
{
    return DEMO_ABI;
}

const char *demo_info(void)
{
    return INFO;
}

int demo_init(uint32_t seed, int scene)
{
    (void)seed; /* nothing here is random: every scene starts exactly */
    if (scene < 0 || scene >= SCENE_COUNT) return 0;

    g.scene = scene;
    g.copies = scene == SCENE_MANY ? (int)params[P_COPIES].value : 1;
    if (g.copies > MAX_COPIES) g.copies = MAX_COPIES;
    g.spread = scene == SCENE_MANY ? params[P_SPREAD].value * DEG : 0.0;
    load_params();

    const double start = (scene == SCENE_SINGLE ? START_SINGLE_DEG : START_DOUBLE_DEG) * DEG;
    g.base_th1 = start;
    g.base_th2 = scene == SCENE_SINGLE ? 0.0 : start;

    demo_kit_stepper_reset(&g.stepper, scene == SCENE_MANY ? DT_MANY : DT_ONE);
    g.trail_every = (int)floor(1.0 / (TRAIL_RATE * g.stepper.dt) + 0.5);
    if (g.trail_every < 1) g.trail_every = 1;

    g.drag = DRAG_NONE;
    demo_kit_pointer_consume(&g.ptr); /* a press from before the reset is stale */
    release_from_base();
    return 1;
}

float demo_advance(float seconds, float budget_ms)
{
    if (g.scene < 0) return 0.0f;
    apply_input();
    if (g.drag != DRAG_NONE) { /* the physics waits while a bob is held */
        g.stepper.last_steps = 0;
        g.stepper.last_ms = 0.0f;
        return 0.0f;
    }
    float done = demo_kit_advance(&g.stepper, seconds, budget_ms, step_once, NULL);
    if (g.stepper.last_steps > 0) g.dirty = 1;
    return done;
}

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id != 0) return; /* one bob at a time: only the mouse or first finger */
    demo_kit_pointer(&g.ptr, x, y, buttons);
}

void demo_set_param(int id, float value)
{
    if (!demo_kit_param_set(params, P_COUNT, id, value)) return; /* also rejects bad ids */
    if (g.scene < 0 || params[id].restart) return; /* kept for the next demo_init */
    load_params();
    g.dirty = 1;
}

float demo_get_param(int id)
{
    return demo_kit_param_get(params, P_COUNT, id);
}

void demo_action(int id)
{
    if (g.scene < 0) return;
    switch (id) {
    case A_CLEAR_TRAIL:
        trail_clear();
        break;
    case A_STOP:
        for (int i = 0; i < g.copies; i++) {
            g.s[i].w1 = 0.0;
            g.s[i].w2 = 0.0;
        }
        g.e0 = pend_energy(&g.pp, &g.s[0]);
        trail_clear();
        break;
    default:
        return;
    }
    g.dirty = 1;
}

const DemoFrame *demo_frame(void)
{
    DemoFrame *f = &g.frame;
    f->metric_count = M_COUNT;
    f->chart_count = 0;
    if (g.scene < 0) { /* before demo_init: an empty picture of the default view */
        f->changed = 0;
        f->layer_count = 0;
        f->view[0] = -2.2f;
        f->view[1] = -2.2f;
        f->view[2] = 2.2f;
        f->view[3] = 2.2f;
        return f;
    }

    f->sim_time = (float)g.stepper.sim_time;
    double energy_change = 0.0;
    if (g.drag == DRAG_NONE)
        energy_change = (pend_energy(&g.pp, &g.s[0]) - g.e0) / pend_energy_scale(&g.pp) * 100.0;
    f->metrics[M_ENERGY] = (float)energy_change;
    f->metrics[M_COPIES] = (float)g.copies;
    f->metrics[M_PHYSICS] = g.stepper.last_ms;

    f->changed = g.dirty;
    if (g.dirty) { /* otherwise the layers packed last time are still right */
        pack_layers(f);
        g.dirty = 0;
    }
    return f;
}
