/* demo.c: the water demo. The SPH engine in engines/fluid behind the nine
 * functions of shared/demo.h.
 *
 * The engine is used as it is: one Fluid in static storage (MEM-2), stepped at
 * its own fixed step DT, which FLUID_LEVEL sets (1/3840 s at High, 1/2880 s at
 * Medium, 1/1920 s at Low). Steps are far shorter than a 60 Hz frame, so frames
 * show the latest state and need no blending (TIME-4 does not apply).
 *
 * What this file adds is the adapter's work: pointer input turned into the
 * engine's tools once per demo_advance (IF-1, IF-2), and the frame: water, walls
 * and objects packed as point and triangle layers, with only live particles
 * (IF-3) and the native renderer's mirroring at the tank sides (DRW-3). */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "demo.h"
#include "demo_kit.h"
#include "water.h"

/* ---- Drawing sizes, as the native renderer (engines/fluid/src/render.c) ---- */

#define BLOB_R     (2.0f * DX)   /* soft blob radius for the water surface        */
#define DOT_R      (0.62f * DX)  /* dot radius: dots overlap slightly, no gaps     */
#define FOAM_SPEED 6.0f          /* m/s drawn as palette 1 (white, foam)           */

#define SLOW_FACTOR   0.25f      /* slow motion: a quarter of real time            */
#define LIGHT_DENSITY 0.5f       /* boxes and balls float half under ...           */
#define HEAVY_DENSITY 2.0f       /* ... or sink (secondary button)                 */
#define MAX_STAMPS    4          /* wall stamps per demo_advance along a fast drag */
#define RING_SEGS     48         /* brush outline                                  */
#define BALL_SEGS     20         /* triangles in a ball's fill                     */
#define PI_F          3.14159265f

/* Colours. Walls use the mono palette (white times value); objects use the heat
 * palette, orange for those that float and dark red for those that sink, as the
 * native program draws them. */
#define WALL_VALUE       0.56f
#define FLOAT_FILL_VALUE 0.48f
#define SINK_FILL_VALUE  0.28f
#define FLOAT_DOT_VALUE  0.58f
#define SINK_DOT_VALUE   0.36f

/* ---- State: all static, nothing allocated (MEM-2) ------------------------- */

/* About 2.75 MB at High. Its members carry their own 64-byte alignment. */
static Fluid sim;

/* Frame buffers. Each fluid particle appears once, plus up to three mirror
 * images when it is near a corner of the tank. */
static float water_buf[4 * MAX_FLUID * DEMO_POINT_FLOATS];
static float solid_buf[(MAX_WALL + MAX_BODY_P) * DEMO_POINT_FLOATS];
static float wall_buf[MAX_WALL * DEMO_POINT_FLOATS];
static float body_fill_buf[MAX_BODIES * BALL_SEGS * DEMO_TRI_FLOATS];
static float body_dot_buf[MAX_BODY_P * DEMO_POINT_FLOATS];
static float ring_buf[RING_SEGS * DEMO_LINE_FLOATS];

/* ---- Proof charts: static storage, filled per engine step (never from the
 * wall clock), so the same scene gives the same charts --------------------- */

const double water_mm_t[WATER_MM_POINTS] = { 1.19, 1.43, 1.63, 1.83, 1.98, 2.20, 2.32, 2.51,
                                             2.65, 2.83, 2.97, 3.11, 3.33, 4.02, 4.44 };
const double water_mm_z[WATER_MM_POINTS] = { 1.44, 1.67, 1.89, 2.11, 2.33, 2.56, 2.78, 3.00,
                                             3.22, 3.44, 3.67, 3.89, 4.11, 5.00, 5.89 };
#define MM_ALIGN_T 1.19
#define MM_ALIGN_Z 1.44

/* The dam front, one value per engine step for 1.5625 s, exactly as test.c
 * records it for the headline check; the chart shows every FRONT_STRIDE-th. */
#define FRONT_STEPS  (6000 * STEPS_PER_FRAME / 64)
#define FRONT_STRIDE (STEPS_PER_FRAME / 4)
#define FRONT_POINTS (FRONT_STEPS / FRONT_STRIDE + 1)
static double front_z[FRONT_STEPS];
static float  front_xy[2 * FRONT_POINTS];
static float  mm_xy[2 * WATER_MM_POINTS];

/* Energy and mean compression, sampled twice per 1/60 s of simulated time and
 * thinned so each chart keeps the whole run since its start. */
