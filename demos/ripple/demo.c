/* demo.c: the ripple tank demo, adapting the solver in ripple.c to the
 * interface in shared/demo.h (SPEC 5, 10.2). It follows the structure of
 * demos/pendulum/demo.c: static state, a demo_kit parameter table, input
 * applied once per demo_advance (IF-2), fixed steps through demo_kit_advance.
 *
 * The world is the grid itself, one unit per cell (x 0..512, y 0..288). The
 * frame's view leaves out a 24-cell band at every edge, so the open edges,
 * where waves leave through a Mur boundary, are out of sight (SPEC 10.2).
 *
 * Interface version 2: a live chart of the time-averaged intensity along the
 * test's line behind the slits (or the two sources), with the exact band
 * positions on this grid (bands.c, the test's reference) as a second series;
 * the first bright band, measured and exact, as metrics beside the band
 * equation; "Inside view" overlays drawing the two paths to the pointer and
 * the exact band lines; and an autoplay script that taps a few drops. The
 * intensity is a running mean taken in step_once, so it depends only on the
 * steps simulated, never on the wall clock.
 */
#include <math.h>
#include <stdint.h>

#include "demo.h"
#include "bands.h"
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

/* The band chart: mean of h^2 along the line SCENE_SCREEN_L behind the middle
 * of the barrier, read between columns 448 and 449 as the test does, over the
 * visible rows. The mean is exponential, over about AVG_PERIODS periods, so
 * the chart settles within a second and follows changes. */
#define AVG_PERIODS   8.0
#define VIS_ROWS      (NY - 2 * RIPPLE_BAND)
#define BAND_MAX_M    4      /* band lines drawn: m = -4 .. 4               */
#define CURVE_SAMPLES 32     /* points along each band line                 */
#define PATH_WIDTH    1.2f
#define GUIDE_WIDTH   0.8f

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
    [P_SHOW_PATHS] = { 0.0f,  1.0f,   0.0f,  0.0f,   0,      1 }, /* overlay */
    [P_SHOW_BANDS] = { 0.0f,  1.0f,   0.0f,  0.0f,   0,      1 }, /* overlay */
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
    "{\"id\":5,\"name\":\"Sources\",\"kind\":\"toggle\",\"default\":1},"
    "{\"id\":6,\"name\":\"Paths to the pointer\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true},"
    "{\"id\":7,\"name\":\"Exact band lines\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Drop\",\"hint\":\"Tap the water to make a drop\"},"
    "{\"id\":1,\"name\":\"Draw wall\",\"hint\":\"Drag to draw a wall\"},"
    "{\"id\":2,\"name\":\"Erase wall\",\"hint\":\"Drag over a wall to remove it\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Calm water\"},{\"id\":1,\"name\":\"Clear walls\"}],"
    "\"metrics\":[{\"name\":\"Frequency\",\"unit\":\"Hz\"},{\"name\":\"Physics\",\"unit\":\"ms\"},"
    "{\"name\":\"Steps\",\"unit\":\"\"},{\"name\":\"Band 1, measured\",\"unit\":\"cells\"},"
    "{\"name\":\"Band 1, exact\",\"unit\":\"cells\"}],"
    "\"charts\":["
    "{\"title\":\"Bands behind the slits\",\"x\":\"Distance from the axis (cells)\","
    "\"y\":\"Mean height\\u00b2 (relative)\",\"series\":[\"Measured\",\"Exact bands on this grid\"]},"
    "{\"title\":\"Bands from two sources\",\"x\":\"Distance from the axis (cells)\","
    "\"y\":\"Mean height\\u00b2 (relative)\",\"series\":[\"Measured\",\"Exact bands on this grid\"]},"
    "{\"title\":\"Behind one slit\",\"x\":\"Distance from the axis (cells)\","
    "\"y\":\"Mean height\\u00b2 (relative)\",\"series\":[\"Measured\"]}],"
    "\"equations\":["
    "{\"text\":\"\\u2202\\u00b2u/\\u2202t\\u00b2 + 2\\u03b2 \\u2202u/\\u2202t = c\\u00b2 \\u2207\\u00b2u\","
    "\"metrics\":[0]},"
    "{\"text\":\"sin(\\u03c9/2) = C \\u221a(sin\\u00b2(k_x/2) + sin\\u00b2(k_y/2)),  C = \\u00bd\","
    "\"metrics\":[0]},"
    "{\"text\":\"Bright band m:  \\u03ba(\\u03b8\\u2081) r\\u2081 \\u2212 \\u03ba(\\u03b8\\u2082) r\\u2082 = 2\\u03c0m\","
    "\"metrics\":[3,4]}],"
    "\"autoplay\":{\"loop_s\":7,\"keys\":["
    "{\"t\":0,\"x\":320,\"y\":210,\"b\":0},"
    "{\"t\":0.7,\"x\":320,\"y\":210,\"b\":1},"
    "{\"t\":0.85,\"x\":320,\"y\":210,\"b\":0},"
    "{\"t\":1.9,\"x\":400,\"y\":90,\"b\":0},"
    "{\"t\":2.0,\"x\":400,\"y\":90,\"b\":1},"
    "{\"t\":2.15,\"x\":400,\"y\":90,\"b\":0},"
    "{\"t\":3.3,\"x\":110,\"y\":100,\"b\":0},"
    "{\"t\":3.4,\"x\":110,\"y\":100,\"b\":1},"
    "{\"t\":3.55,\"x\":110,\"y\":100,\"b\":0},"
    "{\"t\":7,\"x\":110,\"y\":100,\"b\":0}]}}";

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

    /* The band chart and overlays. */
    double inten[NY];   /* running mean of h^2 on the chart's line           */
    double avg_rate;    /* weight of each new step in that mean              */
    BandTable table;    /* kappa(direction) for the current frequency        */
    int    table_ok;
    double ref_key[4];  /* omega, gap, width, scene the cache below is for  */
    int    ref_ok;
    int    curves_ok;   /* curve_buf matches the cache key                   */
    double band1;       /* exact first band, cells from the axis; < 0: none  */
    int    curve_items; /* lines packed in curve_buf                        */
} g = { .scene = -1 };

