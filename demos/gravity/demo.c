/* demo.c: the gravity demo, adapting the N-body physics in nbody.c and the
 * scenes in scenes.c to the interface in shared/demo.h.
 *
 *   - All state is static; nothing is allocated (MEM-2). The quadtree's
 *     nodes come from a static pool in nbody.c.
 *   - Parameters live in a demo_kit table, so they work before demo_init.
 *   - demo_advance applies pointer input once (IF-2), then runs whole fixed
 *     steps of 1/60 s of real time through demo_kit_advance (TIME-1..3). Each
 *     step runs the scene's leapfrog substeps; one model time unit passes in
 *     1 / (time scale x speed) seconds.
 *   - The steps are 1/60 s long, so star positions are blended between the
 *     last two steps (TIME-4).
 *   - demo_frame packs only live items (IF-3): stars inside the view, the
 *     quadtree's cells inside the view, trails of the heavy bodies.
 *
 * Energy is tracked from the tree's potential and shown as a chart. Tools
 * that add energy (the attractor, flinging, dropping a mass) pause the
 * chart; when they let go the energy reference starts again, so the chart
 * shows what the integrator and the tree did, never what a hand did. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "demo.h"
#include "demo_kit.h"
#include "nbody.h"
#include "scenes.h"

#define PI 3.14159265358979323846

#define XSTR(x) STR(x)
#define STR(x)  #x

#define DT           (1.0 / 60.0) /* one fixed step of real time          */
#define MAX_DROPPED  8            /* dropped masses at once; the oldest goes */
#define MAX_GRAB     4096         /* bodies one fling can carry              */
#define MAX_TRAILS   16           /* heavy bodies and planets with a trail   */
#define TRAIL_LEN    720          /* samples: 12 s at one per step           */
#define LOST_WIDTHS  100.0        /* bodies this many view widths out are dropped */
#define GRAB_FRACTION 0.04        /* fling radius, share of the view width   */
#define ATTRACT_SOFT 0.02         /* attractor softening, share of view height */
#define KEPLER_REF_POINTS 48
#define CIRCLE_SEGMENTS   32

enum { P_TOOL, P_STARS, P_THETA, P_SOFT, P_SPEED, P_MASS, P_TREE, P_TRAILS, P_COUNT };
enum { TOOL_ATTRACT, TOOL_FLING, TOOL_DROP };
enum { A_REVERSE, A_FREEZE, A_REMOVE, A_COUNT };
enum { M_BODIES, M_ENERGY, M_VIRIAL, M_INTER, M_CELLS, M_TIME, M_PHYSICS, M_COUNT };
enum { C_ENERGY, C_VIRIAL, C_KEPLER, C_RETURN, C_CORES };

/* Must match the "params" list in INFO below, entry for entry. */
static DemoParam params[P_COUNT] = {
    /*              min                  max                  value                default             restart integer */
    [P_TOOL]   = { 0.0f,                2.0f,                0.0f,                0.0f,               0, 1 },
    [P_STARS]  = { GRAV_STARS_MIN,      GRAV_STARS_MAX,      GRAV_STARS_DEFAULT,  GRAV_STARS_DEFAULT, 1, 1 },
    [P_THETA]  = { 0.2f,                (float)NB_THETA_MAX, GRAV_THETA_DEFAULT,  GRAV_THETA_DEFAULT, 0, 0 },
    [P_SOFT]   = { 0.0f,                0.2f,                0.05f,               0.05f,              0, 0 },
    [P_SPEED]  = { 0.1f,                3.0f,                1.0f,                1.0f,               0, 0 },
    [P_MASS]   = { 0.02f,               2.0f,                0.3f,                0.3f,               0, 0 },
    [P_TREE]   = { 0.0f,                1.0f,                0.0f,                0.0f,               0, 1 },
    [P_TRAILS] = { 0.0f,                1.0f,                1.0f,                1.0f,               0, 1 },
};