#define SAMPLE_STRIDE (STEPS_PER_FRAME / 2)
#define TRACE_CAP     1024
static float energy_hist[2 * TRACE_CAP];
static float comp_hist[2 * TRACE_CAP];
static DemoKitTrace energy_trace = { energy_hist, TRACE_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static DemoKitTrace comp_trace = { comp_hist, TRACE_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static float energy_ref[4], comp_ref[4];

/* Inside view: the engine's grid lines over the tank, the 3 x 3 block of cells
 * the neighbour search scans around the pointer, the kernel circle, and the
 * particles in that block. */
/* CELL is 3.12 particle spacings, so the tank holds about TANK_NX / 3.12 +
 * TANK_NY / 3.12 grid lines; this bound is an integer constant (GRID_NX is
 * computed in floats) with room to spare, and the 3 x 3 block adds 8. */
#define GRID_LINES ((TANK_NX + TANK_NY) / 2 + 16)
#define BLOCK_DOTS 1024
static float grid_buf[(GRID_LINES + RING_SEGS) * DEMO_LINE_FLOATS];
static float block_buf[BLOCK_DOTS * DEMO_POINT_FLOATS];

static struct {
    int              ready;        /* demo_init has run: sim is valid              */
    DemoStepper      clock;
    DemoPointerState ptr;          /* pointer 0 only (TCH-4)                       */
    int              hover;        /* a mouse is moving with no button held        */
    int              stroke;       /* a wall stroke is under way ...               */
    float            sx, sy;       /* ... and this is where it last stamped        */
    int              redraw;       /* something visible changed outside stepping   */
    int              frame_asleep; /* the fluid was asleep at the last frame       */
    uint64_t         frame_steps;  /* engine steps at the last frame               */
    float            physics_ms;   /* smoothed cost of one 60 Hz frame of physics  */
    DemoFrame        frame;

    /* Proof charts. */
    int              column;       /* the Martin & Moyce column is loaded: record its front */
    int              front_count;  /* steps recorded in front_z                     */
    int              front_zero;   /* first step with Z >= 1.44, or -1              */
    double           front_a;      /* column width                                  */
    double           front_per_step; /* dimensionless time per engine step         */
    int              mm_done;      /* points compared so far (in order of T)        */
    int              mm_bad;       /* a point fell outside the record               */
    double           mm_sum;       /* sum of |z/Z - 1| over those points            */
    uint64_t         chart_steps;  /* engine steps since the load                   */
    int              energy_stale; /* the baseline must be taken again              */
    int              touching;     /* a tool is acting: energy is being added       */
    double           energy0;      /* kinetic + potential at the baseline           */
    double           energy_t0;    /* simulated time of the baseline                */
    float            energy_pct;   /* latest sample, % of the baseline              */
    float            mean_comp;    /* latest sample, %                              */
} g;

/* min, max, value, default, restart, integer. Defaults match demo_info below. */
static DemoParam params[WATER_PARAMS] = {
    [WATER_P_TOOL]      = { 0.0f, (float)(WATER_TOOLS - 1), WATER_T_PUSH, WATER_T_PUSH, 0, 1 },
    [WATER_P_BRUSH]     = { 0.12f, 1.0f, 0.3f, 0.3f, 0, 0 },
    [WATER_P_TILT]      = { -60.0f, 60.0f, 0.0f, 0.0f, 0, 0 },
    [WATER_P_VISCOSITY] = { 0.01f, 0.5f, ALPHA0, ALPHA0, 0, 0 },
    [WATER_P_SLOW]      = { 0.0f, 1.0f, 0.0f, 0.0f, 0, 1 },
    [WATER_P_LOOK]      = { 0.0f, 1.0f, WATER_LOOK_WATER, WATER_LOOK_WATER, 0, 1 },
    [WATER_P_GRID]      = { 0.0f, 1.0f, 0.0f, 0.0f, 0, 1 },
};

/* ---- demo_info ------------------------------------------------------------- */

#if FLUID_LEVEL == 0
#define LEVEL_TEXT "This build is the Low level: 0.08 m particles and 32 steps per 1/60 s."
#elif FLUID_LEVEL == 1
#define LEVEL_TEXT "This build is the Medium level: 0.053 m particles and 48 steps per 1/60 s."
#else
#define LEVEL_TEXT "This build is the High level: 0.04 m particles and 64 steps per 1/60 s."
#endif

/* The viscosity default (0.03) is the engine's ALPHA0. */
static const char info_json[] =
    "{\"abi\":2,"
    "\"id\":\"water\","
    "\"name\":\"Water\","
    "\"summary\":\"Thousands of particles that splash, slosh and settle like water in a tank.\","
    "\"hint\":\"Drag to push the water\","
    "\"about\":\"Weakly compressible smoothed particle hydrodynamics (SPH) in 2D. Each particle "
    "carries a little water; when neighbours crowd together, pressure from the Tait equation "
    "pushes them apart. Density is advanced in time with delta-SPH diffusion, so each step needs "
    "one pass over the neighbours. Sound travels at 70 m/s, ten times the fastest flow, which "
    "keeps the water nearly incompressible and sets the fixed time step. Walls and objects are "
    "fixed or moving particles. Limits: 2D, no surface tension, single particles reach about 10% "
    "compression in hard impacts, and a slow device slows the water down. " LEVEL_TEXT "\","
    "\"world\":{\"x0\":0,\"y0\":0,\"x1\":8,\"y1\":4.48},"
    "\"scenes\":["
        "{\"id\":0,\"name\":\"Dam break\"},"
        "{\"id\":1,\"name\":\"Falling drop\"},"
        "{\"id\":2,\"name\":\"Empty tank\"},"
        "{\"id\":3,\"name\":\"Floating objects\"},"
        "{\"id\":4,\"name\":\"Martin & Moyce test\"}],"
    "\"params\":["
        "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Push\",\"Pour\",\"Stir\","
            "\"Draw wall\",\"Erase wall\",\"Grab\",\"Box\",\"Ball\"],\"default\":0},"
        "{\"id\":1,\"name\":\"Brush size\",\"kind\":\"range\",\"unit\":\"m\",\"min\":0.12,\"max\":1.0,"
            "\"step\":0.01,\"default\":0.3,\"restart\":false,\"touch\":0.4},"
        "{\"id\":2,\"name\":\"Gravity tilt\",\"kind\":\"range\",\"unit\":\"\\u00b0\",\"min\":-60,"
            "\"max\":60,\"step\":1,\"default\":0,\"restart\":false},"
        "{\"id\":3,\"name\":\"Viscosity\",\"kind\":\"range\",\"unit\":\"\",\"min\":0.01,\"max\":0.5,"
            "\"step\":0.01,\"default\":0.03,\"restart\":false},"
        "{\"id\":4,\"name\":\"Slow motion\",\"kind\":\"toggle\",\"default\":0},"
        "{\"id\":5,\"name\":\"Look\",\"kind\":\"choice\",\"options\":[\"Water\",\"Dots\"],\"default\":0},"
        "{\"id\":6,\"name\":\"Neighbour grid\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true}],"
    "\"tool_param\":0,"
    "\"tools\":["
        "{\"id\":0,\"name\":\"Push\",\"hint\":\"Drag through the water to push it aside\"},"
        "{\"id\":1,\"name\":\"Pour\",\"hint\":\"Hold to pour water\"},"
        "{\"id\":2,\"name\":\"Stir\",\"hint\":\"Drag to pull the water along\"},"
        "{\"id\":3,\"name\":\"Draw wall\",\"hint\":\"Drag to draw a solid wall\"},"
        "{\"id\":4,\"name\":\"Erase wall\",\"hint\":\"Drag to erase walls and objects\"},"
        "{\"id\":5,\"name\":\"Grab\",\"hint\":\"Drag an object, let go to throw it\"},"
        "{\"id\":6,\"name\":\"Box\",\"hint\":\"Tap to drop a floating box (right-click: heavy)\"},"
        "{\"id\":7,\"name\":\"Ball\",\"hint\":\"Tap to drop a floating ball (right-click: heavy)\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Clear\"}],"
    "\"metrics\":["
        "{\"name\":\"Particles\",\"unit\":\"\"},"
        "{\"name\":\"Physics\",\"unit\":\"ms\"},"
        "{\"name\":\"Compression\",\"unit\":\"%\"},"
        "{\"name\":\"Front error\",\"unit\":\"%\"},"
        "{\"name\":\"Energy\",\"unit\":\"%\"},"
        "{\"name\":\"Mean compression\",\"unit\":\"%\"}],"
    /* Charts, in WATER_C_* order. Series 0 is measured, series 1 the reference. */
    "\"charts\":["
        "{\"title\":\"Dam front vs Martin & Moyce (1952)\",\"x\":\"T = t\\u00b7\\u221a(2g/a)\","
            "\"y\":\"Z = front \\u00f7 a\",\"series\":[\"Simulated\",\"Martin & Moyce\"]},"
        "{\"title\":\"Energy since the last touch\",\"x\":\"Time (s)\",\"y\":\"% of start\","
            "\"series\":[\"Kinetic + potential\",\"Start\"]},"
        "{\"title\":\"Mean compression\",\"x\":\"Time (s)\",\"y\":\"%\","
            "\"series\":[\"Mean\",\"Limit in the tests\"]}],"
    /* p = rho0 c0^2 / 7 ((rho/rho0)^7 - 1); Z = x/a, T = t sqrt(2g/a); E = sum 1/2 m v^2 + m g y */
    "\"equations\":["
        "{\"text\":\"p = \\u03c1\\u2080c\\u2080\\u00b2/7 \\u00b7 ((\\u03c1/\\u03c1\\u2080)\\u2077 \\u2212 1),"
            "  c\\u2080 = 70 m/s\",\"metrics\":[2,5]},"
        "{\"text\":\"Z = x_front \\u00f7 a,  T = t\\u00b7\\u221a(2g/a)\",\"metrics\":[3]},"
        "{\"text\":\"E = \\u03a3 \\u00bdmv\\u00b2 + mgy, never above its start\",\"metrics\":[4]}],"
    /* The first scene with Push: sweep through the collapsing column, then back. */
    "\"autoplay\":{\"loop_s\":7,\"keys\":["
        "{\"t\":0,\"x\":5.5,\"y\":3.2,\"b\":0},"
        "{\"t\":1.2,\"x\":2.0,\"y\":1.6,\"b\":0},"
        "{\"t\":1.3,\"x\":2.0,\"y\":1.6,\"b\":1},"
        "{\"t\":2.6,\"x\":6.5,\"y\":0.6,\"b\":1},"
        "{\"t\":2.8,\"x\":6.5,\"y\":0.6,\"b\":0},"
        "{\"t\":3.6,\"x\":7.2,\"y\":1.8,\"b\":0},"
        "{\"t\":3.7,\"x\":7.2,\"y\":1.0,\"b\":1},"
        "{\"t\":5.0,\"x\":1.5,\"y\":0.5,\"b\":1},"
        "{\"t\":5.2,\"x\":1.5,\"y\":0.5,\"b\":0},"
        "{\"t\":6.2,\"x\":4.0,\"y\":3.2,\"b\":0}]}"
    "}";

int demo_abi(void) { return DEMO_ABI; }

const char *demo_info(void) { return info_json; }

/* ---- Settings ---------------------------------------------------------------- */

static float param(int id) { return params[id].value; }

static void apply_gravity(void)
{
    float a = param(WATER_P_TILT) * (PI_F / 180.0f);
    sim.gx = GRAVITY * sinf(a);       /* tilt 0 gives exactly (0, -9.81) */
    sim.gy = -GRAVITY * cosf(a);
}

static void end_stroke(void) { g.stroke = 0; }

/* ---- Proof charts ------------------------------------------------------------ */

/* Kinetic plus potential energy and the mean compression, every SAMPLE_STRIDE
 * steps. The energy chart starts again after every touch, tilt or clear, which
 * add or take energy; with floating objects it is not drawn, because objects
 * trade energy with the water and fluid_stats counts the water alone. */
static void sample_charts(void)
{
    if (sim.nf == 0) {
        g.energy_stale = 1;
        g.energy_pct = 0.0f;
        return;
    }
    const Stats st = fluid_stats(&sim);
    const double t = (double)g.chart_steps * (double)DT;
    g.mean_comp = 100.0f * st.mean_s;
    demo_kit_trace_push(&comp_trace, (float)t, g.mean_comp);
    const double e = st.kinetic + st.potential;
    if (sim.nbody > 0 || g.touching) {
        g.energy_stale = 1;
        g.energy_pct = 0.0f;
        return;
    }
    if (g.energy_stale) {
        demo_kit_trace_reset(&energy_trace);
        g.energy0 = e;
        g.energy_t0 = t;
        g.energy_stale = 0;
    }
    if (!(g.energy0 > 0.0)) return; /* a tilted tank can put the zero of height above the water */
    g.energy_pct = (float)(100.0 * e / g.energy0);
    demo_kit_trace_push(&energy_trace, (float)(t - g.energy_t0), g.energy_pct);
}

/* The dam front after each engine step of the column scene, computed as
 * test.c computes it: Z = (largest x + DX/2) / a. */
static void record_front(void)
{
    if (!g.column || g.front_count >= FRONT_STEPS) return;
    float front = 0.0f;
    for (int i = 0; i < sim.nf; i++)
        if (sim.x[i] > front) front = sim.x[i];
    const double z = (double)(front + DX / 2) / g.front_a;
    const int k = g.front_count++;
    front_z[k] = z;
    if (g.front_zero < 0 && z >= MM_ALIGN_Z) g.front_zero = k;
}

/* Time shift that puts the first step with Z >= 1.44 at T = 1.19, as the paper
 * does for its own runs; 0 until the front gets there. */
static double front_shift(void)
{
    return g.front_zero >= 0 ? MM_ALIGN_T - (double)(g.front_zero + 1) * g.front_per_step : 0.0;
}

/* Compares each of the paper's points once the simulation has passed its time,
 * with the same step index test.c uses, so once all 15 are in, the mean error
 * is the headline check's number. */
static void compare_front(void)
{
    if (!g.column || g.front_zero < 0) return;
    const double shift = front_shift();
    while (g.mm_done < WATER_MM_POINTS) {
        const int k = g.mm_done;
        const int at = (int)((water_mm_t[k] - shift) / g.front_per_step) - 1;
        if (at >= g.front_count && g.front_count < FRONT_STEPS) break; /* not reached yet */
        if (at < 0 || at >= g.front_count) g.mm_bad++;
        else g.mm_sum += fabs(front_z[at] / water_mm_z[k] - 1.0);
        g.mm_done++;
    }
}

static float front_error(void)
{
    const int good = g.mm_done - g.mm_bad;
    return good > 0 ? (float)(100.0 * g.mm_sum / good) : 0.0f;
}

static void reset_charts(void)
{
    g.front_count = 0;
    g.front_zero = -1;
    g.mm_done = 0;
    g.mm_bad = 0;
    g.mm_sum = 0.0;
    /* The column's width, which the scene rounds to whole particles (test.c). */
    g.front_a = (double)((float)lroundf(1.2f / DX) * DX);
    g.front_per_step = (double)DT * sqrt(2.0 * GRAVITY / g.front_a);
    g.chart_steps = 0;
    g.touching = 0;
    g.energy_stale = 1;
    g.energy_pct = 0.0f;
    g.mean_comp = 0.0f;
    demo_kit_trace_reset(&energy_trace);
    demo_kit_trace_reset(&comp_trace);
    sample_charts(); /* the first point, at t = 0 */
}

/* What every load shares, demo scene or engine test scene. */
static void restart(void)
{
    demo_kit_stepper_reset(&g.clock, (double)DT);
    demo_kit_pointer_consume(&g.ptr);
    sim.can_sleep = true;             /* WAT-8: still water costs nothing */
    sim.force_scalar = false;
    sim.alpha = param(WATER_P_VISCOSITY);
    apply_gravity();
    end_stroke();
    g.redraw = 1;
    g.frame_asleep = 0;
    g.frame_steps = sim.steps;
    g.physics_ms = 0.0f;
    reset_charts();
}

static void first_use(void)
{
    if (g.ready) return;
    fluid_init(&sim);                 /* the one-time setup of the static state */
    for (int k = 0; k < WATER_MM_POINTS; k++) {
        mm_xy[2 * k] = (float)water_mm_t[k];
        mm_xy[2 * k + 1] = (float)water_mm_z[k];
    }
    g.ready = 1;
}

int demo_init(uint32_t seed, int scene)
{
    (void)seed; /* every scene sits on the particle lattice: nothing is random */
    if (scene < 0 || scene >= WATER_SCENES) return 0;
    first_use();
    g.column = scene == WATER_COLUMN;
    switch (scene) {
    case WATER_DAM:    scene_load(&sim, SCENE_DAM); break;
    case WATER_DROP:   scene_load(&sim, SCENE_DROP); break;
    case WATER_FLOAT:  scene_load(&sim, SCENE_FLOAT); break;
    case WATER_COLUMN: scene_load(&sim, SCENE_COLUMN); break;
    default:
        /* The empty tank, walls only. There is nothing to push, so it selects
         * Pour: a first touch fills the tank, and the tool hint says so (the page
         * reads the parameters back after every scene load). */
        fluid_clear(&sim);
        demo_kit_param_set(params, WATER_PARAMS, WATER_P_TOOL, WATER_T_POUR);
        break;
    }
    restart();
    return 1;
}

Fluid *water_fluid(void) { return g.ready ? &sim : NULL; }

int water_load_engine_scene(int scene)
{
    if (!g.ready || scene < 0 || scene >= SCENE_COUNT) return 0;
    g.column = scene == SCENE_COLUMN;
    scene_load(&sim, (Scene)scene);
    restart();
    return 1;
}

void demo_set_param(int id, float value)
{
    if (!demo_kit_param_set(params, WATER_PARAMS, id, value)) return;
    g.redraw = 1;
    if (!g.ready) return;             /* kept, and applied by demo_init */
    switch (id) {
    case WATER_P_TILT:
        apply_gravity();
        g.energy_stale = 1;           /* the potential energy is measured along gravity */
        break;
    case WATER_P_VISCOSITY: sim.alpha = param(WATER_P_VISCOSITY); break;
    case WATER_P_TOOL:
        end_stroke();
        body_release(&sim);
        break;
    default: break;
    }
}

float demo_get_param(int id) { return demo_kit_param_get(params, WATER_PARAMS, id); }

void demo_action(int id)
{
    if (!g.ready || id != WATER_A_CLEAR) return;
    fluid_clear(&sim);                /* water, drawn walls and objects; the tank stays */
    end_stroke();
    g.energy_stale = 1;
    g.redraw = 1;
}

/* ---- Input ----------------------------------------------------------------- */

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id != 0) return;              /* TCH-4: the engine has one tool position */
    if (!isfinite(x) || !isfinite(y)) return;
    int was_down = g.ptr.down;
    demo_kit_pointer(&g.ptr, x, y, buttons);
    /* A touch ends with a release and then sends nothing, so the brush outline
     * disappears; a mouse keeps moving with no button and keeps it. */
    g.hover = buttons == DEMO_BUTTON_NONE && !was_down;
    g.redraw = 1;
}

