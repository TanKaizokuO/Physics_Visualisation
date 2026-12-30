/* demo.c: the optics demo (SPEC 10.4) behind shared/demo.h.
 *
 * Light from one source passes through pieces of glass; optics.c traces it
 * exactly. Nothing here moves on its own, so there is no time step:
 * demo_advance only applies the pointer, and the trace is recomputed only
 * when the light, the glass or a parameter changed. Every other frame is
 * marked unchanged, so an idle page costs almost nothing.
 *
 * World units are centimetres; the default view is 32 x 18 cm.
 *
 * Layers, in drawing order:
 *   0 glass   DEMO_TRIANGLES, palette MATERIAL, style GHOST (see-through fill)
 *   1 rays    DEMO_LINES, palette SPECTRUM, flag ADDITIVE. value is the
 *             wavelength, (lambda - 380) / 400, for white and single-colour
 *             light alike. width carries the power: RAY_WIDTH * sqrt(power /
 *             starting power). The square root keeps a 4% surface reflection
 *             visible (a fifth of the beam's width) while strong beams still
 *             dominate; additive blending turns 32 overlapping colours white.
 *   2 edges   DEMO_LINES, palette MATERIAL: glass outlines, SELECTED while
 *             dragged
 *   3 window  DEMO_LINES, palette MONO: the source's exit window, across the
 *             beam
 *   4 light   DEMO_POINTS, palette MONO, flag RING: the source, with its
 *             radius line pointing along the beam (angle in radians)
 *   5 normals DEMO_LINES, palette MONO, dashed  } "Inside view" overlay,
 *   6 R and T DEMO_LINES, palette STRESS        } only while it is on
 *
 * Interface version 2: the centre line of the beam is traced once more on
 * its own at the reference wavelength (the d line for white light) and
 * measured from its segments alone, as test.c measures: the incidence, the
 * deviation and the reflected power at the surface that matters (the entry
 * face, or the flat face in the total internal reflection scene). Each change
 * also sweeps the incidence with single traced rays: the prism's deviation
 * against the angle of incidence, with Snell's-law theory as the reference,
 * and the reflected power at the half disc's flat face, with the Fresnel
 * equations as the reference. The current beam is marked on the curve by a
 * vertical stem. Everything follows from the geometry and the parameters, so
 * nothing depends on the wall clock.
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "demo.h"
#include "demo_kit.h"
#include "optics.h"

/* ---- Fixed choices -------------------------------------------------------------- */

#define WORLD_W 32.0
#define WORLD_H 18.0
#define EDGE_MARGIN 0.3     /* cm: the light and glass centres stay this far inside */

#define WHITE_SAMPLES   32  /* wavelengths traced for white light          */
#define LAMBDA_MIN_NM   380.0
#define LAMBDA_SPAN_NM  400.0
#define LAMBDA_D_NM     587.56 /* helium d line: where catalogues quote n   */
#define MAX_BEAM_RAYS   64
#define MAX_SOURCE_RAYS (MAX_BEAM_RAYS * WHITE_SAMPLES)
#define MIN_STRENGTH    0.005  /* stop a ray below 0.5% of its start (SPEC) */

#define RAY_WIDTH     0.06  /* cm, a ray at full power                      */
#define OUTLINE_WIDTH 0.05
#define WINDOW_WIDTH  0.12
#define LIGHT_RADIUS  0.45
#define PICK_LIGHT    1.0   /* cm: how close a press must be to grab the light */
#define ROTATE_MIN_R  0.3   /* cm: closer than this to the pivot, angles are noise */
#define ARC_STEP      (OPT_PI / 48.0) /* outline resolution: 3.75 degrees    */

/* Analysis and charts. */
#define ANALYSIS_CAP   16     /* segments of one analysis ray, depth 2 or 3  */
#define SWEEP_N        180    /* incidence 0, 0.5, ... 89.5 degrees           */
#define SWEEP_STEP     0.5
#define CHART_PTS      (SWEEP_N + 3) /* the sweep plus a 3-point stem        */

/* Overlay. */
#define MAX_HITS       256    /* surfaces marked                            */
#define OVERLAY_MIN    0.02   /* only where at least 2% of a ray's power arrives */
#define NORMAL_HALF    0.9    /* cm each side of the surface                 */
#define NORMAL_WIDTH   0.03
#define STUB_LEN       1.6    /* cm for all of the power; length ~ sqrt(power) */
#define STUB_WIDTH     0.08

/* MATERIAL palette entry for glass: round(value * 15) = 5. */
#define GLASS_VALUE (5.0f / 15.0f)

#define OUTLINE_MAX_POINTS 1024
#define MAX_OUTLINE (OPT_MAX_BODIES * OUTLINE_MAX_POINTS)

enum { P_TOOL, P_LIGHT, P_LAMBDA, P_INDEX, P_RAYS, P_WIDTH, P_OVERLAY, P_COUNT };
enum { TOOL_MOVE = 0, TOOL_ROTATE = 1 };
enum { SCENE_PRISM, SCENE_LENS, SCENE_BLOCK, SCENE_TIR, SCENE_COUNT };
enum { L_GLASS, L_RAYS, L_OUTLINE, L_WINDOW, L_LIGHT, L_COUNT };
enum { M_SEGMENTS, M_TRACE_MS, M_INDEX, M_CRITICAL, M_INCIDENCE, M_DEVIATION, M_DEV_THEORY, M_REFLECT,
       M_COUNT };
/* Indexes into the "charts" list of INFO. */
enum { C_DEVIATION, C_REFLECTION };
enum { GRAB_NONE, GRAB_LIGHT, GRAB_BODY, GRAB_AIM };