static float source_line[DEMO_LINE_FLOATS];
static float meas_xy[2 * VIS_ROWS];
static float ref_xy[2 * VIS_ROWS];
static float path_buf[4 * DEMO_LINE_FLOATS];
static float curve_buf[((2 * BAND_MAX_M + 1) * CURVE_SAMPLES + 1) * DEMO_LINE_FLOATS];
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

static void inten_clear(void)
{
    for (int y = 0; y < NY; y++) g.inten[y] = 0.0;
}

/* Wavelength and damping are read every call; the barrier is rebuilt only
 * when the slit gap or width changed. */
static void apply_params(void)
{
    const double lambda = params[P_WAVELENGTH].value;
    g.omega = ripple_omega(lambda);
    g.line_gain = ripple_line_gain(lambda);
    g.point_gain = ripple_point_gain(lambda, POINT_REF);
    g.avg_rate = g.omega / (TWO_PI * AVG_PERIODS);
    ripple_set_damping(params[P_DAMPING].value * SCENE_DT);
    if (g.geometry_dirty) {
        if (scene_slits() > 0) build_barrier();
        g.geometry_dirty = 0;
        g.dirty = 1;
        inten_clear(); /* the old pattern no longer belongs to this geometry */
    }
}

/* ---- Band chart and overlays ------------------------------------------------- */

/* The chart's line, in cell indices: SCENE_SCREEN_L behind the middle of the
 * barrier, x = 448.5, between columns 448 and 449 (the test's line). */
static double screen_x(void)
{
    return SCENE_BARRIER_X + 0.5 * (SCENE_BARRIER_T - 1) + SCENE_SCREEN_L;
}

static int scene_has_chart(void)
{
    return g.scene == SCENE_TWO_SLITS || g.scene == SCENE_ONE_SLIT || g.scene == SCENE_TWO_SOURCES;
}