/* The pointer's velocity for stir (IF-1). The kit only updates it on events, so
 * a pointer held still would keep its last speed: treat it as stopped instead. */
static void pointer_velocity(float *vx, float *vy)
{
    if (demo_kit_now_ms() - g.ptr.t_ms > 80.0) {
        *vx = 0.0f;
        *vy = 0.0f;
        return;
    }
    *vx = g.ptr.vx;
    *vy = g.ptr.vy;
}

typedef int (*Stamp)(Fluid *f, float x, float y, float r);

/* Draws or erases along the drag, not just at the pointer, so a quick stroke
 * leaves a solid band: stamps one brush radius apart overlap. A pointer that has
 * not moved stamps nothing, since its last stamp already filled the spot. */
static void stroke(Stamp stamp, float x, float y, float r)
{
    if (!g.stroke) {
        stamp(&sim, x, y, r);
        g.stroke = 1;
        g.sx = x;
        g.sy = y;
        return;
    }
    float dx = x - g.sx, dy = y - g.sy;
    float d = sqrtf(dx * dx + dy * dy);
    if (d < 0.25f * DX) return;
    int n = (int)ceilf(d / r);
    if (n < 1) n = 1;
    if (n > MAX_STAMPS) n = MAX_STAMPS;
    for (int k = 1; k <= n; k++) {
        float t = (float)k / (float)n;
        stamp(&sim, g.sx + t * dx, g.sy + t * dy, r);
    }
    g.sx = x;
    g.sy = y;
}