static const char INFO[] =
    "{\"abi\":2,\"id\":\"optics\",\"name\":\"Optics\","
    "\"summary\":\"Light bends and splits into colours as it passes through prisms, lenses and "
    "glass blocks.\","
    "\"hint\":\"Drag the light or the glass. Choose Rotate to turn them.\","
    "\"about\":\"Exact 2D ray tracing through glass shaped from straight edges and circular arcs. "
    "At every surface the light splits into a reflected and a refracted ray, with powers from the "
    "Fresnel equations for s and p polarisation, and total internal reflection where Snell's law "
    "has no solution. A ray stops below 0.5% of its starting power or after 32 surfaces. The "
    "glass follows the Cauchy law n = A + B/\\u03bb\\u00b2, close to BK7, and white light is "
    "traced as 32 wavelengths from 380 to 780 nm, so a prism spreads it into a spectrum. Nothing "
    "moves by itself: the rays are recomputed only when you change something. Limits: 2D only, "
    "no absorption, diffraction or interference, and glass pieces must not overlap.\","
    "\"world\":{\"x0\":0,\"y0\":0,\"x1\":32,\"y1\":18},"
    "\"scenes\":[{\"id\":0,\"name\":\"Prism\"},{\"id\":1,\"name\":\"Lens\"},"
    "{\"id\":2,\"name\":\"Glass block\"},{\"id\":3,\"name\":\"Total internal reflection\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Move\",\"Rotate\"],"
    "\"default\":0},"
    "{\"id\":1,\"name\":\"Light\",\"kind\":\"choice\",\"options\":[\"White\",\"Single colour\"],"
    "\"default\":0},"
    "{\"id\":2,\"name\":\"Wavelength\",\"kind\":\"range\",\"unit\":\"nm\",\"min\":380,"
    "\"max\":780,\"step\":1,\"default\":532,\"restart\":false},"
    "{\"id\":3,\"name\":\"Glass index at 588 nm\",\"kind\":\"range\",\"unit\":\"\",\"min\":1.2,"
    "\"max\":2.4,\"step\":0.001,\"default\":1.5168,\"restart\":false},"
    "{\"id\":4,\"name\":\"Rays\",\"kind\":\"range\",\"unit\":\"\",\"min\":1,\"max\":64,"
    "\"step\":1,\"default\":1,\"restart\":false},"
    "{\"id\":5,\"name\":\"Beam width\",\"kind\":\"range\",\"unit\":\"cm\",\"min\":0.1,"
    "\"max\":10,\"step\":0.1,\"default\":0.3,\"restart\":false},"
    "{\"id\":6,\"name\":\"Normals and strengths\",\"kind\":\"toggle\",\"default\":0,"
    "\"overlay\":true}"
    "],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Move\",\"hint\":\"Drag the light or a piece of glass\"},"
    "{\"id\":1,\"name\":\"Rotate\",\"hint\":\"Drag to turn the glass, or to aim the light\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Reset\"}],"
    "\"metrics\":[{\"name\":\"Ray segments\",\"unit\":\"\"},{\"name\":\"Trace\",\"unit\":\"ms\"},"
    "{\"name\":\"Index\",\"unit\":\"\"},{\"name\":\"Critical angle\",\"unit\":\"\\u00b0\"},"
    "{\"name\":\"Incidence\",\"unit\":\"\\u00b0\"},{\"name\":\"Deviation\",\"unit\":\"\\u00b0\"},"
    "{\"name\":\"Deviation, Snell\",\"unit\":\"\\u00b0\"},{\"name\":\"Reflected\",\"unit\":\"%\"}],"
    "\"charts\":["
    "{\"title\":\"Prism deviation\",\"x\":\"Angle of incidence (\\u00b0)\",\"y\":\"Deviation (\\u00b0)\","
    "\"series\":[\"Traced\",\"Snell's law\"]},"
    "{\"title\":\"Reflection at the flat face\",\"x\":\"Angle inside the glass (\\u00b0)\","
    "\"y\":\"Reflected power (%)\",\"series\":[\"Traced\",\"Fresnel equations\"]}],"
    "\"equations\":["
    "{\"text\":\"n\\u2081 sin \\u03b8\\u2081 = n\\u2082 sin \\u03b8\\u2082\",\"metrics\":[2,4]},"
    "{\"text\":\"\\u03b4 = \\u03b8\\u2081 + asin(n sin(A \\u2212 asin(sin \\u03b8\\u2081 / n))) \\u2212 A\","
    "\"metrics\":[4,5,6]},"
    "{\"text\":\"R = \\u00bd(R\\u209b + R\\u209a),  R\\u209b = ((n\\u2081cos \\u03b8\\u2081 \\u2212 n\\u2082cos \\u03b8\\u2082)"
    "/(n\\u2081cos \\u03b8\\u2081 + n\\u2082cos \\u03b8\\u2082))\\u00b2\",\"metrics\":[7,3]}],"
    "\"autoplay\":{\"loop_s\":8.5,\"keys\":["
    "{\"t\":0,\"x\":3.87,\"y\":5.87,\"b\":0},"
    "{\"t\":0.4,\"x\":3.87,\"y\":5.87,\"b\":1},"
    "{\"t\":1.4,\"x\":3.87,\"y\":7.2,\"b\":1},"
    "{\"t\":2.2,\"x\":3.87,\"y\":5.87,\"b\":1},"
    "{\"t\":2.3,\"x\":3.87,\"y\":5.87,\"b\":0},"
    "{\"t\":2.8,\"x\":17.2,\"y\":8.0,\"b\":0},"
    "{\"t\":3.0,\"x\":17.2,\"y\":8.0,\"b\":2},"
    "{\"t\":4.0,\"x\":17.289,\"y\":8.328,\"b\":2},"
    "{\"t\":5.6,\"x\":17.03,\"y\":7.707,\"b\":2},"
    "{\"t\":6.6,\"x\":17.2,\"y\":8.0,\"b\":2},"
    "{\"t\":6.7,\"x\":17.2,\"y\":8.0,\"b\":0},"
    "{\"t\":8.5,\"x\":17.2,\"y\":8.0,\"b\":0}]}"
    "}";

/* Parameters live outside the state so they work before demo_init.
 * Order: min, max, value, default, restart, integer. */
static DemoParam g_param[P_COUNT] = {
    [P_TOOL] = {0.0f, 1.0f, 0.0f, 0.0f, 0, 1},
    [P_LIGHT] = {0.0f, 1.0f, 0.0f, 0.0f, 0, 1},
    [P_LAMBDA] = {380.0f, 780.0f, 532.0f, 532.0f, 0, 1},
    /* The index at the d line. Changing it shifts the whole Cauchy curve and
     * keeps B, so white light keeps the same spread of colours. */
    [P_INDEX] = {1.2f, 2.4f, 1.5168f, 1.5168f, 0, 0},
    [P_RAYS] = {1.0f, (float)MAX_BEAM_RAYS, 1.0f, 1.0f, 0, 1},
    [P_WIDTH] = {0.1f, 10.0f, 0.3f, 0.3f, 0, 0},
    [P_OVERLAY] = {0.0f, 1.0f, 0.0f, 0.0f, 0, 1}, /* "Inside view" toggle */
};

typedef struct Light {
    double x, y;  /* centre of the exit window */
    double angle; /* direction of the beam, radians */
} Light;

static struct {
    int      ready; /* a scene is loaded */
    int      scene;
    uint32_t seed;
    OptScene optics;
    Light    light;

    DemoPointerState ptr;
    int      grab;        /* GRAB_*                                       */
    int      grab_body;
    int      grab_rotate; /* 1: turning, 0: moving                        */
    int      grab_ref_ok; /* rotation reference angle taken               */
    double   grab_dx, grab_dy, grab_ref, grab_angle0;

    int      dirty;   /* geometry or a parameter changed: trace again     */
    int      restyle; /* only a highlight changed: repack, no trace       */
    int      fresh;   /* the picture changed since the last demo_frame    */
    int      seg_count, ray_items, tri_items, outline_items;
    float    trace_ms;
    double   sim_time;
    DemoFrame frame;

    /* The centre line of the beam, measured (see the top of this file). */
    int      beam_ok;      /* its marked surface was found                 */
    int      beam_direct;  /* it entered one flat face and left by another */
    int      beam_flat;    /* the marked surface is the flat face, from inside */
    int      beam_body, beam_f1, beam_f2;
    double   beam_inc, beam_dev, beam_theory, beam_reflect; /* degrees, % */
    double   beam_sinc;    /* incidence signed towards the apex, degrees   */
    /* The prism chart's faces: the beam's, or the last ones it had. */
    int      chart_ok, chart_body, chart_f1, chart_f2;
    int      dev_items, dev_ref_items, refl_items, refl_ref_items;
    int      normal_items, stub_items;
} g;

