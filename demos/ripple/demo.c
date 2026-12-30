/* demo.c: the ripple tank demo, adapting the solver in ripple.c to the
 * interface in shared/demo.h (SPEC 5, 10.2). It follows the structure of
 * demos/pendulum/demo.c: static state, a demo_kit parameter table, input
 * applied once per demo_advance (IF-2), fixed steps through demo_kit_advance.
 *
 * The world is the grid itself, one unit per cell (x 0..512, y 0..288). The
 * frame's view leaves out a 24-cell band at every edge, so the open edges,
 * where waves leave through a Mur boundary, are out of sight (SPEC 10.2).
 */
#include <math.h>
#include <stdint.h>

#include "demo.h"
#include "demo_kit.h"
#include "rng.h"
#include "ripple.h"
#include "scene.h"

#define TWO_PI 6.28318530717958647692

#define NX RIPPLE_NX
#define NY RIPPLE_NY

#define SOURCE_AMP   1.0  /* plane-wave height; point-source height at POINT_REF */
#define POINT_REF    32.0 /* cells from a point source                          */
#define RAMP_PERIODS 3.0  /* sources fade in and out over 3 periods, so switching
                           * them on adds no burst of short waves               */
#define DROP_AMP     1.0
#define DROP_WIDTH   6.0  /* Gaussian sigma, cells: see ripple_add_drop         */
#define BRUSH_RADIUS 2.5  /* wall brush, cells                                  */

/* The curved mirror: a parabola x = vertex - (y - yc)^2 / (4 f), opening to
 * the left, so plane waves from the left meet at the focus (360, 144). */
#define MIRROR_VERTEX_X 456.0
#define MIRROR_FOCAL    96.0
#define MIRROR_HALF     100.0 /* half the aperture, cells */
#define MIRROR_RADIUS   1.5   /* half the wall thickness   */

/* Height drawn at full colour, per scene. Behind a slit 8 cells wide the
 * waves are roughly 0.2 high at 100 cells (Kirchhoff: w / sqrt(lambda r)), so
 * the slit scenes use a smaller range than the sources; the bright side in
 * front of the barrier simply saturates. */
static const float SCENE_VMAX[SCENE_COUNT] = {
    [SCENE_TWO_SLITS] = 0.4f,
    [SCENE_OPEN] = 0.25f,
    [SCENE_ONE_SLIT] = 0.3f,
    [SCENE_TWO_SOURCES] = 1.0f,
    [SCENE_MIRROR] = 1.0f,
};

/* Must match the "params" list in INFO below, entry for entry. */
static DemoParam params[P_COUNT] = {
    /*                min    max     value  default restart integer */
    [P_TOOL]       = { 0.0f,  2.0f,   0.0f,  0.0f,   0,      1 },
    [P_WAVELENGTH] = { 12.0f, 40.0f,  16.0f, 16.0f,  0,      0 }, /* cells; 12 is the floor */
    [P_GAP]        = { 16.0f, 160.0f, 64.0f, 64.0f,  0,      1 }, /* slit centres, cells    */
    [P_WIDTH]      = { 2.0f,  48.0f,  8.0f,  8.0f,   0,      1 }, /* open cells per slit    */
    [P_DAMPING]    = { 0.0f,  2.0f,   0.0f,  0.0f,   0,      0 }, /* beta, 1/s              */
    [P_SOURCES]    = { 0.0f,  1.0f,   1.0f,  1.0f,   0,      1 },
};