/* Objects touched by the eraser go too; there is no other way to remove one. */
static void erase_bodies(float x, float y, float r)
{
    for (int i = sim.nbody - 1; i >= 0; i--)
        if (body_sdf(&sim, i, x, y) < r) body_remove(&sim, i);
}

/* Turns the pointer into the engine's tool state. Runs once per demo_advance,
 * before stepping (IF-2): pouring and drawing test every particle for every spot
 * they fill, and a mouse can send many events per frame. */
static void use_tools(int time_passes)
{
    const DemoPointerState *p = &g.ptr;
    const int tool = (int)param(WATER_P_TOOL);
    const float r = param(WATER_P_BRUSH);
    /* A tap shorter than a frame went down and up between two calls: it still
     * acts once, at the place it went down. */
    const int held = p->down || p->pressed;
    const int buttons = p->down ? p->buttons : p->press_buttons;
    const int secondary = (buttons & DEMO_BUTTON_SECONDARY) && !(buttons & DEMO_BUTTON_PRIMARY);
    const float x = p->down ? p->x : p->press_x;
    const float y = p->down ? p->y : p->press_y;

    /* Any tool held adds or removes energy (or water): the energy chart starts
     * again once it is let go. */
    g.touching = held;
    if (held) g.energy_stale = 1;

    sim.tool = TOOL_NONE;
    sim.tool_x = x;
    sim.tool_y = y;
    sim.tool_r = r;
    pointer_velocity(&sim.tool_vx, &sim.tool_vy);

    if (tool == WATER_T_GRAB) {       /* the engine throws with the hand's speed on release */
        if (!held) {
            body_release(&sim);
        } else if (sim.grab >= 0) {
            body_drag(&sim, x, y);
        } else if (p->pressed && body_grab(&sim, p->press_x, p->press_y) && p->down) {
            body_drag(&sim, x, y);    /* taken where it was touched, then follows */
        }
        return;
    }
    if (!held) {
        end_stroke();
        return;
    }
    /* As in the native program, the secondary button stirs with any water tool
     * (the tools before Grab); for Box and Ball it means heavy instead. */
    if (secondary && tool < WATER_T_GRAB) {
        sim.tool = TOOL_STIR;
        return;
    }
    switch (tool) {
    case WATER_T_PUSH: sim.tool = TOOL_PUSH; break;
    case WATER_T_STIR: sim.tool = TOOL_STIR; break;
    case WATER_T_POUR:
        if (time_passes) pour(&sim, x, y, r);
        break;
    case WATER_T_WALL: stroke(wall_paint, x, y, r); break;
    case WATER_T_ERASE:
        stroke(wall_erase, x, y, r);
        erase_bodies(x, y, r);
        break;
    case WATER_T_BOX:                 /* sizes as the native program: the brush sets them */
        if (p->pressed)
            body_add_box(&sim, p->press_x, p->press_y, 1.6f * r, 1.6f * r, 0.0f,
                         secondary ? HEAVY_DENSITY : LIGHT_DENSITY);
        break;
    case WATER_T_BALL:
        if (p->pressed)
            body_add_ball(&sim, p->press_x, p->press_y, 0.8f * r, secondary ? HEAVY_DENSITY : LIGHT_DENSITY);
        break;
    default: break;
    }
}