static OptRay     g_sources[MAX_SOURCE_RAYS];
static OptSegment g_segments[OPT_MAX_SEGMENTS];
static float      g_ray_data[OPT_MAX_SEGMENTS * DEMO_LINE_FLOATS];
static float      g_tri_data[MAX_OUTLINE * DEMO_TRI_FLOATS];
static float      g_outline_data[MAX_OUTLINE * DEMO_LINE_FLOATS];
static float      g_window_data[DEMO_LINE_FLOATS];
static float      g_light_data[DEMO_POINT_FLOATS];
static double     g_outline_xy[2 * OUTLINE_MAX_POINTS];
static OptSegment g_aseg[ANALYSIS_CAP];
static int        g_aseg_count;
static float      g_dev_xy[2 * CHART_PTS], g_dev_ref_xy[2 * SWEEP_N];
static float      g_refl_xy[2 * CHART_PTS], g_refl_ref_xy[2 * SWEEP_N];
static float      g_normal_data[MAX_HITS * DEMO_LINE_FLOATS];
static float      g_stub_data[2 * MAX_HITS * DEMO_LINE_FLOATS];

/* ---- Helpers ------------------------------------------------------------------------- */

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static double deg(double d) { return d * (OPT_PI / 180.0); }

static double wrap_angle(double a)
{
    a = fmod(a, 2.0 * OPT_PI);
    if (a > OPT_PI) a -= 2.0 * OPT_PI;
    if (a <= -OPT_PI) a += 2.0 * OPT_PI;
    return a;
}

static int param_int(int id) { return (int)floorf(g_param[id].value + 0.5f); }

/* Index at a wavelength for the current glass setting. */
static double glass_index(double lambda_nm)
{
    double l = lambda_nm * 1e-3, ld = LAMBDA_D_NM * 1e-3;
    return (double)g_param[P_INDEX].value + OPT_CAUCHY_B * (1.0 / (l * l) - 1.0 / (ld * ld));
}

static OptBody *add_body(void)
{
    OptScene *s = &g.optics;
    if (s->body_count >= OPT_MAX_BODIES) return NULL;
    return &s->body[s->body_count++];
}

/* ---- Scenes ---------------------------------------------------------------------------- */

static void set_light(double x, double y, double angle_deg)
{
    g.light.x = x;
    g.light.y = y;
    g.light.angle = deg(angle_deg);
}

static void load_scene(int scene)
{
    OptScene *s = &g.optics;
    memset(s, 0, sizeof *s);
    /* Rays that hit no glass run a little past the view. */
    s->box_x0 = -2.0;
    s->box_y0 = -2.0;
    s->box_x1 = WORLD_W + 2.0;
    s->box_y1 = WORLD_H + 2.0;
    OptBody *b;

    switch (scene) {
    case SCENE_PRISM: {
        /* Equilateral prism, side 7 cm, apex up. The light meets the left
         * face near minimum deviation for yellow light (incidence about
         * 49.3 degrees), so the spectrum leaves almost symmetrically. */
        const double side = 7.0, rho = side / sqrt(3.0);
        double tri[6] = {0.0, rho, -0.5 * side, -0.5 * rho, 0.5 * side, -0.5 * rho};
        b = add_body();
        opt_body_polygon(b, tri, 3);
        opt_body_place(b, 16.0, 8.5, 0.0);
        set_light(3.87, 5.87, 19.3);
        demo_kit_param_set(g_param, P_COUNT, P_RAYS, 1.0f);
        demo_kit_param_set(g_param, P_COUNT, P_WIDTH, 0.3f);
        break;
    }
    case SCENE_LENS:
        /* Biconvex lens, R = 12 cm both sides, 2 cm thick: rim at 4.8 cm,
         * focus about 11 cm behind it. A wide beam shows spherical
         * aberration at the edges, and white light shows the colours
         * focusing at slightly different places. */
        b = add_body();
        opt_body_lens(b, 12.0, 12.0, 2.0);
        opt_body_place(b, 13.0, 9.0, 0.0);
        set_light(2.5, 9.0, 0.0);
        demo_kit_param_set(g_param, P_COUNT, P_RAYS, 11.0f);
        demo_kit_param_set(g_param, P_COUNT, P_WIDTH, 6.0f);
        break;
    case SCENE_BLOCK: {
        /* A 10 x 4 cm block: the beam leaves parallel to how it came in,
         * shifted sideways, with faint copies from reflections inside. Then
         * a glass rod, which bends each ray by a different amount. */
        double rect[8] = {-5.0, -2.0, 5.0, -2.0, 5.0, 2.0, -5.0, 2.0};
        b = add_body();
        opt_body_polygon(b, rect, 4);
        opt_body_place(b, 14.0, 11.0, 0.0);
        b = add_body();
        opt_body_circle(b, 2.0);
        opt_body_place(b, 20.0, 4.2, 0.0);
        set_light(7.17, 16.21, -40.0);
        demo_kit_param_set(g_param, P_COUNT, P_RAYS, 3.0f);
        demo_kit_param_set(g_param, P_COUNT, P_WIDTH, 1.2f);
        break;
    }
    case SCENE_TIR:
    default:
        /* Half disc, flat face up. The light aims at the centre of the flat
         * face, so it enters the curved side square on and reaches the flat
         * face at 45 degrees, past the critical angle of 41.2: all of it
         * reflects. Turning the block about that centre (Rotate) changes
         * the angle while the light still enters square on. */
        b = add_body();
        opt_body_semicircle(b, 6.0);
        opt_body_place(b, 16.0, 10.5, 0.0);
        set_light(16.0 - 9.0 * sin(deg(45.0)), 10.5 - 9.0 * cos(deg(45.0)), 45.0);
        demo_kit_param_set(g_param, P_COUNT, P_RAYS, 1.0f);
        demo_kit_param_set(g_param, P_COUNT, P_WIDTH, 0.3f);
        break;
    }
}

/* ---- Tracing and packing ------------------------------------------------------------------ */

static void pack_rays(void)
{
    int m = 0;
    for (int i = 0; i < g.seg_count; i++) {
        const OptSegment *sg = &g_segments[i];
        double power = sg->is + sg->ip; /* every source starts at 1 */
        if (!(power > 0.0)) continue;
        if (sg->x0 == sg->x1 && sg->y0 == sg->y1) continue;
        float *f = &g_ray_data[m * DEMO_LINE_FLOATS];
        f[0] = (float)sg->x0;
        f[1] = (float)sg->y0;
        f[2] = (float)sg->x1;
        f[3] = (float)sg->y1;
        f[4] = (float)(RAY_WIDTH * sqrt(power > 1.0 ? 1.0 : power));
        f[5] = (float)clampd(((double)sg->lambda_nm - LAMBDA_MIN_NM) / LAMBDA_SPAN_NM, 0.0, 1.0);
        f[6] = (float)DEMO_STYLE_NORMAL;
        m++;
    }
    g.ray_items = m;
}

/* Glass fill as a fan from the mean of the outline points (all shapes here
 * are convex, so the fan stays inside), and the outline as lines. */