static const char INFO[] =
    "{\"abi\":2,\"id\":\"ripple\",\"name\":\"Ripple tank\","
    "\"summary\":\"Waves on a grid that spread from drops and sources, pass through slits and "
    "interfere.\","
    "\"hint\":\"Tap the water to make a drop\","
    "\"about\":\"The wave equation on a 512 by 288 grid, stepped with the standard second-order "
    "leapfrog scheme at half a cell per step, six steps per frame. A Mur boundary at the edges, "
    "kept out of view, lets waves out, so the tank seems endless; walls hold the water at zero "
    "and reflect. Sources are driven at the frequency whose wavelength "
    "on the grid is exactly the one chosen. The test checks the two-slit bands against the exact "
    "path difference in the grid's own wavelengths, the wave speed, energy in a closed tank and "
    "reflection from the edges. Limits: no wavelengths under 12 cells, where the grid would slow "
    "waves by about 1%; waves that meet an edge at a steep angle are partly reflected.\","
    "\"world\":{\"x0\":0,\"y0\":0,\"x1\":512,\"y1\":288},"
    "\"scenes\":[{\"id\":0,\"name\":\"Two slits\"},{\"id\":1,\"name\":\"Open water\"},"
    "{\"id\":2,\"name\":\"One slit\"},{\"id\":3,\"name\":\"Two sources\"},"
    "{\"id\":4,\"name\":\"Curved mirror\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Drop\",\"Draw wall\","
    "\"Erase wall\"],\"default\":0},"
    "{\"id\":1,\"name\":\"Wavelength\",\"kind\":\"range\",\"unit\":\"cells\",\"min\":12,\"max\":40,"
    "\"step\":0.5,\"default\":16,\"restart\":false},"
    "{\"id\":2,\"name\":\"Slit gap\",\"kind\":\"range\",\"unit\":\"cells\",\"min\":16,\"max\":160,"
    "\"step\":1,\"default\":64,\"restart\":false},"
    "{\"id\":3,\"name\":\"Slit width\",\"kind\":\"range\",\"unit\":\"cells\",\"min\":2,\"max\":48,"
    "\"step\":1,\"default\":8,\"restart\":false},"
    "{\"id\":4,\"name\":\"Damping\",\"kind\":\"range\",\"unit\":\"1/s\",\"min\":0,\"max\":2,"
    "\"step\":0.01,\"default\":0,\"restart\":false},"
    "{\"id\":5,\"name\":\"Sources\",\"kind\":\"toggle\",\"default\":1}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Drop\",\"hint\":\"Tap the water to make a drop\"},"
    "{\"id\":1,\"name\":\"Draw wall\",\"hint\":\"Drag to draw a wall\"},"
    "{\"id\":2,\"name\":\"Erase wall\",\"hint\":\"Drag over a wall to remove it\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Calm water\"},{\"id\":1,\"name\":\"Clear walls\"}],"
    "\"metrics\":[{\"name\":\"Frequency\",\"unit\":\"Hz\"},{\"name\":\"Physics\",\"unit\":\"ms\"},"
    "{\"name\":\"Steps\",\"unit\":\"\"}]}";

enum { A_CALM, A_CLEAR_WALLS, A_COUNT };

static struct {
    int    scene; /* -1 until the first demo_init                            */
    double phase; /* source phase, rad                                       */
    double ramp;  /* 0..1 along the raised-cosine fade of the sources        */
    double omega; /* rad per step, from the wavelength                       */
    double line_gain, point_gain;
    int    geometry_dirty; /* slit gap or width changed: rebuild the barrier */

    DemoStepper      stepper;
    DemoPointerState ptr;
    int    stroke;    /* a wall stroke is in progress                        */
    int    stroke_on; /* 1 draws, 0 erases                                   */
    double stroke_x, stroke_y; /* last stamped point, cell indices           */
    int    cursor;    /* the brush outline is shown                          */
    float  cursor_x, cursor_y;

    int       dirty; /* something changed since the last demo_frame          */
    DemoFrame frame;
} g = { .scene = -1 };

static float source_line[DEMO_LINE_FLOATS];
static float source_points[2 * DEMO_POINT_FLOATS];
static float cursor_point[DEMO_POINT_FLOATS];

/* ---- Scenes ---------------------------------------------------------------- */

static int scene_slits(void)
{
    return g.scene == SCENE_TWO_SLITS ? 2 : g.scene == SCENE_ONE_SLIT ? 1 : 0;
}

static int scene_plane_source(void)
{
    return g.scene == SCENE_TWO_SLITS || g.scene == SCENE_ONE_SLIT || g.scene == SCENE_MIRROR;
}

/* Rows of the two point sources, symmetric about the middle row. */
static void point_rows(int *ya, int *yb)
{
    const double half = 0.5 * params[P_GAP].value;
    *ya = (int)floor(SCENE_CENTRE_Y - half + 0.5);
    *yb = (int)floor(SCENE_CENTRE_Y + half + 0.5);
}

static void build_barrier(void)
{
    ripple_barrier(SCENE_BARRIER_X, SCENE_BARRIER_T, SCENE_CENTRE_Y, params[P_GAP].value,
                   (int)params[P_WIDTH].value, scene_slits());
}

static void build_mirror(void)
{
    for (double t = -MIRROR_HALF; t <= MIRROR_HALF; t += 0.25) {
        const double x = MIRROR_VERTEX_X - t * t / (4.0 * MIRROR_FOCAL);
        ripple_wall_disc(x, SCENE_CENTRE_Y + t, MIRROR_RADIUS, 1);
    }
}