/* ---- Time ------------------------------------------------------------------ */

static void step_once(void *ctx)
{
    (void)ctx;
    fluid_step(&sim);
    g.chart_steps++;
    record_front();
    /* Asleep, nothing moves: no new points (and the frame is marked unchanged). */
    if (g.chart_steps % SAMPLE_STRIDE == 0 && !sim.asleep) sample_charts();
}

/* With slow motion on this returns the real seconds covered (simulated time
 * divided by SLOW_FACTOR), so the page's speed reading keeps meaning "keeping up"
 * and slow motion never looks like a device that is too slow (WAT-3). */
float demo_advance(float seconds, float budget_ms)
{
    if (!g.ready) return 0.0f;
    use_tools(seconds > 0.0f);
    const float scale = param(WATER_P_SLOW) > 0.5f ? SLOW_FACTOR : 1.0f;
    /* The 1/30 s cap is on real time, so slow motion cannot report more. */
    if (seconds > (float)DEMO_KIT_MAX_FRAME) seconds = (float)DEMO_KIT_MAX_FRAME;
    float done = demo_kit_advance(&g.clock, seconds * scale, budget_ms, step_once, NULL);
    demo_kit_pointer_consume(&g.ptr);
    compare_front();
    if (g.clock.last_steps > 0) {
        /* Per 60 Hz frame of simulated time, so the number compares across screens
         * and with the engine's own benchmarks. */
        float per_frame = g.clock.last_ms * (float)STEPS_PER_FRAME / (float)g.clock.last_steps;
        g.physics_ms = g.physics_ms > 0.0f ? g.physics_ms + 0.1f * (per_frame - g.physics_ms) : per_frame;
    }
    /* Leftover steps can push one call a few steps past the cap; at 1/60 s per
     * call this never bites, so the speed reading keeps its average. */
    const float real = done / scale;
    return real > (float)DEMO_KIT_MAX_FRAME ? (float)DEMO_KIT_MAX_FRAME : real;
}