/* The coherent sources the bands come from, in cell indices: the centres of
 * the slits the barrier really has (in the middle of its thickness), or the
 * two point sources. Returns how many: 2, 1 (one slit) or 0. *axis is the
 * row midway between them. */
static int coherent_sources(double *sx, double sy[2], double *axis)
{
    if (g.scene == SCENE_TWO_SOURCES) {
        int ya, yb;
        point_rows(&ya, &yb);
        *sx = SCENE_SOURCES_X;
        sy[0] = ya;
        sy[1] = yb;
        *axis = 0.5 * (ya + yb);
        return 2;
    }
    const int n = scene_slits();
    if (n == 0) return 0;
    int first[2];
    double centre[2];
    ripple_slit_layout(SCENE_CENTRE_Y, params[P_GAP].value, (int)params[P_WIDTH].value, n, first, centre);
    *sx = SCENE_BARRIER_X + 0.5 * (SCENE_BARRIER_T - 1);
    sy[0] = centre[0];
    sy[1] = n == 2 ? centre[1] : centre[0];
    *axis = n == 2 ? 0.5 * (centre[0] + centre[1]) : centre[0];
    return n;
}

/* One step's worth of the running mean of h^2 on the chart's line. */
static void inten_step(void)
{
    const float *h = ripple_height();
    const int xa = (int)floor(screen_x());
    const double wb = screen_x() - xa, wa = 1.0 - wb;
    const double k = g.avg_rate;
    for (int y = RIPPLE_BAND; y < NY - RIPPLE_BAND; y++) {
        const double v = wa * h[y * NX + xa] + wb * h[y * NX + xa + 1];
        g.inten[y] += (v * v - g.inten[y]) * k;
    }
}

/* Sub-cell position of the largest value of v[] within [a, b], refined by a
 * parabola through it and its neighbours (as in test.c); -1 if the largest
 * value sits on the window's edge, so there is no peak inside it (still water,
 * before the waves arrive, gives exactly that). */
static double peak_near(const double *v, int a, int b)
{
    int best = a;
    for (int j = a; j <= b; j++)
        if (v[j] > v[best]) best = j;
    if (best == a || best == b) return -1.0;
    const double ym = v[best - 1], y0 = v[best], yp = v[best + 1];
    const double den = ym - 2.0 * y0 + yp;
    return best + (den < 0.0 ? 0.5 * (ym - yp) / den : 0.0);
}

/* Where band m crosses column x, as cells from the axis (> 0), for two
 * sources d apart in column sx: bisection on the phase difference, which
 * rises with the distance from the axis. Returns < 0 if the band does not
 * reach the visible rows. */
static double band_at(double x, double sx, double d, int m)
{
    const double target = 2.0 * 3.14159265358979323846 * m;
    const double far = 0.5 * VIS_ROWS + 8.0;
    double lo = 0.0, hi = far;
    if (bands_phase_diff(&g.table, sx, -0.5 * d, sx, 0.5 * d, x, hi) < target) return -1.0;
    for (int i = 0; i < 32; i++) {
        const double y = 0.5 * (lo + hi);
        if (bands_phase_diff(&g.table, sx, -0.5 * d, sx, 0.5 * d, x, y) < target) lo = y;
        else hi = y;
    }
    return 0.5 * (lo + hi);
}

static float *put_line(float *o, double xa, double ya, double xb, double yb, float width, float value,
                       int style)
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

/* Rebuild what depends only on the frequency and the geometry: the kappa
 * table, the reference series, the first exact band and the band lines. */