static void build_scene(uint32_t seed)
{
    ripple_reset(RIPPLE_EDGES_OPEN);
    switch (g.scene) {
    case SCENE_TWO_SLITS:
    case SCENE_ONE_SLIT:
        build_barrier();
        break;
    case SCENE_OPEN: { /* a few drops, placed by the seed */
        Rng r;
        rng_seed(&r, seed);
        for (int k = 0; k < 3; k++) {
            const double x = rng_range(&r, 96.0f, 416.0f), y = rng_range(&r, 72.0f, 216.0f);
            ripple_add_drop(x, y, DROP_AMP, DROP_WIDTH);
        }
        break;
    }
    case SCENE_MIRROR:
        build_mirror();
        break;
    default: /* SCENE_TWO_SOURCES: open water, the sources do the rest */
        break;
    }
}

/* Wavelength and damping are read every call; the barrier is rebuilt only
 * when the slit gap or width changed. */
static void apply_params(void)
{
    const double lambda = params[P_WAVELENGTH].value;
    g.omega = ripple_omega(lambda);
    g.line_gain = ripple_line_gain(lambda);
    g.point_gain = ripple_point_gain(lambda, POINT_REF);
    ripple_set_damping(params[P_DAMPING].value * SCENE_DT);
    if (g.geometry_dirty) {
        if (scene_slits() > 0) build_barrier();
        g.geometry_dirty = 0;
        g.dirty = 1;
    }
}

/* One fixed step: the solver, then the sources as a forcing term. */
static void step_once(void *ctx)
{
    (void)ctx;
    ripple_step();

    const int has_sources = scene_plane_source() || g.scene == SCENE_TWO_SOURCES;
    const double target = has_sources && params[P_SOURCES].value > 0.5f ? 1.0 : 0.0;
    const double dr = g.omega / (TWO_PI * RAMP_PERIODS);
    if (g.ramp < target) g.ramp = g.ramp + dr < target ? g.ramp + dr : target;
    if (g.ramp > target) g.ramp = g.ramp - dr > target ? g.ramp - dr : target;
    g.phase += g.omega;
    if (g.phase >= TWO_PI) g.phase -= TWO_PI;
    if (g.ramp <= 0.0) return;

    const double envelope = 0.5 - 0.5 * cos(0.5 * TWO_PI * g.ramp);
    const double s = SOURCE_AMP * envelope * sin(g.phase);
    if (scene_plane_source()) {
        ripple_drive_column(SCENE_SOURCE_X, (float)(s * g.line_gain));
    } else if (g.scene == SCENE_TWO_SOURCES) {
        int ya, yb;
        point_rows(&ya, &yb);
        ripple_drive_cell(SCENE_SOURCES_X, ya, (float)(s * g.point_gain));
        ripple_drive_cell(SCENE_SOURCES_X, yb, (float)(s * g.point_gain));
    }
}

/* ---- Tools ---------------------------------------------------------------- */

/* Pointer input, once per demo_advance (IF-2). Positions arrive in world
 * units, where cell (x, y) covers [x, x+1); the solver wants cell indices. */
static void apply_input(void)
{
    DemoPointerState *p = &g.ptr;
    const int tool = (int)params[P_TOOL].value;

    if (p->pressed) {
        const int secondary = (p->press_buttons & DEMO_BUTTON_SECONDARY) != 0;
        if (tool == TOOL_DROP && !secondary) {
            ripple_add_drop(p->press_x - 0.5, p->press_y - 0.5, DROP_AMP, DROP_WIDTH);
            g.stroke = 0;
        } else { /* the wall tools; the right button always erases */
            g.stroke = 1;
            g.stroke_on = tool == TOOL_DRAW && !secondary;
            g.stroke_x = p->press_x - 0.5;
            g.stroke_y = p->press_y - 0.5;
            ripple_wall_disc(g.stroke_x, g.stroke_y, BRUSH_RADIUS, g.stroke_on);
        }
        g.dirty = 1;
    }
    if (g.stroke) {
        const double cx = p->x - 0.5, cy = p->y - 0.5;
        if (cx != g.stroke_x || cy != g.stroke_y) {
            ripple_wall_segment(g.stroke_x, g.stroke_y, cx, cy, BRUSH_RADIUS, g.stroke_on);
            g.stroke_x = cx;
            g.stroke_y = cy;
            g.dirty = 1;
        }
        if (!p->down) g.stroke = 0;
    }

    /* The brush outline follows the pointer while a wall tool is chosen. */
    const int show = p->active && (tool == TOOL_DRAW || tool == TOOL_ERASE);
    if (show != g.cursor || (show && (p->x != g.cursor_x || p->y != g.cursor_y))) g.dirty = 1;
    g.cursor = show;
    g.cursor_x = p->x;
    g.cursor_y = p->y;

    demo_kit_pointer_consume(p);
}