static void pack_glass(void)
{
    int tris = 0, lines = 0;
    for (int bi = 0; bi < g.optics.body_count; bi++) {
        const OptBody *b = &g.optics.body[bi];
        int n = opt_body_outline(b, ARC_STEP, g_outline_xy, OUTLINE_MAX_POINTS);
        if (n < 3) continue;
        double cx = 0.0, cy = 0.0;
        for (int i = 0; i < n; i++) {
            cx += g_outline_xy[2 * i];
            cy += g_outline_xy[2 * i + 1];
        }
        cx /= n;
        cy /= n;
        float style = (g.grab == GRAB_BODY && g.grab_body == bi) ? (float)DEMO_STYLE_SELECTED
                                                                  : (float)DEMO_STYLE_NORMAL;
        for (int i = 0; i < n && tris < MAX_OUTLINE && lines < MAX_OUTLINE; i++) {
            int j = (i + 1) % n;
            float ax = (float)g_outline_xy[2 * i], ay = (float)g_outline_xy[2 * i + 1];
            float bx = (float)g_outline_xy[2 * j], by = (float)g_outline_xy[2 * j + 1];
            float *t = &g_tri_data[tris * DEMO_TRI_FLOATS];
            t[0] = (float)cx;
            t[1] = (float)cy;
            t[2] = GLASS_VALUE;
            t[3] = (float)DEMO_STYLE_GHOST;
            t[4] = ax;
            t[5] = ay;
            t[6] = GLASS_VALUE;
            t[7] = (float)DEMO_STYLE_GHOST;
            t[8] = bx;
            t[9] = by;
            t[10] = GLASS_VALUE;
            t[11] = (float)DEMO_STYLE_GHOST;
            tris++;
            float *l = &g_outline_data[lines * DEMO_LINE_FLOATS];
            l[0] = ax;
            l[1] = ay;
            l[2] = bx;
            l[3] = by;
            l[4] = (float)OUTLINE_WIDTH;
            l[5] = GLASS_VALUE;
            l[6] = style;
            lines++;
        }
    }
    g.tri_items = tris;
    g.outline_items = lines;
}

static void pack_light(void)
{
    float style = (g.grab == GRAB_LIGHT || g.grab == GRAB_AIM) ? (float)DEMO_STYLE_SELECTED
                                                               : (float)DEMO_STYLE_NORMAL;
    double dx = cos(g.light.angle), dy = sin(g.light.angle);
    double half = 0.5 * (double)g_param[P_WIDTH].value;
    if (param_int(P_RAYS) <= 1 || half < 0.2) half = 0.2; /* keep the window visible */
    g_window_data[0] = (float)(g.light.x + dy * half);
    g_window_data[1] = (float)(g.light.y - dx * half);
    g_window_data[2] = (float)(g.light.x - dy * half);
    g_window_data[3] = (float)(g.light.y + dx * half);
    g_window_data[4] = (float)WINDOW_WIDTH;
    g_window_data[5] = 0.7f;
    g_window_data[6] = style;

    g_light_data[0] = (float)g.light.x;
    g_light_data[1] = (float)g.light.y;
    g_light_data[2] = (float)LIGHT_RADIUS;
    g_light_data[3] = (float)g.light.angle;
    g_light_data[4] = 1.0f;
    g_light_data[5] = style;
}

/* ---- Measuring traced rays (version 2 charts and metrics) ----------------------------------
 * As in test.c, every angle comes from segment end points and surface
 * normals from the shapes; the tracer is a black box. */

static double rad2deg(double r) { return r * (180.0 / OPT_PI); }

/* Wavelength the measurements use: the d line for white light (where the
 * index parameter is set), or the single colour. */
static double ref_lambda(void)
{
    return param_int(P_LIGHT) == 0 ? LAMBDA_D_NM : (double)g_param[P_LAMBDA].value;
}

static void seg_dir(const OptSegment *sg, double *dx, double *dy)
{
    double x = sg->x1 - sg->x0, y = sg->y1 - sg->y0, l = sqrt(x * x + y * y);
    *dx = l > 0.0 ? x / l : 0.0;
    *dy = l > 0.0 ? y / l : 0.0;
}

static double angle_between(double ax, double ay, double bx, double by)
{
    return atan2(fabs(ax * by - ay * bx), ax * bx + ay * by);
}

/* Outward unit normal of a glass edge at a point on it: a line's is on the
 * right of its direction (boundaries run anticlockwise); an arc's is radial,
 * outwards when it bulges out. */
static void edge_normal_at(const OptEdge *e, double px, double py, double *nx, double *ny)
{
    if (e->kind == OPT_EDGE_LINE) {
        double ex = e->x1 - e->x0, ey = e->y1 - e->y0, l = sqrt(ex * ex + ey * ey);
        *nx = ey / l;
        *ny = -ex / l;
    } else {
        double sgn = e->sweep >= 0.0 ? 1.0 : -1.0, vx = px - e->cx, vy = py - e->cy;
        double l = sqrt(vx * vx + vy * vy);
        *nx = sgn * vx / l;
        *ny = sgn * vy / l;
    }
}

/* One unpolarised ray at the reference wavelength, every branch kept, the
 * tree cut after `depth` surfaces; into g_aseg. */
static int trace_one(double x, double y, double dx, double dy, int depth)
{
    OptRay r;
    r.x = x;
    r.y = y;
    r.dx = dx;
    r.dy = dy;
    r.is = 0.5;
    r.ip = 0.5;
    r.lambda_nm = ref_lambda();
    OptConfig cfg;
    cfg.min_strength = 0.0;
    cfg.max_depth = depth;
    cfg.cap = ANALYSIS_CAP;
    g_aseg_count = opt_trace(&g.optics, &r, 1, &cfg, g_aseg, NULL);
    return g_aseg_count;
}

static int root_segment(void)
{
    for (int i = 0; i < g_aseg_count; i++)
        if (g_aseg[i].parent < 0) return i;
    return -1;
}

/* The child of `parent` that crossed the surface with normal (nx, ny)
 * (crosses = 1, refracted) or turned back (crosses = 0, reflected), judged by
 * geometry alone: a ray that crossed still moves the same way along the
 * normal. -1 if there is none. */
static int child_of(int parent, double nx, double ny, int crosses)
{
    if (parent < 0) return -1;
    double pdx, pdy;
    seg_dir(&g_aseg[parent], &pdx, &pdy);
    int p_side = pdx * nx + pdy * ny > 0.0;
    for (int i = 0; i < g_aseg_count; i++) {
        if (g_aseg[i].parent != parent) continue;
        double cdx, cdy;
        seg_dir(&g_aseg[i], &cdx, &cdy);
        int c_side = cdx * nx + cdy * ny > 0.0;
        if ((c_side == p_side) == (crosses != 0)) return i;
    }
    return -1;
}

static double power(const OptSegment *sg) { return sg->is + sg->ip; }

/* Outward normal of the surface a segment ends on, at its end point. */
static void end_normal(const OptSegment *sg, double *nx, double *ny)
{
    const OptEdge *e = &g.optics.body[sg->end_body].world[sg->end_edge];
    edge_normal_at(e, sg->x1, sg->y1, nx, ny);
}

/* Unit vector along line edge f1 towards the point where it meets line
 * edge f2 (their shared corner, or where their lines cross); 0 if parallel.
 * A ray whose part along the face points this way bends towards the base. */
static void towards_apex(const OptBody *b, int f1, int f2, double *tx, double *ty)
{
    const OptEdge *a = &b->world[f1], *c = &b->world[f2];
    double ax = a->x1 - a->x0, ay = a->y1 - a->y0, cx = c->x1 - c->x0, cy = c->y1 - c->y0;
    double den = ax * cy - ay * cx, la = sqrt(ax * ax + ay * ay);
    *tx = 0.0;
    *ty = 0.0;
    if (fabs(den) < 1e-12 * la * sqrt(cx * cx + cy * cy)) return;
    double s = ((c->x0 - a->x0) * cy - (c->y0 - a->y0) * cx) / den; /* along a, 0..1 on the edge */
    double mx = 0.5 * (a->x0 + a->x1), my = 0.5 * (a->y0 + a->y1);
    double px = a->x0 + s * ax, py = a->y0 + s * ay;
    double vx = px - mx, vy = py - my, lv = sqrt(vx * vx + vy * vy);
    if (lv > 0.0) {
        *tx = vx / lv;
        *ty = vy / lv;
    }
}