/* ---- Frame ------------------------------------------------------------------ */

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

static int put_point(float *buf, int n, float x, float y, float r, float value, int style)
{
    float *o = buf + (size_t)n * DEMO_POINT_FLOATS;
    o[0] = x;
    o[1] = y;
    o[2] = r;
    o[3] = 0.0f;
    o[4] = value;
    o[5] = (float)style;
    return n + 1;
}

static int put_line(float *buf, int n, float x0, float y0, float x1, float y1, float width,
                    float value, int style)
{
    float *o = buf + (size_t)n * DEMO_LINE_FLOATS;
    o[0] = x0;
    o[1] = y0;
    o[2] = x1;
    o[3] = y1;
    o[4] = width;
    o[5] = value;
    o[6] = (float)style;
    return n + 1;
}

static int put_tri(float *buf, int n, const float c[6], float value, int style)
{
    float *o = buf + (size_t)n * DEMO_TRI_FLOATS;
    for (int k = 0; k < 3; k++) {
        o[4 * k + 0] = c[2 * k];
        o[4 * k + 1] = c[2 * k + 1];
        o[4 * k + 2] = value;
        o[4 * k + 3] = (float)style;
    }
    return n + 1;
}

/* Fluid particles coloured by speed. For the smooth surface each one is a blob
 * of the native radius, and those within a blob radius of a tank side are also
 * mirrored across it, so the surface meets the glass flat with no gap (DRW-3). */
static int pack_water(int dots)
{
    const float r = dots ? DOT_R : BLOB_R;
    int n = 0;
    for (int i = 0; i < sim.nf; i++) {
        float x = sim.x[i], y = sim.y[i];
        float v = clamp01(sqrtf(sim.vx[i] * sim.vx[i] + sim.vy[i] * sim.vy[i]) / FOAM_SPEED);
        n = put_point(water_buf, n, x, y, r, v, DEMO_STYLE_NORMAL);
        if (dots) continue;
        float mx = x < r ? -x : x > TANK_W - r ? 2.0f * TANK_W - x : x;
        float my = y < r ? -y : y > TANK_H - r ? 2.0f * TANK_H - y : y;
        if (mx != x) n = put_point(water_buf, n, mx, y, r, v, DEMO_STYLE_NORMAL);
        if (my != y) n = put_point(water_buf, n, x, my, r, v, DEMO_STYLE_NORMAL);
        if (mx != x && my != y) n = put_point(water_buf, n, mx, my, r, v, DEMO_STYLE_NORMAL);
    }
    return n;
}

/* Walls and object particles as blobs for the surface shader: where water
 * touches a solid it reaches the surface level sooner, so no dark seam shows. */
static int pack_solid(void)
{
    int n = 0;
    for (int i = MAX_FLUID; i < MAX_FLUID + sim.nw; i++)
        n = put_point(solid_buf, n, sim.x[i], sim.y[i], BLOB_R, 1.0f, DEMO_STYLE_NORMAL);
    for (int i = BODY0; i < BODY0 + sim.nbp; i++)
        n = put_point(solid_buf, n, sim.x[i], sim.y[i], BLOB_R, 1.0f, DEMO_STYLE_NORMAL);
    return n;
}

/* Walls drawn on top as plain dots: the tank's own (mostly outside the view) and
 * drawn ones. */
static int pack_walls(void)
{
    int n = 0;
    for (int i = MAX_FLUID; i < MAX_FLUID + sim.nw; i++)
        n = put_point(wall_buf, n, sim.x[i], sim.y[i], DOT_R, WALL_VALUE, DEMO_STYLE_NORMAL);
    return n;
}

/* Each object as a flat fill: two triangles for a box, a fan for a ball. */
static int pack_body_fills(void)
{
    int n = 0;
    for (int b = 0; b < sim.nbody; b++) {
        const Body *o = &sim.body[b];
        const float value = o->density < 1.0f ? FLOAT_FILL_VALUE : SINK_FILL_VALUE;
        const int style = b == sim.grab ? DEMO_STYLE_SELECTED : DEMO_STYLE_NORMAL;
        if (o->round) {
            for (int k = 0; k < BALL_SEGS; k++) {
                float a0 = 2.0f * PI_F * (float)k / BALL_SEGS, a1 = 2.0f * PI_F * (float)(k + 1) / BALL_SEGS;
                const float c[6] = { o->x, o->y, o->x + o->hw * cosf(a0), o->y + o->hw * sinf(a0),
                                     o->x + o->hw * cosf(a1), o->y + o->hw * sinf(a1) };
                n = put_tri(body_fill_buf, n, c, value, style);
            }
        } else {
            /* Corners of the box rotated by its angle (c, s are its cosine and sine). */
            float ux = o->c * o->hw, uy = o->s * o->hw, vx = -o->s * o->hh, vy = o->c * o->hh;
            const float p0x = o->x - ux - vx, p0y = o->y - uy - vy, p1x = o->x + ux - vx, p1y = o->y + uy - vy;
            const float p2x = o->x + ux + vx, p2y = o->y + uy + vy, p3x = o->x - ux + vx, p3y = o->y - uy + vy;
            const float t0[6] = { p0x, p0y, p1x, p1y, p2x, p2y };
            const float t1[6] = { p0x, p0y, p2x, p2y, p3x, p3y };
            n = put_tri(body_fill_buf, n, t0, value, style);
            n = put_tri(body_fill_buf, n, t1, value, style);
        }
    }
    return n;
}