/* ---- The nine interface functions ------------------------------------------ */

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
    if (scene < 0 || scene >= SCENE_COUNT) return 0;
    g.scene = scene;
    build_scene(seed);
    demo_kit_stepper_reset(&g.stepper, SCENE_DT);
    g.phase = 0.0;
    g.ramp = 0.0;
    g.stroke = 0;
    g.geometry_dirty = 0;
    demo_kit_pointer_consume(&g.ptr); /* a press from before the reset is stale */
    apply_params();
    g.dirty = 1;
    return 1;
}

float demo_advance(float seconds, float budget_ms)
{
    if (g.scene < 0) return 0.0f;
    apply_params();
    apply_input();
    float done = demo_kit_advance(&g.stepper, seconds, budget_ms, step_once, NULL);
    if (g.stepper.last_steps > 0) g.dirty = 1;
    return done;
}

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id != 0) return; /* one brush at a time: the mouse or the first finger */
    demo_kit_pointer(&g.ptr, x, y, buttons);
}

void demo_set_param(int id, float value)
{
    if (!demo_kit_param_set(params, P_COUNT, id, value)) return; /* also rejects bad ids */
    if (g.scene < 0) return; /* kept; demo_init reads it */
    if (id == P_GAP || id == P_WIDTH) g.geometry_dirty = 1;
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
    case A_CALM:
        ripple_calm();
        g.ramp = 0.0; /* sources fade in again instead of starting with a jolt */
        break;
    case A_CLEAR_WALLS:
        ripple_clear_walls();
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
    f->view[0] = (float)RIPPLE_BAND;
    f->view[1] = (float)RIPPLE_BAND;
    f->view[2] = (float)(NX - RIPPLE_BAND);
    f->view[3] = (float)(NY - RIPPLE_BAND);
    if (g.scene < 0) {
        f->changed = 0;
        f->layer_count = 0;
        return f;
    }

    f->sim_time = (float)g.stepper.sim_time;
    f->metrics[M_FREQUENCY] = (float)(g.omega / (TWO_PI * SCENE_DT));
    f->metrics[M_PHYSICS] = g.stepper.last_ms;
    f->metrics[M_STEPS] = (float)g.stepper.last_steps;
    f->changed = g.dirty;
    g.dirty = 0;

    /* Layers are rebuilt every call: it costs nothing, and the height grid
     * the first layer points at swaps with every step. */
    const float vmax = SCENE_VMAX[g.scene];
    int nl = 0;
    demo_kit_field(&f->layers[nl++], NX, NY, ripple_height(), 0.0f, 0.0f, (float)NX, (float)NY,
                   -vmax, vmax, DEMO_PAL_DIVERGE, DEMO_FLAG_SMOOTH | DEMO_FLAG_SHADED);
    demo_kit_field(&f->layers[nl++], NX, NY, ripple_walls(), 0.0f, 0.0f, (float)NX, (float)NY,
                   0.0f, 1.0f, DEMO_PAL_MONO, DEMO_FLAG_MASK);

    if (scene_plane_source()) { /* the source column, as a dashed guide */
        const float x = SCENE_SOURCE_X + 0.5f;
        const float line[DEMO_LINE_FLOATS] = { x, 0.0f, x, (float)NY, 1.0f, 0.5f,
                                               (float)DEMO_STYLE_DASHED };
        for (int k = 0; k < DEMO_LINE_FLOATS; k++) source_line[k] = line[k];
        demo_kit_layer(&f->layers[nl++], DEMO_LINES, 1, source_line, DEMO_PAL_MONO, 0);
    } else if (g.scene == SCENE_TWO_SOURCES) {
        int rows[2];
        point_rows(&rows[0], &rows[1]);
        for (int k = 0; k < 2; k++) {
            float *o = source_points + k * DEMO_POINT_FLOATS;
            o[0] = SCENE_SOURCES_X + 0.5f;
            o[1] = (float)rows[k] + 0.5f;
            o[2] = 2.5f;
            o[3] = 0.0f;
            o[4] = 1.0f;
            o[5] = (float)DEMO_STYLE_NORMAL;
        }
        demo_kit_layer(&f->layers[nl++], DEMO_POINTS, 2, source_points, DEMO_PAL_MONO, 0);
    }

    if (g.cursor) {
        cursor_point[0] = g.cursor_x;
        cursor_point[1] = g.cursor_y;
        cursor_point[2] = (float)BRUSH_RADIUS;
        cursor_point[3] = 0.0f;
        cursor_point[4] = 1.0f;
        cursor_point[5] = (float)DEMO_STYLE_GHOST;
        demo_kit_layer(&f->layers[nl++], DEMO_POINTS, 1, cursor_point, DEMO_PAL_MONO, 0);
    }
    f->layer_count = nl;
    return f;
}