/* Angle between two flat faces, as a prism's apex angle: pi minus the angle
 * between their outward normals (0 for parallel faces). */
static double apex_angle(const OptBody *b, int f1, int f2)
{
    double n1x, n1y, n2x, n2y;
    edge_normal_at(&b->world[f1], 0.0, 0.0, &n1x, &n1y);
    edge_normal_at(&b->world[f2], 0.0, 0.0, &n2x, &n2y);
    return OPT_PI - angle_between(n1x, n1y, n2x, n2y);
}

/* Deviation by Snell's law through two flat faces at angle A, for a signed
 * incidence i (positive when the ray runs towards the apex): the ray bends
 * by i - r at the first face and by e - (A - r) at the second, so
 * delta = i + e - A with sin r = sin i / n and sin e = n sin(A - r).
 * NAN when the second face reflects it totally. */
static double snell_deviation(double i, double a, double n)
{
    double r = asin(sin(i) / n), arg = n * sin(a - r);
    if (!(fabs(arg) <= 1.0)) return NAN;
    return i + asin(arg) - a;
}

/* Reflected power of unpolarised light at one surface, from the Fresnel
 * equations written out here (not the tracer's opt_fresnel), so the chart's
 * reference is independent of the code it checks. 1 past the critical angle. */
static double fresnel_unpolarised(double n1, double n2, double cos_i)
{
    double sin_t = n1 / n2 * sqrt(1.0 - cos_i * cos_i);
    if (sin_t >= 1.0) return 1.0;
    double cos_t = sqrt(1.0 - sin_t * sin_t);
    double rs = (n1 * cos_i - n2 * cos_t) / (n1 * cos_i + n2 * cos_t);
    double rp = (n2 * cos_i - n1 * cos_t) / (n2 * cos_i + n1 * cos_t);
    return 0.5 * (rs * rs + rp * rp);
}

/* The line edge of body 0 for the flat-face chart, or -1. */
static int flat_face(void)
{
    if (g.optics.body_count < 1) return -1;
    const OptBody *b = &g.optics.body[0];
    for (int e = 0; e < b->edge_count; e++)
        if (b->world[e].kind == OPT_EDGE_LINE) return e;
    return -1;
}

/* Measure the centre line of the beam. Marked surface: where it enters glass
 * or, in the total internal reflection scene, the flat face it meets from
 * inside. Deviation: between the ray coming in and the ray leaving glass,
 * when it goes in through one flat face and straight out through another. */
static void analyse_beam(void)
{
    g.beam_ok = 0;
    g.beam_direct = 0;
    g.beam_flat = 0;
    g.beam_inc = g.beam_dev = g.beam_theory = g.beam_reflect = g.beam_sinc = 0.0;
    trace_one(g.light.x, g.light.y, cos(g.light.angle), sin(g.light.angle), 3);
    int root = root_segment();
    if (root < 0 || g_aseg[root].end_body < 0) return;
    const OptSegment *rs = &g_aseg[root];
    double dx, dy, nx, ny;
    seg_dir(rs, &dx, &dy);
    end_normal(rs, &nx, &ny);
    if (dx * nx + dy * ny >= 0.0) return; /* starts inside glass */
    int refl = child_of(root, nx, ny, 0), inside = child_of(root, nx, ny, 1);
    g.beam_ok = 1;
    g.beam_inc = rad2deg(angle_between(-dx, -dy, nx, ny));
    g.beam_reflect = refl >= 0 ? 100.0 * power(&g_aseg[refl]) / power(rs) : 0.0;
    if (inside < 0 || g_aseg[inside].end_body != rs->end_body) return;

    const OptSegment *in = &g_aseg[inside];
    double idx, idy, mx, my;
    seg_dir(in, &idx, &idy);
    end_normal(in, &mx, &my);
    int leave = child_of(inside, mx, my, 1);
    const OptBody *b = &g.optics.body[rs->end_body];
    const int f1 = rs->end_edge, f2 = in->end_edge;
    if (g.scene == SCENE_TIR && b->world[f2].kind == OPT_EDGE_LINE) {
        /* The flat face, met from inside: its angle and what it reflects. */
        int back = child_of(inside, mx, my, 0);
        g.beam_flat = 1;
        g.beam_inc = rad2deg(angle_between(idx, idy, mx, my));
        g.beam_reflect = back >= 0 ? 100.0 * power(&g_aseg[back]) / power(in) : 0.0;
    }
    if (leave < 0 || f2 == f1) return;
    double ldx, ldy;
    seg_dir(&g_aseg[leave], &ldx, &ldy);
    g.beam_direct = 1;
    g.beam_body = rs->end_body;
    g.beam_f1 = f1;
    g.beam_f2 = f2;
    /* Deviation and its Snell's-law value only through two flat faces, where
     * the formula holds; through a curved face or after a reflection both
     * stay 0 rather than show a number that means something else. */
    if (b->world[f1].kind == OPT_EDGE_LINE && b->world[f2].kind == OPT_EDGE_LINE) {
        g.beam_dev = rad2deg(angle_between(dx, dy, ldx, ldy));
        double tx, ty;
        towards_apex(b, f1, f2, &tx, &ty);
        const double inc = angle_between(-dx, -dy, nx, ny);
        const double sign = dx * tx + dy * ty < 0.0 ? -1.0 : 1.0;
        g.beam_sinc = rad2deg(sign * inc);
        const double th = snell_deviation(sign * inc, apex_angle(b, f1, f2), opt_index(b, ref_lambda()));
        g.beam_theory = isfinite(th) ? rad2deg(fabs(th)) : 0.0;
    }
}

/* Inserts the stem marking the current beam, at x, into a sweep of n points
 * sorted by x: up from `floor` to y and back. Returns the new count. */
static int add_stem(float *xy, int n, double x, double y, double floor_y)
{
    int k = 0;
    while (k < n && xy[2 * k] < x) k++;
    for (int j = n - 1; j >= k; j--) {
        xy[2 * (j + 3)] = xy[2 * j];
        xy[2 * (j + 3) + 1] = xy[2 * j + 1];
    }
    const float px[3] = { (float)x, (float)x, (float)x };
    const float py[3] = { (float)y, (float)floor_y, (float)y };
    for (int j = 0; j < 3; j++) {
        xy[2 * (k + j)] = px[j];
        xy[2 * (k + j) + 1] = py[j];
    }
    return n + 3;
}

/* Prism chart: single rays at the midpoint of the entry face, incidence
 * 0 .. 89.5 degrees towards the apex, kept when they leave through the other
 * face; theory by snell_deviation for the same faces and index. */