static int pack_body_dots(void)
{
    int n = 0;
    for (int k = 0; k < sim.nbp; k++) {
        const Body *o = &sim.body[sim.bp_body[k]];
        const float value = o->density < 1.0f ? FLOAT_DOT_VALUE : SINK_DOT_VALUE;
        n = put_point(body_dot_buf, n, sim.x[BODY0 + k], sim.y[BODY0 + k], DOT_R, value, DEMO_STYLE_NORMAL);
    }
    return n;
}

/* The brush outline, like the native program's, while the pointer is down or a
 * mouse hovers. Boxes show their size as a square. */
static int pack_cursor(void)
{
    const int tool = (int)param(WATER_P_TOOL);
    if (!g.ptr.active || !(g.ptr.down || g.hover) || tool == WATER_T_GRAB) return 0;
    const float w = 0.015f, value = 1.0f, x = g.ptr.x, y = g.ptr.y;
    const float brush = param(WATER_P_BRUSH);
    int n = 0;
    if (tool == WATER_T_BOX) {
        const float h = 0.8f * brush;
        n = put_line(ring_buf, n, x - h, y - h, x + h, y - h, w, value, DEMO_STYLE_GHOST);
        n = put_line(ring_buf, n, x + h, y - h, x + h, y + h, w, value, DEMO_STYLE_GHOST);
        n = put_line(ring_buf, n, x + h, y + h, x - h, y + h, w, value, DEMO_STYLE_GHOST);
        n = put_line(ring_buf, n, x - h, y + h, x - h, y - h, w, value, DEMO_STYLE_GHOST);
        return n;
    }
    const float r = tool == WATER_T_BALL ? 0.8f * brush : brush;
    for (int k = 0; k < RING_SEGS; k++) {
        float a0 = 2.0f * PI_F * (float)k / RING_SEGS, a1 = 2.0f * PI_F * (float)(k + 1) / RING_SEGS;
        n = put_line(ring_buf, n, x + r * cosf(a0), y + r * sinf(a0), x + r * cosf(a1), y + r * sinf(a1),
                     w, value, DEMO_STYLE_GHOST);
    }
    return n;
}

/* ---- Inside view: the neighbour grid -------------------------------------------
 * The engine sorts particles into square cells of CELL = 2h + skin (grid.c), so
 * a particle's neighbours all lie in the 3 x 3 block of cells around its own,
 * and only those within the kernel radius 2h (REACH) push on it. This draws the
 * grid over the tank, that block and that circle around the pointer (or a spot
 * in the dam before any pointer), and marks the particles the search visits. */

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void grid_focus(float *x, float *y)
{
    *x = g.ptr.active ? clampf(g.ptr.x, 0.0f, TANK_W) : 2.0f;
    *y = g.ptr.active ? clampf(g.ptr.y, 0.0f, TANK_H) : 1.0f;
}

/* Cell index along one axis, as cell_index() in engines/fluid/src/grid.c. */
static int cell_of(float v, int cells)
{
    int c = (int)((v + GRID_PAD) / CELL) + 1;
    return c < 1 ? 1 : c > cells - 2 ? cells - 2 : c;
}

/* Left (or bottom) edge of cell c: cell c covers [(c - 1) CELL - pad, c CELL - pad). */
static float cell_edge(int c) { return (float)(c - 1) * CELL - GRID_PAD; }

static int pack_grid_lines(void)
{
    const int cap = GRID_LINES + RING_SEGS;
    float px, py;
    grid_focus(&px, &py);
    int n = 0;
    for (int c = 1; c < GRID_NX && n < cap; c++) {
        float x = cell_edge(c);
        if (x > 0.0f && x < TANK_W) n = put_line(grid_buf, n, x, 0.0f, x, TANK_H, 0.006f, 0.5f, DEMO_STYLE_GHOST);
    }
    for (int c = 1; c < GRID_NY && n < cap; c++) {
        float y = cell_edge(c);
        if (y > 0.0f && y < TANK_H) n = put_line(grid_buf, n, 0.0f, y, TANK_W, y, 0.006f, 0.5f, DEMO_STYLE_GHOST);
    }
    const int cx = cell_of(px, GRID_NX), cy = cell_of(py, GRID_NY);
    const float x0 = cell_edge(cx - 1), x1 = cell_edge(cx + 2), y0 = cell_edge(cy - 1), y1 = cell_edge(cy + 2);
    for (int k = 0; k < 4 && n + 2 <= cap; k++) {
        float x = cell_edge(cx - 1 + k), y = cell_edge(cy - 1 + k);
        n = put_line(grid_buf, n, x, y0, x, y1, 0.012f, 0.9f, DEMO_STYLE_NORMAL);
        n = put_line(grid_buf, n, x0, y, x1, y, 0.012f, 0.9f, DEMO_STYLE_NORMAL);
    }
    for (int k = 0; k < RING_SEGS && n < cap; k++) {
        float a0 = 2.0f * PI_F * (float)k / RING_SEGS, a1 = 2.0f * PI_F * (float)(k + 1) / RING_SEGS;
        n = put_line(grid_buf, n, px + REACH * cosf(a0), py + REACH * sinf(a0), px + REACH * cosf(a1),
                     py + REACH * sinf(a1), 0.012f, 1.0f, DEMO_STYLE_NORMAL);
    }
    return n;
}

/* Particles in the scanned block: bright inside the kernel radius, dim outside. */
static int pack_block_dots(void)
{
    float px, py;
    grid_focus(&px, &py);
    const int cx = cell_of(px, GRID_NX), cy = cell_of(py, GRID_NY);
    const float x0 = cell_edge(cx - 1), x1 = cell_edge(cx + 2), y0 = cell_edge(cy - 1), y1 = cell_edge(cy + 2);
    int n = 0;
    for (int i = 0; i < sim.nf && n < BLOCK_DOTS; i++) {
        float x = sim.x[i], y = sim.y[i];
        if (x < x0 || x >= x1 || y < y0 || y >= y1) continue;
        float dx = x - px, dy = y - py;
        float v = dx * dx + dy * dy < REACH * REACH ? 0.92f : 0.45f;
        n = put_point(block_buf, n, x, y, DOT_R, v, DEMO_STYLE_NORMAL);
    }
    return n;
}