static const char INFO[] =
    "{\"abi\":2,\"id\":\"gravity\",\"name\":\"Gravity\","
    "\"summary\":\"Thousands of stars pulling on each other: colliding galaxies, a star cluster, a "
    "solar system and the figure-eight orbit of three suns.\","
    "\"hint\":\"Drag to pull the stars with an attractor\","
    "\"about\":\"Every body attracts every other with Newton's inverse-square law, softened by a "
    "Plummer length so that close passes stay finite. Summing all pairs would cost N squared, so "
    "forces come from a Barnes-Hut quadtree: a distant cell acts through its mass and quadrupole "
    "when it is farther than s/\\u03b8 plus the offset of its centre of mass, which brings the "
    "work down to about N log N. Positions are double precision and advance with the "
    "kick-drift-kick leapfrog at a fixed step, so energy stays within a small bounded error "
    "instead of drifting. The tests check energy in a Plummer sphere over 42 dynamical times, "
    "momentum, Kepler's third law, the tree's force error against direct sums and the return of "
    "the figure-eight orbit. Limits: bodies move in a plane but pull with the three-dimensional "
    "1/r\\u00b2 law, and stars that fly far away are dropped.\","
    "\"world\":{\"x0\":-8,\"y0\":-4.5,\"x1\":8,\"y1\":4.5},"
    "\"scenes\":[{\"id\":0,\"name\":\"Galaxy collision\"},{\"id\":1,\"name\":\"Plummer sphere\"},"
    "{\"id\":2,\"name\":\"Solar system\"},{\"id\":3,\"name\":\"Figure eight\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Attractor\",\"Fling\","
    "\"Drop mass\"],\"default\":0},"
    "{\"id\":1,\"name\":\"Stars\",\"kind\":\"range\",\"unit\":\"\",\"min\":" XSTR(GRAV_STARS_MIN)
    ",\"max\":" XSTR(GRAV_STARS_MAX) ",\"step\":256,\"default\":" XSTR(GRAV_STARS_DEFAULT)
    ",\"restart\":true,\"touch\":3072},"
    "{\"id\":2,\"name\":\"Opening angle \\u03b8\",\"kind\":\"range\",\"unit\":\"\",\"min\":0.2,"
    "\"max\":1.2,\"step\":0.05,\"default\":" XSTR(GRAV_THETA_DEFAULT) ",\"restart\":false},"
    "{\"id\":3,\"name\":\"Softening \\u03b5\",\"kind\":\"range\",\"unit\":\"\",\"min\":0,\"max\":0.2,"
    "\"step\":0.005,\"default\":0.05,\"restart\":false},"
    "{\"id\":4,\"name\":\"Speed\",\"kind\":\"range\",\"unit\":\"\\u00d7\",\"min\":0.1,\"max\":3,"
    "\"step\":0.05,\"default\":1,\"restart\":false},"
    "{\"id\":5,\"name\":\"Tool mass\",\"kind\":\"range\",\"unit\":\"\",\"min\":0.02,\"max\":2,"
    "\"step\":0.01,\"default\":0.3,\"restart\":false},"
    "{\"id\":6,\"name\":\"Show quadtree\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true},"
    "{\"id\":7,\"name\":\"Trails\",\"kind\":\"toggle\",\"default\":1}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Attractor\",\"hint\":\"Hold to pull every body towards the "
    "pointer\"},"
    "{\"id\":1,\"name\":\"Fling\",\"hint\":\"Grab stars and throw them\"},"
    "{\"id\":2,\"name\":\"Drop mass\",\"hint\":\"Tap to drop a heavy mass\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Reverse time\"},{\"id\":1,\"name\":\"Stop all motion\"},"
    "{\"id\":2,\"name\":\"Remove dropped masses\"}],"
    "\"metrics\":[{\"name\":\"Bodies\",\"unit\":\"\"},{\"name\":\"Energy error\",\"unit\":\"%\"},"
    "{\"name\":\"Virial ratio 2K/|W|\",\"unit\":\"\"},{\"name\":\"Force terms\",\"unit\":\"per body\"},"
    "{\"name\":\"Tree cells\",\"unit\":\"\"},{\"name\":\"Model time\",\"unit\":\"\"},"
    "{\"name\":\"Physics\",\"unit\":\"ms\"}],"
    "\"charts\":["
    "{\"title\":\"Energy error\",\"x\":\"Model time\",\"y\":\"\\u0394E / |E\\u2080| (%)\","
    "\"series\":[\"Measured\"]},"
    "{\"title\":\"Virial ratio\",\"x\":\"Model time\",\"y\":\"2K / |W|\","
    "\"series\":[\"Measured\",\"Equilibrium\"]},"
    "{\"title\":\"Kepler's third law\",\"x\":\"Semi-major axis a\",\"y\":\"Period T\","
    "\"series\":[\"Measured orbits\",\"T = 2\\u03c0 \\u221a(a\\u00b3/GM)\"]},"
    "{\"title\":\"Return to start\",\"x\":\"Model time\",\"y\":\"Distance from start\","
    "\"series\":[\"Body 1\"]},"
    "{\"title\":\"Core separation\",\"x\":\"Model time\",\"y\":\"Distance\","
    "\"series\":[\"Cores\"]}],"
    "\"equations\":["
    "{\"text\":\"F = G m\\u2081m\\u2082 r / \\u221a(r\\u00b2 + \\u03b5\\u00b2)\\u00b3\",\"metrics\":[0]},"
    "{\"text\":\"A cell acts as one body when d > s/\\u03b8 + \\u03b4\",\"metrics\":[3,4]},"
    "{\"text\":\"Leapfrog: v += \\u00bdh a,  x += h v,  v += \\u00bdh a\",\"metrics\":[1]},"
    "{\"text\":\"E = \\u03a3 \\u00bdmv\\u00b2 \\u2212 \\u03a3 G m\\u1d62m\\u2c7c / "
    "\\u221a(r\\u00b2 + \\u03b5\\u00b2)\",\"metrics\":[1]},"
    "{\"text\":\"Virial equilibrium: 2K + W = 0\",\"metrics\":[2]},"
    "{\"text\":\"Kepler: T\\u00b2 = 4\\u03c0\\u00b2 a\\u00b3 / G(M + m)\",\"metrics\":[5]}],"
    "\"autoplay\":{\"loop_s\":10,\"keys\":["
    "{\"t\":0,\"x\":-6,\"y\":3.2,\"b\":0},{\"t\":1.5,\"x\":-6,\"y\":3.2,\"b\":1},"
    "{\"t\":4,\"x\":-3.6,\"y\":1.9,\"b\":1},{\"t\":4.6,\"x\":-3.6,\"y\":1.9,\"b\":0},"
    "{\"t\":10,\"x\":-3.6,\"y\":1.9,\"b\":0}]}}";

/* ---- State ----------------------------------------------------------------------- */

static double bx[NB_MAX], by[NB_MAX], bvx[NB_MAX], bvy[NB_MAX];
static double bax[NB_MAX], bay[NB_MAX], bm[NB_MAX], bphi[NB_MAX];
static float    prevx[NB_MAX], prevy[NB_MAX]; /* positions one step ago, for blending */
static uint8_t  kind[NB_MAX];
static uint8_t  isheavy[NB_MAX];  /* summed outside the tree with the heavy softening */
static float    colour[NB_MAX];
static int8_t   planet[NB_MAX];
static int16_t  trail_of[NB_MAX];  /* trail slot, or -1                      */
static uint32_t dropped[NB_MAX];   /* 0, or the order in which it was dropped */