static void ensure_reference(void)
{
    double sx, sy[2], axis;
    const int n = coherent_sources(&sx, sy, &axis);
    const double key[4] = { g.omega, params[P_GAP].value, params[P_WIDTH].value, (double)g.scene };
    if (g.ref_ok && key[0] == g.ref_key[0] && key[1] == g.ref_key[1] && key[2] == g.ref_key[2] &&
        key[3] == g.ref_key[3])
        return;
    for (int i = 0; i < 4; i++) g.ref_key[i] = key[i];
    g.ref_ok = 1;
    g.band1 = -1.0;
    g.curve_items = 0;
    g.curves_ok = 0;
    if (n != 2) return;

    if (!g.table_ok || g.table.omega != g.omega) {
        bands_table_build(&g.table, g.omega); /* a few milliseconds, only when the wavelength changes */
        g.table_ok = 1;
    }
    const double xs = screen_x(), d = sy[1] - sy[0];

    /* Reference: cos^2 of half the phase difference, 1 on every exact band. */
    for (int k = 0; k < VIS_ROWS; k++) {
        const double y = RIPPLE_BAND + k;
        const double dphi = bands_phase_diff(&g.table, sx, sy[0], sx, sy[1], xs, y);
        const double c = cos(0.5 * dphi);
        ref_xy[2 * k] = (float)(y - axis);
        ref_xy[2 * k + 1] = (float)(c * c);
    }
    g.band1 = bands_position(&g.table, xs - sx, d, 1);
}

/* The exact band lines for the overlay, built only while it is shown and
 * after the reference cache was rebuilt (curves_ok is cleared there). */
static void ensure_curves(void)
{
    if (g.curves_ok) return;
    g.curves_ok = 1;
    g.curve_items = 0;
    double sx, sy[2], axis;
    if (coherent_sources(&sx, sy, &axis) != 2 || !g.table_ok) return;
    const double xs = screen_x(), d = sy[1] - sy[0];

    /* Band lines from just past the sources to the chart's line, and the
     * line itself; world units are cells plus half a cell. */
    float *o = curve_buf;
    const double x0 = sx + 4.0;
    for (int m = -BAND_MAX_M; m <= BAND_MAX_M; m++) {
        double px = 0.0, py = 0.0;
        int have = 0;
        for (int k = 0; k <= CURVE_SAMPLES; k++) {
            const double x = x0 + (xs - x0) * k / CURVE_SAMPLES;
            const double off = m == 0 ? 0.0 : band_at(x, sx, d, m < 0 ? -m : m);
            if (off < 0.0) {
                have = 0;
                continue;
            }
            const double y = axis + (m < 0 ? -off : off);
            const int inside = y >= RIPPLE_BAND && y <= NY - RIPPLE_BAND - 1;
            if (have && inside)
                o = put_line(o, px + 0.5, py + 0.5, x + 0.5, y + 0.5, GUIDE_WIDTH, 0.55f, DEMO_STYLE_NORMAL);
            px = x;
            py = y;
            have = inside;
        }
    }
    o = put_line(o, xs + 0.5, RIPPLE_BAND, xs + 0.5, NY - RIPPLE_BAND, GUIDE_WIDTH, 0.8f, DEMO_STYLE_DASHED);
    g.curve_items = (int)((o - curve_buf) / DEMO_LINE_FLOATS);
}

/* The first bright band in the running mean, cells from the axis, from the
 * peaks within a few cells of the exact band on both sides; 0 if neither side
 * is in view. */
static double measured_band1(double axis)
{
    if (g.band1 <= 0.0) return 0.0;
    double w = 0.4 * g.band1;
    if (w > 10.0) w = 10.0;
    double sum = 0.0;
    int n = 0;
    for (int side = -1; side <= 1; side += 2) {
        const double target = axis + side * g.band1;
        const int a = (int)floor(target - w), b = (int)ceil(target + w);
        if (a < RIPPLE_BAND + 1 || b > NY - RIPPLE_BAND - 2) continue;
        const double peak = peak_near(g.inten, a, b);
        if (peak < 0.0) continue;
        sum += fabs(peak - axis);
        n++;
    }
    return n ? sum / n : 0.0;
}