static void sweep_prism(void)
{
    g.dev_items = g.dev_ref_items = 0;
    if (g.beam_direct && g.optics.body[g.beam_body].world[g.beam_f1].kind == OPT_EDGE_LINE &&
        g.optics.body[g.beam_body].world[g.beam_f2].kind == OPT_EDGE_LINE) {
        g.chart_ok = 1;
        g.chart_body = g.beam_body;
        g.chart_f1 = g.beam_f1;
        g.chart_f2 = g.beam_f2;
    }
    if (!g.chart_ok || g.chart_body >= g.optics.body_count) return;
    const OptBody *b = &g.optics.body[g.chart_body];
    const OptEdge *e1 = &b->world[g.chart_f1];
    const double n = opt_index(b, ref_lambda()), a = apex_angle(b, g.chart_f1, g.chart_f2);
    double nx, ny, tx, ty;
    edge_normal_at(e1, 0.0, 0.0, &nx, &ny);
    towards_apex(b, g.chart_f1, g.chart_f2, &tx, &ty);
    const double mx = 0.5 * (e1->x0 + e1->x1), my = 0.5 * (e1->y0 + e1->y1);
    double lo = INFINITY;
    for (int k = 0; k < SWEEP_N; k++) {
        const double i = (k * SWEEP_STEP) * (OPT_PI / 180.0);
        const double dx = -cos(i) * nx + sin(i) * tx, dy = -cos(i) * ny + sin(i) * ty;
        const double th = snell_deviation(i, a, n);
        if (isfinite(th)) {
            g_dev_ref_xy[2 * g.dev_ref_items] = (float)(k * SWEEP_STEP);
            g_dev_ref_xy[2 * g.dev_ref_items + 1] = (float)rad2deg(th);
            g.dev_ref_items++;
            if (rad2deg(th) < lo) lo = rad2deg(th);
        }
        trace_one(mx - 5.0 * dx, my - 5.0 * dy, dx, dy, 2);
        int root = root_segment();
        if (root < 0 || g_aseg[root].end_body != g.chart_body || g_aseg[root].end_edge != g.chart_f1) continue;
        int inside = child_of(root, nx, ny, 1);
        if (inside < 0 || g_aseg[inside].end_body != g.chart_body || g_aseg[inside].end_edge != g.chart_f2)
            continue;
        double n2x, n2y;
        end_normal(&g_aseg[inside], &n2x, &n2y);
        int leave = child_of(inside, n2x, n2y, 1);
        if (leave < 0) continue;
        double ldx, ldy;
        seg_dir(&g_aseg[leave], &ldx, &ldy);
        const double dev = rad2deg(angle_between(dx, dy, ldx, ldy));
        g_dev_xy[2 * g.dev_items] = (float)(k * SWEEP_STEP);
        g_dev_xy[2 * g.dev_items + 1] = (float)dev;
        g.dev_items++;
        if (dev < lo) lo = dev;
    }
    /* The stem, when the beam crosses exactly these two faces. */
    if (g.beam_direct && g.beam_body == g.chart_body && g.beam_f1 == g.chart_f1 &&
        g.beam_f2 == g.chart_f2 && g.dev_items > 0 && isfinite(lo) && g.beam_sinc > 0.0)
        g.dev_items = add_stem(g_dev_xy, g.dev_items, g.beam_sinc, g.beam_dev, floor(lo) - 3.0);
}

/* Flat-face chart (total internal reflection scene): rays aimed at the centre
 * of the half disc's flat face, so they enter the curved side square on and
 * meet the flat face from inside at 0 .. 89.5 degrees. Reflected power over
 * the power arriving, against the Fresnel equations. */
static void sweep_flat_face(void)
{
    g.refl_items = g.refl_ref_items = 0;
    int f = flat_face();
    if (f < 0) return;
    const OptBody *b = &g.optics.body[0];
    const OptEdge *e = &b->world[f];
    const double n = opt_index(b, ref_lambda());
    double nx, ny;
    edge_normal_at(e, 0.0, 0.0, &nx, &ny);
    double tx = e->x1 - e->x0, ty = e->y1 - e->y0, tl = sqrt(tx * tx + ty * ty);
    tx /= tl;
    ty /= tl;
    const double cx = 0.5 * (e->x0 + e->x1), cy = 0.5 * (e->y0 + e->y1);
    for (int k = 0; k < SWEEP_N; k++) {
        const double th = (k * SWEEP_STEP) * (OPT_PI / 180.0);
        g_refl_ref_xy[2 * k] = (float)(k * SWEEP_STEP);
        g_refl_ref_xy[2 * k + 1] = (float)(100.0 * fresnel_unpolarised(n, 1.0, cos(th)));
        g.refl_ref_items++;

        const double dx = cos(th) * nx + sin(th) * tx, dy = cos(th) * ny + sin(th) * ty;
        trace_one(cx - 9.0 * dx, cy - 9.0 * dy, dx, dy, 2);
        int root = root_segment();
        if (root < 0 || g_aseg[root].end_body != 0) continue;
        double rnx, rny;
        end_normal(&g_aseg[root], &rnx, &rny);
        int inside = child_of(root, rnx, rny, 1);
        if (inside < 0 || g_aseg[inside].end_body != 0 || g_aseg[inside].end_edge != f) continue;
        int back = child_of(inside, nx, ny, 0);
        const double r = back >= 0 ? power(&g_aseg[back]) / power(&g_aseg[inside]) : 0.0;
        g_refl_xy[2 * g.refl_items] = (float)(k * SWEEP_STEP);
        g_refl_xy[2 * g.refl_items + 1] = (float)(100.0 * r);
        g.refl_items++;
    }
    if (g.beam_flat && g.refl_items > 0)
        g.refl_items = add_stem(g_refl_xy, g.refl_items, g.beam_inc, g.beam_reflect, 0.0);
}

static float *put_seg(float *o, double xa, double ya, double xb, double yb, double width, float value,
                      int style)
{
    o[0] = (float)xa;
    o[1] = (float)ya;
    o[2] = (float)xb;
    o[3] = (float)yb;
    o[4] = (float)width;
    o[5] = value;
    o[6] = (float)style;
    return o + DEMO_LINE_FLOATS;
}

/* Inside view: at every surface a ray meets with at least 2% of its power
 * (for white light, the band nearest the d line only, or 32 colours would
 * draw the same marks), the surface normal, and stubs along the reflected
 * and the refracted ray whose lengths show the Fresnel split of that ray's
 * own s and p power: red for reflected, green for refracted, length
 * STUB_LEN * sqrt(share), as the rays themselves. */