typedef struct Trail {
    int   used;
    int   head, count;
    float xy[TRAIL_LEN][2];
} Trail;

typedef struct Orbit { /* Kepler's law, measured for one planet */
    double prev_angle, swept, t_start, a_sum;
    long   a_n;
    int    have;
    double a, period;
} Orbit;

static struct {
    int        scene; /* -1 until the first demo_init                        */
    NbSystem   sys;
    DemoStepper      stepper;
    DemoPointerState ptr;
    int        acc_valid;   /* sys.ax/ay/phi belong to the current positions */
    int        need_rebase; /* start a new energy reference at the next step */
    int        disturbed;   /* a tool is adding energy right now             */
    double     model_time;
    double     e0, energy_err, virial;

    int        grab_count;
    int32_t    grab[MAX_GRAB];
    float      grab_dx[MAX_GRAB], grab_dy[MAX_GRAB];
    uint32_t   next_drop;

    Trail      trails[MAX_TRAILS];
    Orbit      orbit[GRAV_PLANETS];
    double     start_x, start_y; /* body 1 of the figure eight at the start */

    int        dirty;
    DemoFrame  frame;
} g = { .scene = -1 };

/* Charts: rolling traces and fixed reference lines. */
static float energy_buf[2 * 2048], virial_buf[2 * 1024], return_buf[2 * 1440], cores_buf[2 * 2048];
static DemoKitTrace energy_trace = { energy_buf, 2048, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static DemoKitTrace virial_trace = { virial_buf, 1024, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static DemoKitTrace return_trace = { return_buf, 1440, 0, DEMO_KIT_TRACE_SCROLL, 1, 0 };
static DemoKitTrace cores_trace = { cores_buf, 2048, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static float virial_ref[4];
static float kepler_meas[2 * GRAV_PLANETS], kepler_ref[2 * KEPLER_REF_POINTS];

/* Layer data, static, sized for the worst case. */
static float star_buf[NB_MAX * DEMO_POINT_FLOATS];
static float body_buf[NB_MAX * DEMO_POINT_FLOATS]; /* heavy bodies, planets, suns */
static float halo_buf[NB_MAX * DEMO_POINT_FLOATS];
static float tree_buf[(2 * NB_NODE_CAP + 4) * DEMO_LINE_FLOATS];
static float trail_buf[MAX_TRAILS * TRAIL_LEN * DEMO_LINE_FLOATS];
static float cursor_pts[4 * DEMO_POINT_FLOATS];
static float cursor_lines[CIRCLE_SEGMENTS * DEMO_LINE_FLOATS];

/* ---- Helpers --------------------------------------------------------------------- */

static const GravScene *scene_of(void)
{
    return &grav_scene[g.scene];
}

static double view_width(void)
{
    return scene_of()->view[2] - scene_of()->view[0];
}

/* Model time per fixed step at the current speed. */
static double step_model_time(void)
{
    return DT * scene_of()->time_scale * params[P_SPEED].value;
}

static void bind_system(void)
{
    g.sys.x = bx;
    g.sys.y = by;
    g.sys.vx = bvx;
    g.sys.vy = bvy;
    g.sys.ax = bax;
    g.sys.ay = bay;
    g.sys.m = bm;
    g.sys.phi = bphi;
    g.sys.heavy = isheavy;
}

/* Heavy bodies are softened at least as much as stars. */
static void set_softening(void)
{
    g.sys.eps = params[P_SOFT].value;
    g.sys.eps_heavy = scene_of()->eps_heavy > g.sys.eps ? scene_of()->eps_heavy : g.sys.eps;
}

static void trails_clear(void)
{
    for (int k = 0; k < MAX_TRAILS; k++) {
        g.trails[k].head = 0;
        g.trails[k].count = 0;
    }
}

static int trail_take(void)
{
    for (int k = 0; k < MAX_TRAILS; k++) {
        if (!g.trails[k].used) {
            g.trails[k].used = 1;
            g.trails[k].head = 0;
            g.trails[k].count = 0;
            return k;
        }
    }
    return -1;
}

static void trail_push(int k, double x, double y)
{
    Trail *t = &g.trails[k];
    t->xy[t->head][0] = (float)x;
    t->xy[t->head][1] = (float)y;
    t->head = (t->head + 1) % TRAIL_LEN;
    if (t->count < TRAIL_LEN) t->count++;
}

static void reset_charts(void)
{
    demo_kit_trace_reset(&energy_trace);
    demo_kit_trace_reset(&virial_trace);
}

/* Energy, from the tree's potential (sys.phi), and the virial ratio. */
static double total_energy(double *virial)
{
    const double k = nb_kinetic(&g.sys), w = nb_potential(&g.sys);
    *virial = w < 0.0 ? 2.0 * k / -w : 0.0;
    return k + w;
}

/* Removes body i, moving the last body into its place. */
static void remove_body(int i)
{
    const int last = g.sys.n - 1;
    if (i < 0 || i > last) return;
    for (int k = 0; k < g.grab_count; k++) { /* it can no longer be carried */
        if (g.grab[k] == i) {
            g.grab[k] = g.grab[g.grab_count - 1];
            g.grab_dx[k] = g.grab_dx[g.grab_count - 1];
            g.grab_dy[k] = g.grab_dy[g.grab_count - 1];
            g.grab_count--;
            k--;
        }
    }
    if (trail_of[i] >= 0) g.trails[trail_of[i]].used = 0;
    if (i != last) {
        bx[i] = bx[last];
        by[i] = by[last];
        bvx[i] = bvx[last];
        bvy[i] = bvy[last];
        bax[i] = bax[last];
        bay[i] = bay[last];
        bm[i] = bm[last];
        bphi[i] = bphi[last];
        prevx[i] = prevx[last];
        prevy[i] = prevy[last];
        kind[i] = kind[last];
        isheavy[i] = isheavy[last];
        colour[i] = colour[last];
        planet[i] = planet[last];
        trail_of[i] = trail_of[last];
        dropped[i] = dropped[last];
        for (int k = 0; k < g.grab_count; k++)
            if (g.grab[k] == last) g.grab[k] = i;
    }
    g.sys.n--;
    g.acc_valid = 0;
    g.need_rebase = 1;
}

static int sun_index(void)
{
    for (int i = 0; i < g.sys.n && i < 64; i++)
        if (kind[i] == GK_SUN) return i;
    return -1;
}

/* ---- Measurements after each step -------------------------------------------------- */

/* Kepler's third law in the solar-system scene: each planet's period is the
 * time its angle around the Sun takes to sweep 2 pi, its semi-major axis the
 * mean over that turn of the osculating value 1 / (2/r - v^2/mu). */
static void measure_orbits(void)
{
    const int s = sun_index();
    if (s < 0) return;
    for (int i = 0; i < g.sys.n; i++) {
        const int p = planet[i];
        if (p < 0 || p >= GRAV_PLANETS) continue;
        Orbit *o = &g.orbit[p];
        const double dx = bx[i] - bx[s], dy = by[i] - by[s];
        const double du = bvx[i] - bvx[s], dv = bvy[i] - bvy[s];
        const double r = sqrt(dx * dx + dy * dy), v2 = du * du + dv * dv;
        const double mu = bm[s] + bm[i];
        const double angle = atan2(dy, dx);
        double d = angle - o->prev_angle;
        if (d > PI) d -= 2.0 * PI;
        if (d < -PI) d += 2.0 * PI;
        o->prev_angle = angle;
        const double before = o->swept;
        o->swept += d;
        const double inv_a = 2.0 / r - v2 / mu;
        if (inv_a > 0.0) {
            o->a_sum += 1.0 / inv_a;
            o->a_n++;
        }
        if (fabs(o->swept) >= 2.0 * PI && o->a_n > 0) {
            const double h = step_model_time();
            const double target = o->swept > 0.0 ? 2.0 * PI : -2.0 * PI;
            const double frac = fabs(o->swept - before) > 0.0 ? (target - before) / (o->swept - before) : 1.0;
            const double t_cross = g.model_time - h + h * frac;
            o->period = t_cross - o->t_start;
            o->a = o->a_sum / (double)o->a_n;
            o->have = 1;
            o->t_start = t_cross;
            o->swept -= target;
            o->a_sum = 0.0;
            o->a_n = 0;
        }
    }
}

static void orbits_reset(void)
{
    const int s = sun_index();
    for (int p = 0; p < GRAV_PLANETS; p++) memset(&g.orbit[p], 0, sizeof g.orbit[p]);
    if (s < 0) return;
    for (int i = 0; i < g.sys.n; i++) {
        const int p = planet[i];
        if (p < 0 || p >= GRAV_PLANETS) continue;
        g.orbit[p].prev_angle = atan2(by[i] - by[s], bx[i] - bx[s]);
        g.orbit[p].t_start = g.model_time;
    }
}

/* A new energy reference from the current state (accelerations current). */
static void rebase(void)
{
    g.e0 = total_energy(&g.virial);
    g.energy_err = 0.0;
    g.need_rebase = 0;
    reset_charts();
}

static void measure(void)
{
    if (g.need_rebase) rebase();
    double vir;
    const double e = total_energy(&vir);
    g.virial = vir;
    g.energy_err = fabs(g.e0) > 0.0 ? (e - g.e0) / fabs(g.e0) : 0.0;
    const float t = (float)g.model_time;
    if (!g.disturbed) {
        demo_kit_trace_push(&energy_trace, t, (float)(g.energy_err * 100.0));
        if (g.scene == GS_PLUMMER) demo_kit_trace_push(&virial_trace, t, (float)vir);
    }
    if (g.scene == GS_SOLAR) measure_orbits();
    if (g.scene == GS_FIGURE8) {
        for (int i = 0; i < g.sys.n; i++) {
            if (planet[i] != 0) continue;
            const double dx = bx[i] - g.start_x, dy = by[i] - g.start_y;
            demo_kit_trace_push(&return_trace, t, (float)sqrt(dx * dx + dy * dy));
        }
    }
    if (g.scene == GS_GALAXIES) {
        int c[2], nc = 0;
        for (int i = 0; i < g.sys.n && nc < 2; i++)
            if (kind[i] == GK_HEAVY && dropped[i] == 0) c[nc++] = i;
        if (nc == 2) {
            const double dx = bx[c[1]] - bx[c[0]], dy = by[c[1]] - by[c[0]];
            demo_kit_trace_push(&cores_trace, t, (float)sqrt(dx * dx + dy * dy));
        }
    }
}

/* ---- Stepping ---------------------------------------------------------------------- */

/* Drops every body that has flown LOST_WIDTHS view widths from the centre
 * of the view (or whose numbers stopped being finite), so the tree stays
 * shallow. */
static void drop_lost(void)
{
    const double *v = scene_of()->view;
    const double cx = 0.5 * (v[0] + v[2]), cy = 0.5 * (v[1] + v[3]);
    const double r = LOST_WIDTHS * view_width(), r2 = r * r;
    for (int i = g.sys.n - 1; i >= 0; i--) {
        const double dx = bx[i] - cx, dy = by[i] - cy;
        if (!(dx * dx + dy * dy < r2) || !isfinite(bvx[i]) || !isfinite(bvy[i])) remove_body(i);
    }
}

static void step_once(void *ctx)
{
    (void)ctx;
    for (int i = 0; i < g.sys.n; i++) {
        prevx[i] = (float)bx[i];
        prevy[i] = (float)by[i];
    }
    if (!g.acc_valid) {
        nb_accel(&g.sys);
        g.acc_valid = 1;
    }
    if (g.need_rebase) rebase(); /* the reference belongs to the start of the step */
    const int sub = scene_of()->substeps;
    const double h = step_model_time() / sub;
    for (int k = 0; k < sub; k++) nb_step(&g.sys, h);
    g.model_time += step_model_time();
    drop_lost();
    if (!g.acc_valid) {
        nb_accel(&g.sys);
        g.acc_valid = 1;
    }
    measure();
    for (int i = 0; i < g.sys.n; i++)
        if (trail_of[i] >= 0) trail_push(trail_of[i], bx[i], by[i]);
}

/* ---- Tools ------------------------------------------------------------------------- */

static void release_attractor(void)
{
    if (!g.sys.attract) return;
    g.sys.attract = 0;
    g.acc_valid = 0;
    g.need_rebase = 1;
}

static void release_grab(void)
{
    if (g.grab_count == 0) return;
    g.grab_count = 0;
    g.acc_valid = 0;
    g.need_rebase = 1;
}

/* Pointer velocity in model units, capped at a few times the scene's speeds. */
static void pointer_velocity(double *vx, double *vy)
{
    const double scale = scene_of()->time_scale * params[P_SPEED].value;
    double ux = g.ptr.vx / scale, uy = g.ptr.vy / scale;
    const double vmax = 3.0 * scene_of()->vcolor, v = sqrt(ux * ux + uy * uy);
    if (v > vmax) {
        ux *= vmax / v;
        uy *= vmax / v;
    }
    *vx = ux;
    *vy = uy;
}

static void grab_start(float x, float y)
{
    const double r = GRAB_FRACTION * view_width();
    g.grab_count = 0;
    if (g.scene == GS_SOLAR || g.scene == GS_FIGURE8) { /* few bodies: the nearest one */
        double best = 4.0 * r * r;
        int found = -1;
        for (int i = 0; i < g.sys.n; i++) {
            const double dx = bx[i] - x, dy = by[i] - y, d2 = dx * dx + dy * dy;
            if (d2 < best) {
                best = d2;
                found = i;
            }
        }
        if (found >= 0) {
            g.grab[0] = found;
            g.grab_dx[0] = (float)(bx[found] - x);
            g.grab_dy[0] = (float)(by[found] - y);
            g.grab_count = 1;
        }
        return;
    }
    for (int i = 0; i < g.sys.n && g.grab_count < MAX_GRAB; i++) {
        const double dx = bx[i] - x, dy = by[i] - y;
        if (dx * dx + dy * dy < r * r) {
            g.grab[g.grab_count] = i;
            g.grab_dx[g.grab_count] = (float)dx;
            g.grab_dy[g.grab_count] = (float)dy;
            g.grab_count++;
        }
    }
}

static void grab_move(void)
{
    double vx, vy;
    pointer_velocity(&vx, &vy);
    for (int k = 0; k < g.grab_count; k++) {
        const int i = g.grab[k];
        bx[i] = g.ptr.x + g.grab_dx[k];
        by[i] = g.ptr.y + g.grab_dy[k];
        bvx[i] = vx;
        bvy[i] = vy;
        prevx[i] = (float)bx[i];
        prevy[i] = (float)by[i];
    }
}

static void drop_mass(float x, float y)
{
    int count = 0, oldest = -1;
    for (int i = 0; i < g.sys.n; i++) {
        if (!dropped[i]) continue;
        count++;
        if (oldest < 0 || dropped[i] < dropped[oldest]) oldest = i;
    }
    if (count >= MAX_DROPPED && oldest >= 0) remove_body(oldest);
    if (g.sys.n >= NB_MAX) return;
    const int i = g.sys.n++;
    bx[i] = x;
    by[i] = y;
    bvx[i] = 0.0;
    bvy[i] = 0.0;
    bax[i] = 0.0;
    bay[i] = 0.0;
    bphi[i] = 0.0;
    bm[i] = params[P_MASS].value;
    prevx[i] = x;
    prevy[i] = y;
    kind[i] = GK_HEAVY;
    isheavy[i] = 1;
    colour[i] = 11.0f / 15.0f;
    planet[i] = -1;
    dropped[i] = ++g.next_drop;
    trail_of[i] = (int16_t)trail_take();
    g.acc_valid = 0;
    g.need_rebase = 1;
}

/* Pointer input, once per demo_advance (IF-2). */
static void apply_input(void)
{
    DemoPointerState *p = &g.ptr;
    const int tool = (int)params[P_TOOL].value;
    if (tool != TOOL_ATTRACT) release_attractor();
    if (tool != TOOL_FLING) release_grab();

    switch (tool) {
    case TOOL_ATTRACT:
        if (p->down || p->pressed) {
            if (!g.sys.attract) g.acc_valid = 0; /* the next kick must feel it */
            g.sys.attract = 1;
            g.sys.attract_x = p->x;
            g.sys.attract_y = p->y;
            g.sys.attract_m = params[P_MASS].value;
            g.sys.attract_eps = ATTRACT_SOFT * (scene_of()->view[3] - scene_of()->view[1]);
        } else {
            release_attractor();
        }
        break;
    case TOOL_FLING:
        if (p->pressed && g.grab_count == 0) grab_start(p->press_x, p->press_y);
        if (g.grab_count > 0) {
            grab_move();
            if (!p->down) release_grab();
        }
        break;
    case TOOL_DROP:
        if (p->pressed) drop_mass(p->press_x, p->press_y);
        break;
    default:
        break;
    }
    g.disturbed = g.sys.attract || g.grab_count > 0;
    demo_kit_pointer_consume(p);
}

/* ---- Packing the frame --------------------------------------------------------------- */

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

/* Coordinates of lines are clamped, so a cell around a far-flung star still
 * gives finite floats. */
static float clampf(double v)
{
    return (float)(v < -1e9 ? -1e9 : v > 1e9 ? 1e9 : v);
}

static float *put_line(float *o, double xa, double ya, double xb, double yb, float width, float value, int style)
{
    o[0] = clampf(xa);
    o[1] = clampf(ya);
    o[2] = clampf(xb);
    o[3] = clampf(yb);
    o[4] = width;
    o[5] = value;
    o[6] = (float)style;
    return o + DEMO_LINE_FLOATS;
}

static double heavy_radius(double m)
{
    double r = 0.07 * cbrt(m / 0.5);
    r = r < 0.04 ? 0.04 : r > 0.16 ? 0.16 : r;
    return r * view_width() / 16.0;
}

static double planet_radius(double m)
{
    if (g.scene == GS_FIGURE8) return scene_of()->star_radius;
    double r = 0.045 * pow(m / 3e-6, 1.0 / 6.0);
    return r < 0.035 ? 0.035 : r > 0.11 ? 0.11 : r;
}

static int pack_tree(const double *v)
{
    int count = 0;
    const NbNode *nodes = nb_tree(&count);
    const float w = (float)(0.0012 * view_width());
    float *o = tree_buf;
    int n = 0;
    for (int k = 0; k < count; k++) {
        const NbNode *nd = &nodes[k];
        const double cx = nd->bx, cy = nd->by, h = nd->half;
        if (cx + h < v[0] || cx - h > v[2] || cy + h < v[1] || cy - h > v[3]) continue;
        if (k == 0) { /* the root's outline */
            o = put_line(o, cx - h, cy - h, cx + h, cy - h, w, 0.5f, DEMO_STYLE_GHOST);
            o = put_line(o, cx + h, cy - h, cx + h, cy + h, w, 0.5f, DEMO_STYLE_GHOST);
            o = put_line(o, cx + h, cy + h, cx - h, cy + h, w, 0.5f, DEMO_STYLE_GHOST);
            o = put_line(o, cx - h, cy + h, cx - h, cy - h, w, 0.5f, DEMO_STYLE_GHOST);
            n += 4;
        }
        if (nd->leaf) continue;
        o = put_line(o, cx - h, cy, cx + h, cy, w, 0.5f, DEMO_STYLE_GHOST); /* the cross that splits it */
        o = put_line(o, cx, cy - h, cx, cy + h, w, 0.5f, DEMO_STYLE_GHOST);
        n += 2;
    }
    return n;
}

static int pack_trails(void)
{
    const float w = (float)(0.0015 * view_width());
    float *o = trail_buf;
    int n = 0;
    for (int k = 0; k < MAX_TRAILS; k++) {
        const Trail *t = &g.trails[k];
        if (!t->used || t->count < 2) continue;
        int idx = (t->head - t->count + TRAIL_LEN) % TRAIL_LEN;
        for (int s = 0; s + 1 < t->count; s++) {
            const int nx = (idx + 1) % TRAIL_LEN;
            const double age = (double)(t->count - 2 - s) / TRAIL_LEN; /* 0 newest .. 1 oldest */
            const double fade = 1.0 - age;
            o = put_line(o, t->xy[idx][0], t->xy[idx][1], t->xy[nx][0], t->xy[nx][1], w, (float)(0.55 * fade * fade),
                         DEMO_STYLE_NORMAL);
            idx = nx;
            n++;
        }
    }
    return n;
}

static int pack_cursor_lines(void)
{
    if (g.grab_count == 0 || (int)params[P_TOOL].value != TOOL_FLING) return 0;
    const double r = GRAB_FRACTION * view_width();
    const float w = (float)(0.0015 * view_width());
    float *o = cursor_lines;
    for (int k = 0; k < CIRCLE_SEGMENTS; k++) {
        const double a0 = 2.0 * PI * k / CIRCLE_SEGMENTS, a1 = 2.0 * PI * (k + 1) / CIRCLE_SEGMENTS;
        o = put_line(o, g.ptr.x + r * cos(a0), g.ptr.y + r * sin(a0), g.ptr.x + r * cos(a1), g.ptr.y + r * sin(a1),
                     w, 0.8f, DEMO_STYLE_DASHED);
    }
    return CIRCLE_SEGMENTS;
}

static int pack_cursor_points(void)
{
    const int tool = (int)params[P_TOOL].value;
    float *o = cursor_pts;
    if (tool == TOOL_ATTRACT && g.sys.attract) {
        const double r = heavy_radius(params[P_MASS].value);
        o = put_point(o, g.sys.attract_x, g.sys.attract_y, 2.5 * r, 0.8f, DEMO_STYLE_GHOST);
        o = put_point(o, g.sys.attract_x, g.sys.attract_y, 0.6 * r, 1.0f, DEMO_STYLE_NORMAL);
        return 2;
    }
    if (tool == TOOL_DROP && g.ptr.active && !g.ptr.down) { /* where a tap would drop it */
        o = put_point(o, g.ptr.x, g.ptr.y, heavy_radius(params[P_MASS].value), 0.8f, DEMO_STYLE_GHOST);
        return 1;
    }
    return 0;
}

static void pack_layers(DemoFrame *f)
{
    const double *v = scene_of()->view;
    const float alpha = demo_kit_alpha(&g.stepper);
    const double vx0 = v[0] - 0.05 * (v[2] - v[0]), vx1 = v[2] + 0.05 * (v[2] - v[0]);
    const double vy0 = v[1] - 0.05 * (v[3] - v[1]), vy1 = v[3] + 0.05 * (v[3] - v[1]);
    int nl = 0;

    if (params[P_TREE].value > 0.5f) {
        const int n = pack_tree(v);
        demo_kit_layer(&f->layers[nl++], DEMO_LINES, n, tree_buf, DEMO_PAL_MONO, DEMO_FLAG_ADDITIVE);
    }
    if (params[P_TRAILS].value > 0.5f) {
        const int n = pack_trails();
        if (n > 0) demo_kit_layer(&f->layers[nl++], DEMO_LINES, n, trail_buf, DEMO_PAL_MONO, DEMO_FLAG_ADDITIVE);
    }

    /* Stars coloured by speed, glowing; heavy bodies with a halo; planets in
     * their own colours. */
    const double vc = scene_of()->vcolor, rs = scene_of()->star_radius;
    float *so = star_buf, *bo = body_buf, *ho = halo_buf;
    int ns = 0, nb = 0, nh = 0;
    for (int i = 0; i < g.sys.n; i++) {
        const double x = prevx[i] + alpha * (bx[i] - prevx[i]);
        const double y = prevy[i] + alpha * (by[i] - prevy[i]);
        if (x < vx0 || x > vx1 || y < vy0 || y > vy1) continue;
        int grabbed = 0;
        if (kind[i] == GK_STAR) {
            const double sp = sqrt(bvx[i] * bvx[i] + bvy[i] * bvy[i]);
            const double val = sp / vc;
            so = put_point(so, x, y, rs, (float)(val > 1.0 ? 1.0 : val), DEMO_STYLE_NORMAL);
            ns++;
            continue;
        }
        for (int k = 0; k < g.grab_count && !grabbed; k++) grabbed = g.grab[k] == i;
        const int style = grabbed ? DEMO_STYLE_SELECTED : DEMO_STYLE_NORMAL;
        if (kind[i] == GK_PLANET) {
            bo = put_point(bo, x, y, planet_radius(bm[i]), colour[i], style);
            nb++;
        } else if (kind[i] == GK_SUN) {
            const double r = 0.16 * view_width() / 17.0;
            bo = put_point(bo, x, y, r, colour[i], style);
            ho = put_point(ho, x, y, 1.8 * r, 0.9f, DEMO_STYLE_GHOST);
            nb++;
            nh++;
        } else {
            const double r = heavy_radius(bm[i]);
            bo = put_point(bo, x, y, r, colour[i], style);
            ho = put_point(ho, x, y, 2.5 * r, 0.85f, DEMO_STYLE_GHOST);
            nb++;
            nh++;
        }
    }
    demo_kit_layer(&f->layers[nl++], DEMO_POINTS, ns, star_buf, DEMO_PAL_SPEED, DEMO_FLAG_ADDITIVE);
    demo_kit_layer(&f->layers[nl++], DEMO_POINTS, nh, halo_buf, DEMO_PAL_HEAT, DEMO_FLAG_ADDITIVE);
    demo_kit_layer(&f->layers[nl++], DEMO_POINTS, nb, body_buf, DEMO_PAL_MATERIAL, 0);

    const int ncl = pack_cursor_lines();
    if (ncl > 0) demo_kit_layer(&f->layers[nl++], DEMO_LINES, ncl, cursor_lines, DEMO_PAL_MONO, 0);
    const int ncp = pack_cursor_points();
    if (ncp > 0) demo_kit_layer(&f->layers[nl++], DEMO_POINTS, ncp, cursor_pts, DEMO_PAL_HEAT, DEMO_FLAG_ADDITIVE);
    f->layer_count = nl;
}

static void pack_charts(DemoFrame *f)
{
    f->chart_count = 0;
    DemoChart *c = demo_kit_chart(f, C_ENERGY, 0.0f, 0.0f, 0.0f, 0.0f);
    demo_kit_chart_series(c, energy_trace.xy, energy_trace.count);

    if (g.scene == GS_PLUMMER) {
        c = demo_kit_chart(f, C_VIRIAL, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, virial_trace.xy, virial_trace.count);
        int nr = 0;
        if (virial_trace.count > 0) {
            virial_ref[0] = virial_trace.xy[0];
            virial_ref[1] = 1.0f;
            virial_ref[2] = virial_trace.xy[2 * (virial_trace.count - 1)];
            virial_ref[3] = 1.0f;
            nr = 2;
        }
        demo_kit_chart_series(c, virial_ref, nr);
    } else if (g.scene == GS_SOLAR) {
        /* Measured (a, T) in order of a, and the law as a smooth curve. */
        int n = 0;
        int used[GRAV_PLANETS] = { 0 };
        for (;;) {
            int best = -1;
            for (int p = 0; p < GRAV_PLANETS; p++)
                if (g.orbit[p].have && !used[p] && (best < 0 || g.orbit[p].a < g.orbit[best].a)) best = p;
            if (best < 0) break;
            used[best] = 1;
            kepler_meas[2 * n] = (float)g.orbit[best].a;
            kepler_meas[2 * n + 1] = (float)g.orbit[best].period;
            n++;
        }
        const int s = sun_index();
        const double gm = s >= 0 ? bm[s] : 1.0;
        for (int k = 0; k < KEPLER_REF_POINTS; k++) {
            const double a = 0.3 + 4.4 * k / (KEPLER_REF_POINTS - 1);
            kepler_ref[2 * k] = (float)a;
            kepler_ref[2 * k + 1] = (float)(2.0 * PI * sqrt(a * a * a / gm));
        }
        c = demo_kit_chart(f, C_KEPLER, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, kepler_meas, n);
        demo_kit_chart_series(c, kepler_ref, KEPLER_REF_POINTS);
    } else if (g.scene == GS_FIGURE8) {
        c = demo_kit_chart(f, C_RETURN, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, return_trace.xy, return_trace.count);
    } else if (g.scene == GS_GALAXIES) {
        c = demo_kit_chart(f, C_CORES, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, cores_trace.xy, cores_trace.count);
    }
}

/* ---- The nine interface functions ------------------------------------------------------ */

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
    if (scene < 0 || scene >= GS_COUNT) return 0;
    g.scene = scene;
    const GravScene *sc = scene_of();

    params[P_SOFT].value = (float)sc->eps; /* each scene sets its own softening */
    bind_system();
    set_softening();
    g.sys.theta = params[P_THETA].value;
    g.sys.attract = 0;
    const int stars = (int)params[P_STARS].value;
    switch (scene) {
    case GS_GALAXIES: grav_build_galaxies(&g.sys, stars, seed, kind, colour, planet); break;
    case GS_PLUMMER:  grav_build_plummer(&g.sys, stars, seed, kind, colour, planet); break;
    case GS_SOLAR:    grav_build_solar(&g.sys, seed, kind, colour, planet); break;
    default:          grav_build_figure8(&g.sys, kind, colour, planet); break;
    }
    g.acc_valid = 1; /* the builders leave the accelerations current */

    for (int k = 0; k < MAX_TRAILS; k++) g.trails[k].used = 0;
    for (int i = 0; i < g.sys.n; i++) {
        prevx[i] = (float)bx[i];
        prevy[i] = (float)by[i];
        dropped[i] = 0;
        trail_of[i] = -1;
        if (kind[i] == GK_HEAVY || kind[i] == GK_PLANET) trail_of[i] = (int16_t)trail_take();
    }
    g.next_drop = 0;
    g.grab_count = 0;

    demo_kit_stepper_reset(&g.stepper, DT);
    g.model_time = 0.0;
    g.disturbed = 0;
    rebase();
    demo_kit_trace_reset(&return_trace);
    demo_kit_trace_reset(&cores_trace);
    orbits_reset();
    g.start_x = g.sys.n > 0 ? bx[0] : 0.0;
    g.start_y = g.sys.n > 0 ? by[0] : 0.0;

    demo_kit_pointer_consume(&g.ptr); /* a press from before the reset is stale */
    g.dirty = 1;
    return 1;
}

float demo_advance(float seconds, float budget_ms)
{
    if (g.scene < 0) return 0.0f;
    apply_input();
    const float done = demo_kit_advance(&g.stepper, seconds, budget_ms, step_once, NULL);
    if (g.stepper.last_steps > 0) g.dirty = 1;
    return done;
}

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id != 0) return; /* one tool at a time: the mouse or the first finger */
    demo_kit_pointer(&g.ptr, x, y, buttons);
    g.dirty = 1; /* the cursor moved */
}