/* A two-point flat line at `y` across the trace's time range. */
static int flat_line(float *xy, const DemoKitTrace *t, float y)
{
    xy[0] = 0.0f;
    xy[1] = y;
    xy[2] = t->count > 0 ? t->xy[2 * (t->count - 1)] : 0.0f;
    xy[3] = y;
    return 2;
}

static int pack_front(void)
{
    const double shift = front_shift();
    int n = 0;
    for (int k = FRONT_STRIDE - 1; k < g.front_count && n < FRONT_POINTS; k += FRONT_STRIDE) {
        front_xy[2 * n] = (float)((double)(k + 1) * g.front_per_step + shift);
        front_xy[2 * n + 1] = (float)front_z[k];
        n++;
    }
    return n;
}

static float max_compression(void)
{
    float worst = 0.0f;
    for (int i = 0; i < sim.nf; i++)
        if (sim.s[i] > worst) worst = sim.s[i];
    return worst;
}

/* Layers, in drawing order:
 *   water (WATER flag)  the page draws a surface from it, or dots (Look)
 *   solids (SOLID flag) Water look only: wall and object blobs for the shader
 *   walls               dots on top of the surface, unblurred
 *   object fills        triangles
 *   object particles    dots on the fills
 *   brush outline       lines, ghost style */
const DemoFrame *demo_frame(void)
{
    DemoFrame *fr = &g.frame;
    fr->view[0] = 0.0f;
    fr->view[1] = 0.0f;
    fr->view[2] = TANK_W;
    fr->view[3] = TANK_H;
    fr->metric_count = WATER_METRICS;
    fr->chart_count = 0;
    fr->sim_time = (float)g.clock.sim_time;
    for (int k = 0; k < DEMO_MAX_CHARTS; k++) fr->charts[k].kind = 0;
    if (!g.ready) {
        fr->changed = 1;
        fr->layer_count = 0;
        for (int k = 0; k < DEMO_MAX_METRICS; k++) fr->metrics[k] = 0.0f;
        return fr;
    }

    const int dots = (int)param(WATER_P_LOOK) == WATER_LOOK_DOTS;
    int n = 0;
    demo_kit_layer(&fr->layers[n++], DEMO_POINTS, pack_water(dots), water_buf, DEMO_PAL_SPEED, DEMO_FLAG_WATER);
    if (!dots)
        demo_kit_layer(&fr->layers[n++], DEMO_POINTS, pack_solid(), solid_buf, DEMO_PAL_MONO, DEMO_FLAG_SOLID);
    demo_kit_layer(&fr->layers[n++], DEMO_POINTS, pack_walls(), wall_buf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&fr->layers[n++], DEMO_TRIANGLES, pack_body_fills(), body_fill_buf, DEMO_PAL_HEAT, 0);
    demo_kit_layer(&fr->layers[n++], DEMO_POINTS, pack_body_dots(), body_dot_buf, DEMO_PAL_HEAT, 0);
    demo_kit_layer(&fr->layers[n++], DEMO_LINES, pack_cursor(), ring_buf, DEMO_PAL_MONO, 0);
    /* Inside view, always present (empty when off): grid lines, then the block's particles. */
    const int grid = (int)param(WATER_P_GRID) != 0;
    demo_kit_layer(&fr->layers[n++], DEMO_LINES, grid ? pack_grid_lines() : 0, grid_buf, DEMO_PAL_MONO, 0);
    demo_kit_layer(&fr->layers[n++], DEMO_POINTS, grid ? pack_block_dots() : 0, block_buf, DEMO_PAL_HEAT, 0);
    fr->layer_count = n;

    /* Proof charts. Series 0 measured, series 1 the reference; axes fit the data. */
    if (g.column) {
        DemoChart *c = demo_kit_chart(fr, WATER_C_FRONT, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, front_xy, pack_front());
        demo_kit_chart_series(c, mm_xy, WATER_MM_POINTS);
    }
    if (energy_trace.count > 0 && sim.nbody == 0) {
        DemoChart *c = demo_kit_chart(fr, WATER_C_ENERGY, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, energy_trace.xy, energy_trace.count);
        demo_kit_chart_series(c, energy_ref, flat_line(energy_ref, &energy_trace, 100.0f));
    }
    if (comp_trace.count > 0) {
        DemoChart *c = demo_kit_chart(fr, WATER_C_COMPRESSION, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, comp_trace.xy, comp_trace.count);
        demo_kit_chart_series(c, comp_ref, flat_line(comp_ref, &comp_trace, 1.0f));
    }

    for (int k = 0; k < DEMO_MAX_METRICS; k++) fr->metrics[k] = 0.0f;
    fr->metrics[WATER_M_PARTICLES] = (float)sim.nf;
    fr->metrics[WATER_M_PHYSICS] = g.physics_ms;
    fr->metrics[WATER_M_COMPRESSION] = 100.0f * max_compression();
    fr->metrics[WATER_M_FRONT_ERROR] = front_error();
    fr->metrics[WATER_M_ENERGY] = g.energy_pct;
    fr->metrics[WATER_M_MEAN_COMPRESSION] = g.mean_comp;

    /* WAT-8: once the fluid sleeps and nothing touches it, the picture is the
     * same as last time. The frame on which it falls asleep is still drawn,
     * because falling asleep sets every speed, and so every colour, to zero. */
    const int stepped = sim.steps != g.frame_steps;
    const int moved = stepped && !(sim.asleep && g.frame_asleep);
    fr->changed = g.redraw || moved || g.ptr.down;
    g.redraw = 0;
    g.frame_steps = sim.steps;
    g.frame_asleep = sim.asleep;
    return fr;
}