static void pack_overlay(void)
{
    g.normal_items = g.stub_items = 0;
    if (param_int(P_OVERLAY) == 0) return;
    const int white = param_int(P_LIGHT) == 0;
    const float lam = white ? (float)(LAMBDA_MIN_NM + LAMBDA_SPAN_NM * 16.5 / WHITE_SAMPLES)
                            : (float)g_param[P_LAMBDA].value;
    float *no = g_normal_data, *so = g_stub_data;
    for (int i = 0; i < g.seg_count && g.normal_items < MAX_HITS; i++) {
        const OptSegment *sg = &g_segments[i];
        if (sg->end_body < 0 || sg->end_edge < 0 || sg->lambda_nm != lam) continue;
        if (!(power(sg) >= OVERLAY_MIN) || (sg->x0 == sg->x1 && sg->y0 == sg->y1)) continue;
        double dx, dy, nx, ny;
        seg_dir(sg, &dx, &dy);
        end_normal(sg, &nx, &ny);
        const double px = sg->x1, py = sg->y1;
        no = put_seg(no, px - NORMAL_HALF * nx, py - NORMAL_HALF * ny, px + NORMAL_HALF * nx,
                     py + NORMAL_HALF * ny, NORMAL_WIDTH, 0.6f, DEMO_STYLE_DASHED);
        g.normal_items++;

        const double nb = opt_index(&g.optics.body[sg->end_body], (double)sg->lambda_nm);
        const double cos_o = dx * nx + dy * ny;
        const double n1 = cos_o < 0.0 ? 1.0 : nb, n2 = cos_o < 0.0 ? nb : 1.0;
        const double fx = cos_o < 0.0 ? nx : -nx, fy = cos_o < 0.0 ? ny : -ny; /* incoming side */
        double cos_i = fabs(cos_o);
        if (cos_i > 1.0) cos_i = 1.0;
        OptFresnel fr;
        opt_fresnel(n1, n2, cos_i, &fr);
        const double r = (sg->is * fr.rs + sg->ip * fr.rp) / power(sg);
        const double rx = dx + 2.0 * cos_i * fx, ry = dy + 2.0 * cos_i * fy;
        const double lr = STUB_LEN * sqrt(r);
        so = put_seg(so, px, py, px + lr * rx, py + lr * ry, STUB_WIDTH, 1.0f, DEMO_STYLE_NORMAL);
        g.stub_items++;
        if (!fr.tir) {
            const double eta = n1 / n2, k = eta * cos_i - fr.cos_t;
            double tx = eta * dx + k * fx, ty = eta * dy + k * fy, tl = sqrt(tx * tx + ty * ty);
            const double lt = STUB_LEN * sqrt(1.0 - r < 0.0 ? 0.0 : 1.0 - r);
            if (tl > 0.0) {
                so = put_seg(so, px, py, px + lt * tx / tl, py + lt * ty / tl, STUB_WIDTH, 0.0f,
                             DEMO_STYLE_NORMAL);
                g.stub_items++;
            }
        }
    }
}

static void retrace(void)
{
    double t0 = demo_kit_now_ms();

    /* Every piece shares the glass setting: n(lambda) = A + B / lambda^2
     * with B from the spec and A chosen so that n(587.56 nm) is the
     * parameter. At the default 1.5168 this gives A = 1.50464, the spec's
     * 1.5046 to its four decimals. */
    double ld = LAMBDA_D_NM * 1e-3;
    double a = (double)g_param[P_INDEX].value - OPT_CAUCHY_B / (ld * ld);
    for (int i = 0; i < g.optics.body_count; i++) {
        g.optics.body[i].cauchy_a = a;
        g.optics.body[i].cauchy_b = OPT_CAUCHY_B;
    }

    int rays = param_int(P_RAYS);
    if (rays < 1) rays = 1;
    if (rays > MAX_BEAM_RAYS) rays = MAX_BEAM_RAYS;
    int white = param_int(P_LIGHT) == 0;
    int colours = white ? WHITE_SAMPLES : 1;
    double width = (double)g_param[P_WIDTH].value;
    double dx = cos(g.light.angle), dy = sin(g.light.angle);
    int n = 0;
    for (int k = 0; k < rays; k++) {
        /* Rays spread evenly across the window, perpendicular to the beam. */
        double off = rays > 1 ? width * ((double)k / (double)(rays - 1) - 0.5) : 0.0;
        for (int c = 0; c < colours; c++) {
            OptRay *r = &g_sources[n++];
            r->x = g.light.x - dy * off;
            r->y = g.light.y + dx * off;
            r->dx = dx;
            r->dy = dy;
            r->is = 0.5; /* unpolarised */
            r->ip = 0.5;
            /* White: the centres of 32 equal bands across 380..780 nm. */
            r->lambda_nm = white ? LAMBDA_MIN_NM + LAMBDA_SPAN_NM * ((double)c + 0.5) / colours
                                 : (double)g_param[P_LAMBDA].value;
        }
    }

    OptConfig cfg;
    cfg.min_strength = MIN_STRENGTH;
    cfg.max_depth = OPT_MAX_DEPTH;
    cfg.cap = OPT_MAX_SEGMENTS;
    g.seg_count = opt_trace(&g.optics, g_sources, n, &cfg, g_segments, NULL);

    pack_rays();
    pack_glass();
    pack_light();
    analyse_beam();
    if (g.scene == SCENE_PRISM) sweep_prism();
    if (g.scene == SCENE_TIR) sweep_flat_face();
    pack_overlay();
    g.trace_ms = (float)(demo_kit_now_ms() - t0);
    g.dirty = 0;
    g.restyle = 0;
    g.fresh = 1;
}

/* Bring the packed layers up to date: trace again if anything moved, or
 * only repack the glass and the light if just a highlight changed. */
static void refresh(void)
{
    if (g.dirty) {
        retrace();
    } else if (g.restyle) {
        pack_glass();
        pack_light();
        g.restyle = 0;
        g.fresh = 1;
    }
}

/* ---- Pointer tools (IF-1, IF-2) -------------------------------------------------------------- */

static void start_grab(double x, double y, int buttons)
{
    /* The secondary button always turns, whatever tool is chosen. */
    int rotate = param_int(P_TOOL) == TOOL_ROTATE || buttons == DEMO_BUTTON_SECONDARY;
    g.grab = GRAB_NONE;
    g.grab_rotate = rotate;
    g.grab_ref_ok = 0;
    if (hypot(x - g.light.x, y - g.light.y) <= PICK_LIGHT) {
        g.grab = GRAB_LIGHT;
        g.grab_dx = g.light.x - x;
        g.grab_dy = g.light.y - y;
        return;
    }
    /* Topmost piece first: later pieces are drawn over earlier ones. */
    for (int i = g.optics.body_count - 1; i >= 0; i--) {
        const OptBody *b = &g.optics.body[i];
        if (opt_body_contains(b, x, y)) {
            g.grab = GRAB_BODY;
            g.grab_body = i;
            g.grab_dx = b->x - x;
            g.grab_dy = b->y - y;
            g.grab_angle0 = b->angle;
            if (hypot(x - b->x, y - b->y) >= ROTATE_MIN_R) {
                g.grab_ref = atan2(y - b->y, x - b->x);
                g.grab_ref_ok = 1;
            }
            return;
        }
    }
    /* Turning on empty space aims the light at the pointer. */
    if (rotate) g.grab = GRAB_AIM;
}

static void drag_to(double x, double y)
{
    const double x_lo = EDGE_MARGIN, x_hi = WORLD_W - EDGE_MARGIN;
    const double y_lo = EDGE_MARGIN, y_hi = WORLD_H - EDGE_MARGIN;
    if (g.grab == GRAB_LIGHT && !g.grab_rotate) {
        double nx = clampd(x + g.grab_dx, x_lo, x_hi), ny = clampd(y + g.grab_dy, y_lo, y_hi);
        if (nx != g.light.x || ny != g.light.y) {
            g.light.x = nx;
            g.light.y = ny;
            g.dirty = 1;
        }
    } else if (g.grab == GRAB_AIM || (g.grab == GRAB_LIGHT && g.grab_rotate)) {
        /* Aim the light at the pointer once it is clear of the light. */
        double vx = x - g.light.x, vy = y - g.light.y;
        if (hypot(vx, vy) < ROTATE_MIN_R) return;
        double a = atan2(vy, vx);
        if (a != g.light.angle) {
            g.light.angle = a;
            g.dirty = 1;
        }
    } else if (g.grab == GRAB_BODY && g.grab_body < g.optics.body_count) {
        OptBody *b = &g.optics.body[g.grab_body];
        if (!g.grab_rotate) {
            double nx = clampd(x + g.grab_dx, x_lo, x_hi), ny = clampd(y + g.grab_dy, y_lo, y_hi);
            if (nx != b->x || ny != b->y) {
                opt_body_place(b, nx, ny, b->angle);
                g.dirty = 1;
            }
        } else {
            /* Turn by the change in the pointer's angle about the piece's
             * origin. A press too near the origin takes its reference
             * angle later, once the pointer has moved clear. */
            double vx = x - b->x, vy = y - b->y;
            if (hypot(vx, vy) < ROTATE_MIN_R) return;
            double a = atan2(vy, vx);
            if (!g.grab_ref_ok) {
                g.grab_ref = a;
                g.grab_angle0 = b->angle;
                g.grab_ref_ok = 1;
                return;
            }
            double na = wrap_angle(g.grab_angle0 + (a - g.grab_ref));
            if (na != b->angle) {
                opt_body_place(b, b->x, b->y, na);
                g.dirty = 1;
            }
        }
    }
}

