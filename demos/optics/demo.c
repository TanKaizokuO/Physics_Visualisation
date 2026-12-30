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

/* MATERIAL palette entry for glass: round(value * 15) = 5. */
#define GLASS_VALUE (5.0f / 15.0f)

#define OUTLINE_MAX_POINTS 1024
#define MAX_OUTLINE (OPT_MAX_BODIES * OUTLINE_MAX_POINTS)

enum { P_TOOL, P_LIGHT, P_LAMBDA, P_INDEX, P_RAYS, P_WIDTH, P_COUNT };
enum { TOOL_MOVE = 0, TOOL_ROTATE = 1 };
enum { SCENE_PRISM, SCENE_LENS, SCENE_BLOCK, SCENE_TIR, SCENE_COUNT };
enum { L_GLASS, L_RAYS, L_OUTLINE, L_WINDOW, L_LIGHT, L_COUNT };
enum { M_SEGMENTS, M_TRACE_MS, M_INDEX, M_CRITICAL, M_COUNT };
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
    "\"max\":10,\"step\":0.1,\"default\":0.3,\"restart\":false}"
    "],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Move\",\"hint\":\"Drag the light or a piece of glass\"},"
    "{\"id\":1,\"name\":\"Rotate\",\"hint\":\"Drag to turn the glass, or to aim the light\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Reset\"}],"
    "\"metrics\":[{\"name\":\"Ray segments\",\"unit\":\"\"},{\"name\":\"Trace\",\"unit\":\"ms\"},"
    "{\"name\":\"Index\",\"unit\":\"\"},{\"name\":\"Critical angle\",\"unit\":\"\\u00b0\"}]"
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
} g;

static OptRay     g_sources[MAX_SOURCE_RAYS];
static OptSegment g_segments[OPT_MAX_SEGMENTS];
static float      g_ray_data[OPT_MAX_SEGMENTS * DEMO_LINE_FLOATS];
static float      g_tri_data[MAX_OUTLINE * DEMO_TRI_FLOATS];
static float      g_outline_data[MAX_OUTLINE * DEMO_LINE_FLOATS];
static float      g_window_data[DEMO_LINE_FLOATS];
static float      g_light_data[DEMO_POINT_FLOATS];
static double     g_outline_xy[2 * OUTLINE_MAX_POINTS];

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
    f->view[0] = 0.0f;
    f->view[1] = 0.0f;
    f->view[2] = (float)WORLD_W;
    f->view[3] = (float)WORLD_H;
    f->metric_count = M_COUNT; /* always matches the "metrics" list */
    f->chart_count = 0;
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

    f->layer_count = L_COUNT;
    demo_kit_layer(&f->layers[L_GLASS], DEMO_TRIANGLES, g.tri_items, g_tri_data, DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&f->layers[L_RAYS], DEMO_LINES, g.ray_items, g_ray_data, DEMO_PAL_SPECTRUM,
                   DEMO_FLAG_ADDITIVE);
    demo_kit_layer(&f->layers[L_OUTLINE], DEMO_LINES, g.outline_items, g_outline_data,
                   DEMO_PAL_MATERIAL, 0);
    demo_kit_layer(&f->layers[L_WINDOW], DEMO_LINES, 1, g_window_data, DEMO_PAL_MONO, 0);
    demo_kit_layer(&f->layers[L_LIGHT], DEMO_POINTS, 1, g_light_data, DEMO_PAL_MONO, DEMO_FLAG_RING);
    return f;
}