void demo_set_param(int id, float value)
{
    if (!demo_kit_param_set(params, P_COUNT, id, value)) return; /* also rejects bad ids */
    if (g.scene < 0 || params[id].restart) return;
    switch (id) {
    case P_THETA:
        g.sys.theta = params[P_THETA].value;
        g.acc_valid = 0;
        g.need_rebase = 1; /* the tree's potential changes a little with theta */
        break;
    case P_SOFT:
        set_softening();
        g.acc_valid = 0;
        g.need_rebase = 1; /* a new softening is a new potential energy */
        break;
    default:
        break;
    }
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
    case A_REVERSE: /* the leapfrog is time-reversible: everything retraces its path */
        for (int i = 0; i < g.sys.n; i++) {
            bvx[i] = -bvx[i];
            bvy[i] = -bvy[i];
        }
        trails_clear();
        break;
    case A_FREEZE:
        for (int i = 0; i < g.sys.n; i++) {
            bvx[i] = 0.0;
            bvy[i] = 0.0;
        }
        g.need_rebase = 1;
        trails_clear();
        orbits_reset();
        break;
    case A_REMOVE:
        for (int i = g.sys.n - 1; i >= 0; i--)
            if (dropped[i]) remove_body(i);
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
    if (g.scene < 0) { /* before demo_init: an empty picture of the default view */
        f->changed = 0;
        f->layer_count = 0;
        f->chart_count = 0;
        f->view[0] = -8.0f;
        f->view[1] = -4.5f;
        f->view[2] = 8.0f;
        f->view[3] = 4.5f;
        return f;
    }
    const double *v = scene_of()->view;
    for (int k = 0; k < 4; k++) f->view[k] = (float)v[k];
    f->sim_time = (float)g.stepper.sim_time;
    f->metrics[M_BODIES] = (float)g.sys.n;
    f->metrics[M_ENERGY] = (float)(g.need_rebase || g.disturbed ? 0.0 : g.energy_err * 100.0);
    f->metrics[M_VIRIAL] = (float)g.virial;
    f->metrics[M_INTER] = g.sys.n > 0 ? (float)((double)g.sys.interactions / g.sys.n) : 0.0f;
    f->metrics[M_CELLS] = (float)g.sys.nodes;
    f->metrics[M_TIME] = (float)g.model_time;
    f->metrics[M_PHYSICS] = g.stepper.last_ms;

    f->changed = g.dirty;
    if (g.dirty) { /* otherwise the layers packed last time are still right */
        pack_layers(f);
        g.dirty = 0;
    }
    pack_charts(f);
    return f;
}