/* Once per demo_advance, from the pointer state gathered since the last one. */
static void apply_pointer(void)
{
    DemoPointerState *p = &g.ptr;
    int before = g.grab;
    if (p->pressed) start_grab(p->press_x, p->press_y, p->press_buttons);
    if (g.grab != GRAB_NONE && (p->down || p->released)) drag_to(p->x, p->y);
    if (p->released && !p->down) g.grab = GRAB_NONE;
    /* Grabbing or letting go changes the highlight. */
    if (g.grab != before) g.restyle = 1;
    demo_kit_pointer_consume(p);
}

/* ---- The interface ----------------------------------------------------------------------------- */

int demo_abi(void) { return DEMO_ABI; }

const char *demo_info(void) { return INFO; }

int demo_init(uint32_t seed, int scene)
{
    if (scene < 0 || scene >= SCENE_COUNT) return 0;
    /* Nothing here is random; the seed is kept only for Reset. */
    g.seed = seed;
    g.scene = scene;
    load_scene(scene);
    g.chart_ok = 0; /* the first trace takes the prism chart's faces from the beam */
    g.grab = GRAB_NONE;
    g.grab_ref_ok = 0;
    g.sim_time = 0.0;
    g.trace_ms = 0.0f;
    g.ready = 1;
    g.dirty = 1;
    g.restyle = 0;
    g.fresh = 1;
    return 1;
}

float demo_advance(float seconds, float budget_ms)
{
    (void)budget_ms; /* no steps to cut short; a trace is one indivisible job */
    if (!g.ready) return 0.0f;
    apply_pointer();
    refresh();
    /* No physics runs, but time passes at full speed: report it so the
     * page's speed readout shows 1x rather than a stall. */
    if (!(seconds > 0.0f)) return 0.0f; /* also rejects NaN */
    float s = seconds > (float)DEMO_KIT_MAX_FRAME ? (float)DEMO_KIT_MAX_FRAME : seconds;
    g.sim_time += s;
    return s;
}

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id != 0) return; /* one pointer drives the tools */
    demo_kit_pointer(&g.ptr, x, y, buttons);
}

void demo_set_param(int id, float value)
{
    if (demo_kit_param_set(g_param, P_COUNT, id, value) && id != P_TOOL) g.dirty = 1;
}

float demo_get_param(int id) { return demo_kit_param_get(g_param, P_COUNT, id); }

void demo_action(int id)
{
    if (id == 0 && g.ready) { /* Reset: the scene as loaded, but the clock runs on */
        const double t = g.sim_time; /* sim_time counts from demo_init only (demo.h) */
        demo_init(g.seed, g.scene);
        g.sim_time = t;
    }
}

const DemoFrame *demo_frame(void)
{
    DemoFrame *f = &g.frame;
    /* Shown 12% closer, centred on the bench; rays still run to the world's edges. */
    const float zoom = 0.88f;
    f->view[0] = 0.5f * (float)WORLD_W * (1.0f - zoom);
    f->view[1] = 0.5f * (float)WORLD_H * (1.0f - zoom);
    f->view[2] = f->view[0] + (float)WORLD_W * zoom;
    f->view[3] = f->view[1] + (float)WORLD_H * zoom;
    f->metric_count = M_COUNT; /* always matches the "metrics" list */
    f->chart_count = 0;
    for (int i = 0; i < M_COUNT; i++) f->metrics[i] = 0.0f;
    if (!g.ready) {
        f->changed = 0;
        f->layer_count = 0;
        f->sim_time = 0.0f;
        return f;
    }
    refresh();
    f->changed = g.fresh;
    g.fresh = 0;
    f->sim_time = (float)g.sim_time;

    double lambda = param_int(P_LIGHT) == 0 ? LAMBDA_D_NM : (double)g_param[P_LAMBDA].value;
    double n = glass_index(lambda);
    f->metrics[M_SEGMENTS] = (float)g.seg_count;
    f->metrics[M_TRACE_MS] = g.trace_ms;
    f->metrics[M_INDEX] = (float)n;
    f->metrics[M_CRITICAL] = n > 1.0 ? (float)(asin(1.0 / n) * (180.0 / OPT_PI)) : 90.0f;
    f->metrics[M_INCIDENCE] = (float)g.beam_inc;
    f->metrics[M_DEVIATION] = (float)g.beam_dev;
    f->metrics[M_DEV_THEORY] = (float)g.beam_theory;
    f->metrics[M_REFLECT] = (float)g.beam_reflect;

    if (g.scene == SCENE_PRISM && g.chart_ok) {
        DemoChart *c = demo_kit_chart(f, C_DEVIATION, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, g_dev_xy, g.dev_items);
        demo_kit_chart_series(c, g_dev_ref_xy, g.dev_ref_items);
    } else if (g.scene == SCENE_TIR && g.refl_ref_items > 0) {
        DemoChart *c = demo_kit_chart(f, C_REFLECTION, 0.0f, 0.0f, 90.0f, 105.0f);
        demo_kit_chart_series(c, g_refl_xy, g.refl_items);
        demo_kit_chart_series(c, g_refl_ref_xy, g.refl_ref_items);
    }

    f->layer_count = L_COUNT;
    demo_kit_layer(&f->layers[L_GLASS], DEMO_TRIANGLES, g.tri_items, g_tri_data, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&f->layers[L_RAYS], DEMO_LINES, g.ray_items, g_ray_data, DEMO_PAL_SPECTRUM,
                   DEMO_FLAG_ADDITIVE);
    demo_kit_layer(&f->layers[L_OUTLINE], DEMO_LINES, g.outline_items, g_outline_data,
                   DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&f->layers[L_WINDOW], DEMO_LINES, 1, g_window_data, DEMO_PAL_MONO, 0);
    demo_kit_layer(&f->layers[L_LIGHT], DEMO_POINTS, 1, g_light_data, DEMO_PAL_MONO, DEMO_FLAG_RING);
    if (g.normal_items > 0) {
        demo_kit_layer(&f->layers[f->layer_count++], DEMO_LINES, g.normal_items, g_normal_data, DEMO_PAL_MONO, 0);
        demo_kit_layer(&f->layers[f->layer_count++], DEMO_LINES, g.stub_items, g_stub_data, DEMO_PAL_STRESS, 0);
    }
    return f;
}