static void pack_chart(DemoFrame *f, double axis, int n)
{
    double top = 0.0;
    for (int y = RIPPLE_BAND; y < NY - RIPPLE_BAND; y++)
        if (g.inten[y] > top) top = g.inten[y];
    const double scale = top > 0.0 ? 1.0 / top : 0.0;
    for (int k = 0; k < VIS_ROWS; k++) {
        const int y = RIPPLE_BAND + k;
        meas_xy[2 * k] = (float)(y - axis);
        meas_xy[2 * k + 1] = (float)(g.inten[y] * scale);
    }
    const int info = g.scene == SCENE_TWO_SLITS ? 0 : g.scene == SCENE_TWO_SOURCES ? 1 : 2;
    DemoChart *c = demo_kit_chart(f, info, 0.0f, 0.0f, 0.0f, 1.05f);
    demo_kit_chart_series(c, meas_xy, VIS_ROWS);
    if (n == 2) demo_kit_chart_series(c, ref_xy, VIS_ROWS);
}

/* The two paths from the sources to the pointer, brighter where they arrive
 * in step (a bright band) and darker where they cancel. Before the pointer
 * has been over the water behind the sources, they go to the first band on
 * the chart's line. */
static int pack_paths(double sx, const double sy[2], double axis)
{
    const DemoPointerState *p = &g.ptr;
    double tx = screen_x(), ty = axis + (g.band1 > 0.0 ? g.band1 : 0.25 * VIS_ROWS);
    if (p->active && p->x - 0.5 > sx + 4.0 && p->x < NX - RIPPLE_BAND && p->y > RIPPLE_BAND &&
        p->y < NY - RIPPLE_BAND) {
        tx = p->x - 0.5;
        ty = p->y - 0.5;
    }
    const double dphi = bands_phase_diff(&g.table, sx, sy[0], sx, sy[1], tx, ty);
    const double c = cos(0.5 * dphi);
    const float value = (float)(0.3 + 0.65 * c * c);
    float *o = path_buf;
    for (int k = 0; k < 2; k++) o = put_line(o, sx + 0.5, sy[k] + 0.5, tx + 0.5, ty + 0.5, PATH_WIDTH, value, DEMO_STYLE_NORMAL);
    /* A small cross where the paths meet. */
    o = put_line(o, tx - 2.5, ty + 0.5, tx + 3.5, ty + 0.5, PATH_WIDTH, value, DEMO_STYLE_NORMAL);
    o = put_line(o, tx + 0.5, ty - 2.5, tx + 0.5, ty + 3.5, PATH_WIDTH, value, DEMO_STYLE_NORMAL);
    return (int)((o - path_buf) / DEMO_LINE_FLOATS);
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

    if (g.ramp > 0.0) {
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
    if (scene_has_chart()) inten_step();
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
    g.ref_ok = 0;
    inten_clear();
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
        inten_clear();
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
    for (int i = 0; i < M_COUNT; i++) f->metrics[i] = 0.0f;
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

    /* The band chart and the first band, in the scenes that have them. */
    double sx = 0.0, sy[2] = { 0.0, 0.0 }, axis = 0.0;
    const int nsrc = scene_has_chart() ? coherent_sources(&sx, sy, &axis) : 0;
    if (nsrc > 0) {
        ensure_reference();
        pack_chart(f, axis, nsrc);
        if (nsrc == 2 && g.band1 > 0.0) {
            f->metrics[M_BAND_MEASURED] = (float)measured_band1(axis);
            f->metrics[M_BAND_EXACT] = (float)g.band1;
        }
    }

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

    /* Inside view, for the two coherent sources only. */
    if (nsrc == 2 && params[P_SHOW_BANDS].value > 0.5f) ensure_curves();
    if (nsrc == 2 && params[P_SHOW_BANDS].value > 0.5f && g.curve_items > 0)
        demo_kit_layer(&f->layers[nl++], DEMO_LINES, g.curve_items, curve_buf, DEMO_PAL_MONO, 0);
    if (nsrc == 2 && params[P_SHOW_PATHS].value > 0.5f) {
        const int n = pack_paths(sx, sy, axis);
        demo_kit_layer(&f->layers[nl++], DEMO_LINES, n, path_buf, DEMO_PAL_HEAT, 0);
    }
    f->layer_count = nl;
    return f;
}
