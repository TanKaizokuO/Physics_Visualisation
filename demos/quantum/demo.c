/* demo.c: the quantum demo, adapting the Schrodinger solver in qm.c to the
 * interface in shared/demo.h. It follows demos/ripple/demo.c: static state, a
 * demo_kit parameter table, input applied once per demo_advance (IF-2), fixed
 * steps through demo_kit_advance.
 *
 * The world is the solver's grid, one unit per cell (x and y 0..256). The
 * frame's view leaves out the 24-cell absorbing band at every edge and adds,
 * to the right of the grid, the detection screen seen face on: the slits are
 * long in the third direction, so each detected electron is a dot at its
 * height y, spread across the panel at random (the position along the slit,
 * which the 2D model does not resolve).
 *
 * Detection (the Born rule): the probability that crosses the screen line
 * during a step, row by row, is the current j_x times dt. Each launch stands
 * for a stream of ELECTRONS identical electrons sent one at a time, so the
 * screen owes ELECTRONS times that probability in dots; each dot's row is
 * drawn with the seeded generator from the step's flux profile.
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "demo.h"
#include "demo_kit.h"
#include "qm.h"
#include "rng.h"
#include "scene.h"

#define PI     3.14159265358979323846
#define TWO_PI 6.28318530717958647692

#define N    SCENE_N
#define EDGE SCENE_EDGE

#define ELECTRONS    3000.0 /* electrons per launch                           */
#define MAX_DOTS     4000   /* the screen keeps the latest 4,000 dots          */
#define RECENT       12     /* newest dots drawn larger, and on the screen line */
#define DOTS_PER_STEP 64    /* at most; the rest wait for the next step        */
#define BIN_CELLS    4      /* histogram bin, cells                            */
#define SCREEN_ROWS  (N - 2 * EDGE)
#define BINS         (SCREEN_ROWS / BIN_CELLS)
#define THEORY_PTS   (SCREEN_ROWS + 1)
#define TRACE_CAP    512
#define BRUSH        3.0    /* wall brush radius, cells                        */
#define PANEL_GAP    8.0f   /* grid edge to the screen panel, cells           */
#define PANEL_W      56.0f
#define GONE_LEVEL   0.003  /* probability in the box below which it is empty */
#define REPEAT_PAUSE 20.0   /* solver time the box stays empty before a relaunch */
#define KNEE         0.4    /* |psi|^2 drawn at 0.71 of the palette: KNEE below the exposure */
#define KNEE_AMP     0.5    /* the same for |psi| in the Phase view            */

/* Must match the "params" list in INFO below, entry for entry. */
static DemoParam params[P_COUNT] = {
    /*                 min    max    value  default restart integer */
    [P_TOOL]       = { 0.0f,  2.0f,  0.0f,  0.0f,   0,      1 },
    [P_WAVELENGTH] = { 6.0f,  16.0f, 8.0f,  8.0f,   0,      0 },
    [P_GAP]        = { 24.0f, 80.0f, 48.0f, 48.0f,  0,      1 },
    [P_WIDTH]      = { 2.0f,  24.0f, 6.0f,  6.0f,   0,      1 },
    [P_BARRIER]    = { 0.5f,  10.0f, 6.0f,  6.0f,   0,      0 },
    [P_MEASURE]    = { 0.0f,  1.0f,  1.0f,  1.0f,   0,      1 },
    [P_REPEAT]     = { 0.0f,  1.0f,  1.0f,  1.0f,   0,      1 },
    [P_PHASE]      = { 0.0f,  1.0f,  0.0f,  0.0f,   0,      1 },
    [P_EDGES]      = { 0.0f,  1.0f,  0.0f,  0.0f,   0,      1 },
};

static const char INFO[] =
    "{\"abi\":2,\"id\":\"quantum\",\"name\":\"Quantum slits\","
    "\"summary\":\"An electron's wave function passes through two slits, and a screen catches "
    "electrons one dot at a time until the bands appear.\","
    "\"hint\":\"Drag from a point to launch an electron the way you drag\","
    "\"about\":\"The Schr\xc3\xb6" "dinger equation on a 256 by 256 grid, in units where "
    "\xc4\xa7 = m = 1 and lengths are cells, solved by the split-step Fourier method: half a step "
    "of the potential, a whole step of kinetic energy in Fourier space through a radix-2 FFT, "
    "half a step of potential. Walls are a high potential; a complex absorbing potential at the "
    "edges, out of view, swallows the waves before the periodic grid wraps them round. The "
    "screen marks where each electron lands, at random with the probability the flux gives, so "
    "the bands build up dot by dot. The test checks the norm, a free packet's spreading, the "
    "bright bands against the path difference with \xce\xbb = 2\xcf\x80/k, the energy, and "
    "tunnelling against the exact formula. Limits: two dimensions only; a sharp barrier on this "
    "grid lets through a few per cent less than the formula at short wavelengths.\","
    "\"world\":{\"x0\":24,\"y0\":24,\"x1\":300,\"y1\":232},"
    "\"scenes\":[{\"id\":0,\"name\":\"Two slits\"},{\"id\":1,\"name\":\"One slit\"},"
    "{\"id\":2,\"name\":\"Free packet\"},{\"id\":3,\"name\":\"Tunnelling\"}],"
    "\"params\":["
    "{\"id\":0,\"name\":\"Tool\",\"kind\":\"choice\",\"options\":[\"Launch\",\"Draw wall\","
    "\"Erase wall\"],\"default\":0},"
    "{\"id\":1,\"name\":\"Wavelength\",\"kind\":\"range\",\"unit\":\"cells\",\"min\":6,\"max\":16,"
    "\"step\":0.5,\"default\":8,\"restart\":false},"
    "{\"id\":2,\"name\":\"Slit gap\",\"kind\":\"range\",\"unit\":\"cells\",\"min\":24,\"max\":80,"
    "\"step\":1,\"default\":48,\"restart\":false},"
    "{\"id\":3,\"name\":\"Slit width\",\"kind\":\"range\",\"unit\":\"cells\",\"min\":2,\"max\":24,"
    "\"step\":1,\"default\":6,\"restart\":false},"
    "{\"id\":4,\"name\":\"Barrier height\",\"kind\":\"range\",\"unit\":\"\xc3\x97 E\",\"min\":0.5,"
    "\"max\":10,\"step\":0.05,\"default\":6,\"restart\":false},"
    "{\"id\":5,\"name\":\"Measure\",\"kind\":\"toggle\",\"default\":1},"
    "{\"id\":6,\"name\":\"Repeat\",\"kind\":\"toggle\",\"default\":1},"
    "{\"id\":7,\"name\":\"Phase (Re \xcf\x88)\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true},"
    "{\"id\":8,\"name\":\"Absorbing edges\",\"kind\":\"toggle\",\"default\":0,\"overlay\":true}],"
    "\"tool_param\":0,"
    "\"tools\":[{\"id\":0,\"name\":\"Launch\",\"hint\":\"Press where the electron starts and drag "
    "the way it should go\"},"
    "{\"id\":1,\"name\":\"Draw wall\",\"hint\":\"Drag to draw a wall, a high potential\"},"
    "{\"id\":2,\"name\":\"Erase wall\",\"hint\":\"Drag over a wall to remove it; the right button "
    "always erases\"}],"
    "\"actions\":[{\"id\":0,\"name\":\"Launch again\"},{\"id\":1,\"name\":\"Clear screen\"},"
    "{\"id\":2,\"name\":\"Clear walls\"}],"
    "\"metrics\":[{\"name\":\"Detections\",\"unit\":\"\"},{\"name\":\"In the box\",\"unit\":\"%\"},"
    "{\"name\":\"Through the screen\",\"unit\":\"%\"},{\"name\":\"Exact T\",\"unit\":\"%\"},"
    "{\"name\":\"Wavelength\",\"unit\":\"cells\"},{\"name\":\"Energy k\xc2\xb2/2\",\"unit\":\"\"},"
    "{\"name\":\"Width \xcf\x83\",\"unit\":\"cells\"},{\"name\":\"Exact \xcf\x83\",\"unit\":\"cells\"},"
    "{\"name\":\"Time\",\"unit\":\"\"},{\"name\":\"Physics\",\"unit\":\"ms\"},"
    "{\"name\":\"Steps\",\"unit\":\"\"}],"
    "\"charts\":["
    "{\"title\":\"Detection screen\",\"x\":\"Height on the screen (cells from the axis)\","
    "\"y\":\"Dots per 4 cells\",\"series\":[\"Detected\",\"Far field (Fraunhofer)\"]},"
    "{\"title\":\"Packet width\",\"x\":\"Time\",\"y\":\"\xcf\x83 (cells)\","
    "\"series\":[\"Measured\",\"Exact\"]},"
    "{\"title\":\"Tunnelling\",\"x\":\"Time\",\"y\":\"Through the screen (%)\","
    "\"series\":[\"Measured\",\"Exact T\"]}],"
    "\"equations\":["
    "{\"text\":\"i\xc4\xa7 \xe2\x88\x82\xcf\x88/\xe2\x88\x82t = \xe2\x88\x92(\xc4\xa7\xc2\xb2/2m) "
    "\xe2\x88\x87\xc2\xb2\xcf\x88 + V\xcf\x88\",\"metrics\":[1]},"
    "{\"text\":\"\xce\xbb = 2\xcf\x80/k = h/p,   E = \xc4\xa7\xc2\xb2k\xc2\xb2/2m\",\"metrics\":[4,5]},"
    "{\"text\":\"Bright bands: \xe2\x88\x9a(L\xc2\xb2 + (y + d/2)\xc2\xb2) \xe2\x88\x92 "
    "\xe2\x88\x9a(L\xc2\xb2 + (y \xe2\x88\x92 d/2)\xc2\xb2) = m\xce\xbb\",\"metrics\":[0,2]},"
    "{\"text\":\"\xcf\x83(t) = \xcf\x83\xe2\x82\x80 \xe2\x88\x9a(1 + (\xc4\xa7t / 2m\xcf\x83\xe2\x82\x80\xc2\xb2)\xc2\xb2)\","
    "\"metrics\":[6,7,8]},"
    "{\"text\":\"T = [1 + V\xe2\x82\x80\xc2\xb2 sinh\xc2\xb2(\xce\xba" "a) / 4E(V\xe2\x82\x80 \xe2\x88\x92 E)]\xe2\x81\xbb\xc2\xb9,   "
    "\xce\xba = \xe2\x88\x9a(2m(V\xe2\x82\x80 \xe2\x88\x92 E))/\xc4\xa7\",\"metrics\":[2,3]}],"
    "\"autoplay\":{\"loop_s\":8,\"keys\":[{\"t\":0,\"x\":60,\"y\":128,\"b\":0},"
    "{\"t\":0.4,\"x\":60,\"y\":128,\"b\":1},{\"t\":0.9,\"x\":92,\"y\":128,\"b\":1},"
    "{\"t\":1.0,\"x\":92,\"y\":128,\"b\":0}]}}";

static struct {
    int    scene;      /* -1 until the first demo_init                       */
    int    last_scene; /* the scene loaded before, for the scene presets      */
    Rng    rng;

    /* The packet in flight and the launch it came from (Launch again, Repeat). */
    double lx, ly, ldx, ldy; /* start and unit direction                     */
    double along, across;    /* widths of this scene's packets               */
    double lambda, k;        /* wavelength and wavenumber at the launch       */
    double t_launch;         /* solver time since the launch                  */
    double gone;             /* solver time the box has been empty            */
    double exact_t;          /* tunnelling: the exact transmission, or 0      */

    /* What changed since the last demo_advance (IF-2). */
    int relaunch;  /* wavelength: new packet                                 */
    int geometry;  /* slit gap or width: rebuild the slits                   */
    int potential; /* barrier height: rebuild the potential                  */

    /* Detection. */
    double through; /* signed probability through the screen since the launch */
    double budget;  /* dots owed                                             */
    int    dots_total, dot_head, dot_count;

    /* Display. */
    double peak;     /* smoothed |psi|^2 drawn at full colour                 */
    double norm, width;

    /* Tools. */
    DemoStepper      stepper;
    DemoPointerState ptr;
    int    aiming;
    float  aim_x, aim_y;
    int    stroke, stroke_on;
    double stroke_x, stroke_y;
    int    cursor;
    float  cursor_x, cursor_y;

    int       dirty;
    DemoFrame frame;
} g = { .scene = -1, .last_scene = -1 };

/* The wall field, 0..1 per cell: the potential is V0 times it. */
static float wall[N * N];
/* Display buffers, one window of the grid each. */
static float disp[N * N], wall_disp[N * N], edge_disp[N * N];
static float backdrop[1] = { 1.0f };

/* The screen. */
static double screen_flux[N]; /* time-integrated flux per row since the launch */
static double row_flux[N];
static double cum[N];
static float  dot_z[MAX_DOTS], dot_y[MAX_DOTS];
static float  dot_layer[(MAX_DOTS + 2 * RECENT) * DEMO_POINT_FLOATS];
static float  line_layer[2 * DEMO_LINE_FLOATS];
static float  ghost_layer[2 * DEMO_POINT_FLOATS];

/* Charts. */
static float hist_xy[2 * BINS], theory_xy[2 * THEORY_PTS], level_xy[4];
static float width_xy[2 * TRACE_CAP], width_ref_xy[2 * TRACE_CAP], tunnel_xy[2 * TRACE_CAP];
static DemoKitTrace tr_width = { width_xy, TRACE_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static DemoKitTrace tr_width_ref = { width_ref_xy, TRACE_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0 };
static DemoKitTrace tr_tunnel = { tunnel_xy, TRACE_CAP, 0, DEMO_KIT_TRACE_THIN, 1, 0 };

/* ---- Small helpers ------------------------------------------------------------ */

static int has_slits(void)
{
    return g.scene == SCENE_TWO_SLITS || g.scene == SCENE_ONE_SLIT;
}

/* Energy of a packet at the current wavelength: walls and the absorber scale with it. */
static double param_energy(void)
{
    const double k = TWO_PI / params[P_WAVELENGTH].value;
    return 0.5 * k * k;
}

/* 0 at u = -1, 1 at u = +1, smooth in between. */
static double smooth01(double u)
{
    double t = 0.5 + 0.5 * u;
    t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
    return t * t * (3.0 - 2.0 * t);
}

/* 1 inside [lo, hi], 0 outside, with soft edges h wide either side (h = 0: sharp). */
static double soft_box(double c, double lo, double hi, double h)
{
    if (h <= 0.0) return c > lo && c < hi ? 1.0 : 0.0;
    return smooth01((c - lo) / h) * smooth01((hi - c) / h);
}

/* The slits this scene builds: centres (cells) and the open width. */
static int slit_layout(double centre[2], double *width)
{
    const double d = params[P_GAP].value, w = params[P_WIDTH].value;
    *width = w;
    if (g.scene == SCENE_TWO_SLITS) {
        centre[0] = SCENE_AXIS_Y - 0.5 * d;
        centre[1] = SCENE_AXIS_Y + 0.5 * d;
        return 2;
    }
    if (g.scene == SCENE_ONE_SLIT) {
        centre[0] = centre[1] = SCENE_AXIS_Y;
        return 1;
    }
    return 0;
}

/* ---- Potential -------------------------------------------------------------------- */

/* V = wall * V0 over a rectangle of cells, then the solver's table there. */
static void push_potential(int i0, int j0, int i1, int j1)
{
    if (i0 < 0) i0 = 0;
    if (j0 < 0) j0 = 0;
    if (i1 > N - 1) i1 = N - 1;
    if (j1 > N - 1) j1 = N - 1;
    const double v0 = params[P_BARRIER].value * param_energy();
    double *v = qm_potential();
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) v[j * N + i] = v0 * wall[j * N + i];
    qm_potential_changed(i0, j0, i1, j1);
}

/* The whole potential and the absorber, which both scale with the energy. */
static void push_all(void)
{
    const double v0 = params[P_BARRIER].value * param_energy();
    double *v = qm_potential();
    for (int k = 0; k < N * N; k++) v[k] = v0 * wall[k];
    qm_set_absorber((double)EDGE, SCENE_ABSORB * param_energy()); /* rebuilds the table */
}

/* Stamps the scene's slit barrier into its columns (two cells of margin
 * for the soft edges), leaving walls drawn elsewhere alone. */
static void stamp_slits(void)
{
    double centre[2], w;
    const int count = slit_layout(centre, &w);
    if (count == 0) return;
    const double x0 = SCENE_BARRIER_X, x1 = SCENE_BARRIER_X + SCENE_BARRIER_T;
    const int i0 = (int)x0 - 2, i1 = (int)x1 + 1;
    for (int j = 0; j < N; j++) {
        const double y = j + 0.5;
        double open = 0.0;
        for (int s = 0; s < count; s++) open += soft_box(y, centre[s] - 0.5 * w, centre[s] + 0.5 * w, SCENE_SOFT);
        if (open > 1.0) open = 1.0;
        for (int i = i0; i <= i1; i++) {
            const double bar = soft_box(i + 0.5, x0, x1, SCENE_SOFT);
            wall[j * N + i] = (float)(bar * (1.0 - open));
        }
    }
}

static void stamp_tunnel(void)
{
    const double x0 = SCENE_TUNNEL_X, x1 = SCENE_TUNNEL_X + SCENE_TUNNEL_A;
    for (int j = 0; j < N; j++)
        for (int i = (int)x0 - 1; i <= (int)x1 + 1; i++) wall[j * N + i] = (float)soft_box(i + 0.5, x0, x1, 0.0);
}

/* One dab of the brush: draw raises the wall towards 1, erase lowers it to 0. */
static void brush_disc(double cx, double cy, int on)
{
    const int i0 = (int)floor(cx - BRUSH - 1.0), i1 = (int)ceil(cx + BRUSH + 1.0);
    const int j0 = (int)floor(cy - BRUSH - 1.0), j1 = (int)ceil(cy + BRUSH + 1.0);
    for (int j = j0 < 0 ? 0 : j0; j <= j1 && j < N; j++) {
        for (int i = i0 < 0 ? 0 : i0; i <= i1 && i < N; i++) {
            const double d = hypot(i + 0.5 - cx, j + 0.5 - cy);
            const double a = smooth01((BRUSH - d) / SCENE_SOFT);
            float *w = &wall[j * N + i];
            if (on) {
                if (a > *w) *w = (float)a;
            } else {
                *w = (float)(*w * (1.0 - a));
            }
        }
    }
    push_potential(i0, j0, i1, j1);
}

static void brush_segment(double x0, double y0, double x1, double y1, int on)
{
    const double len = hypot(x1 - x0, y1 - y0);
    const int n = (int)ceil(len / (0.5 * BRUSH));
    for (int s = 1; s <= n; s++) {
        const double t = (double)s / n;
        brush_disc(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, on);
    }
}

/* ---- Exact references -------------------------------------------------------------- */

/* Transmission through a rectangular barrier of height v0 and width a at
 * energy e (hbar = m = 1). */
static double barrier_t(double e, double v0, double a)
{
    if (e <= 0.0) return 0.0;
    if (e < v0) {
        const double kap = sqrt(2.0 * (v0 - e)), s = sinh(kap * a);
        return 1.0 / (1.0 + v0 * v0 * s * s / (4.0 * e * (v0 - e)));
    }
    if (e > v0) {
        const double q = sqrt(2.0 * (e - v0)), s = sin(q * a);
        return 1.0 / (1.0 + v0 * v0 * s * s / (4.0 * e * (e - v0)));
    }
    return 1.0 / (1.0 + 0.5 * e * a * a);
}

/* The tunnelling scene's exact transmission for the packet in flight: the
 * formula averaged over the packet's distribution of kx, a Gaussian of mean
 * k cos(theta) and variance cos^2/(4 along^2) + sin^2/(4 across^2), by
 * Simpson's rule over +-6 standard deviations. 0 if it does not apply. */
static void update_exact_t(void)
{
    g.exact_t = 0.0;
    if (g.scene != SCENE_TUNNEL || g.lx >= SCENE_TUNNEL_X || g.ldx <= 0.0) return;
    const double mean = g.k * g.ldx;
    const double sd = sqrt(g.ldx * g.ldx / (4.0 * g.along * g.along) + g.ldy * g.ldy / (4.0 * g.across * g.across));
    const double v0 = params[P_BARRIER].value * 0.5 * g.k * g.k;
    enum { STEPS = 240 };
    const double lo = mean - 6.0 * sd, h = 12.0 * sd / STEPS;
    double sum = 0.0, wsum = 0.0;
    for (int s = 0; s <= STEPS; s++) {
        const double kx = lo + s * h, u = (kx - mean) / sd;
        const double w = (s == 0 || s == STEPS ? 1.0 : (s & 1) ? 4.0 : 2.0) * exp(-0.5 * u * u);
        wsum += w;
        if (kx > 0.0) sum += w * barrier_t(0.5 * kx * kx, v0, SCENE_TUNNEL_A);
    }
    g.exact_t = wsum > 0.0 ? sum / wsum : 0.0;
}

static double exact_width(void)
{
    if (g.scene != SCENE_FREE) return 0.0;
    const double s0 = FREE_SIGMA, r = g.t_launch / (2.0 * s0 * s0);
    return s0 * sqrt(1.0 + r * r);
}

/* ---- Packets and the screen ---------------------------------------------------------- */

static void clear_screen(void)
{
    g.dots_total = 0;
    g.dot_head = 0;
    g.dot_count = 0;
    g.budget = 0.0;
}

static double max_density(int from_col)
{
    const double *re = qm_re(), *im = qm_im();
    double m = 0.0;
    for (int j = EDGE; j < N - EDGE; j++)
        for (int i = from_col; i < N - EDGE; i++) {
            const double p = re[j * N + i] * re[j * N + i] + im[j * N + i] * im[j * N + i];
            if (p > m) m = p;
        }
    return m;
}

static void launch(double x, double y, double dx, double dy)
{
    const double lo = EDGE + 4.0, hi = N - EDGE - 4.0;
    x = x < lo ? lo : x > hi ? hi : x;
    y = y < lo ? lo : y > hi ? hi : y;
    const double len = hypot(dx, dy);
    if (!(len >= 4.0)) { /* a tap, or a tiny drag: straight to the right */
        dx = 1.0;
        dy = 0.0;
    } else {
        dx /= len;
        dy /= len;
    }
    g.lx = x;
    g.ly = y;
    g.ldx = dx;
    g.ldy = dy;
    g.lambda = params[P_WAVELENGTH].value;
    g.k = TWO_PI / g.lambda;
    qm_set_packet(x, y, g.along, g.across, g.k * dx, g.k * dy);
    g.t_launch = 0.0;
    g.gone = 0.0;
    g.through = 0.0;
    memset(screen_flux, 0, sizeof screen_flux);
    demo_kit_trace_reset(&tr_width);
    demo_kit_trace_reset(&tr_width_ref);
    demo_kit_trace_reset(&tr_tunnel);
    update_exact_t();
    g.peak = max_density(EDGE);
    g.dirty = 1;
}

static void relaunch(void)
{
    launch(g.lx, g.ly, g.ldx * 100.0, g.ldy * 100.0);
}

/* The flux through the screen during the step just taken, and the dots it owes. */
static void detect(void)
{
    qm_flux_x(SCENE_SCREEN_COL, row_flux);
    const double dt = SCENE_QDT;
    double total = 0.0, pos = 0.0;
    for (int j = 0; j < N; j++) {
        screen_flux[j] += row_flux[j] * dt;
        total += row_flux[j];
    }
    g.through += total * dt;
    for (int j = EDGE; j < N - EDGE; j++) {
        pos += row_flux[j] > 0.0 ? row_flux[j] : 0.0;
        cum[j] = pos;
    }
    if (params[P_MEASURE].value < 0.5f || !(pos > 0.0)) return;
    g.budget += ELECTRONS * pos * dt;
    int made = 0;
    while (g.budget >= 1.0 && made < DOTS_PER_STEP) {
        const double u = rng_float(&g.rng) * pos;
        int lo = EDGE, hi = N - EDGE - 1;
        while (lo < hi) { /* first row whose running sum passes u */
            const int mid = (lo + hi) / 2;
            if (cum[mid] > u) hi = mid;
            else lo = mid + 1;
        }
        dot_y[g.dot_head] = (float)lo + rng_float(&g.rng);
        dot_z[g.dot_head] = rng_float(&g.rng);
        g.dot_head = (g.dot_head + 1) % MAX_DOTS;
        if (g.dot_count < MAX_DOTS) g.dot_count++;
        g.dots_total++;
        g.budget -= 1.0;
        made++;
    }
    if (g.budget > 4.0 * DOTS_PER_STEP) g.budget = 4.0 * DOTS_PER_STEP; /* never a backlog */
}

/* ---- Scenes ---------------------------------------------------------------------------- */

/* Parameters a scene sets on purpose when it is loaded after another one. */
static void scene_presets(void)
{
    switch (g.scene) {
    case SCENE_TWO_SLITS:
        demo_kit_param_set(params, P_COUNT, P_WAVELENGTH, (float)SLITS_LAMBDA);
        demo_kit_param_set(params, P_COUNT, P_GAP, (float)SLITS_GAP);
        demo_kit_param_set(params, P_COUNT, P_WIDTH, (float)SLITS_WIDTH);
        demo_kit_param_set(params, P_COUNT, P_BARRIER, (float)WALL_HEIGHT);
        break;
    case SCENE_ONE_SLIT:
        demo_kit_param_set(params, P_COUNT, P_WAVELENGTH, (float)SLITS_LAMBDA);
        demo_kit_param_set(params, P_COUNT, P_WIDTH, (float)ONE_SLIT_WIDTH);
        demo_kit_param_set(params, P_COUNT, P_BARRIER, (float)WALL_HEIGHT);
        break;
    case SCENE_FREE:
        demo_kit_param_set(params, P_COUNT, P_WAVELENGTH, (float)SLITS_LAMBDA);
        demo_kit_param_set(params, P_COUNT, P_BARRIER, (float)WALL_HEIGHT);
        break;
    default: /* SCENE_TUNNEL */
        demo_kit_param_set(params, P_COUNT, P_WAVELENGTH, (float)TUNNEL_LAMBDA);
        demo_kit_param_set(params, P_COUNT, P_BARRIER, (float)TUNNEL_HEIGHT);
        break;
    }
}

static void build_scene(void)
{
    qm_setup(N, N, SCENE_QDT);
    memset(wall, 0, sizeof wall);
    if (has_slits()) stamp_slits();
    if (g.scene == SCENE_TUNNEL) stamp_tunnel();
    push_all();
    clear_screen();
    switch (g.scene) {
    case SCENE_FREE:
        g.along = g.across = FREE_SIGMA;
        launch(FREE_X0, SCENE_AXIS_Y, 1.0, 0.0);
        break;
    case SCENE_TUNNEL:
        g.along = TUNNEL_ALONG;
        g.across = TUNNEL_ACROSS;
        launch(TUNNEL_X0, SCENE_AXIS_Y, 1.0, 0.0);
        break;
    default:
        g.along = SLITS_ALONG;
        g.across = SLITS_ACROSS;
        launch(SLITS_X0, SCENE_AXIS_Y, 1.0, 0.0);
        break;
    }
}

/* Changes from demo_set_param, applied once per demo_advance (IF-2). */
static void apply_params(void)
{
    if (g.geometry) {
        if (has_slits()) {
            stamp_slits();
            g.potential = 1;
            g.relaunch = 1;
        }
        g.geometry = 0;
    }
    if (g.relaunch) { /* a new wavelength changes E, so walls and absorber too */
        push_all();
        clear_screen();
        relaunch();
        g.relaunch = 0;
        g.potential = 0;
    }
    if (g.potential) {
        push_all();
        update_exact_t();
        g.potential = 0;
        g.dirty = 1;
    }
}

/* ---- Tools ---------------------------------------------------------------------------- */

static void apply_input(void)
{
    DemoPointerState *p = &g.ptr;
    const int tool = (int)params[P_TOOL].value;

    if (p->pressed) {
        const int secondary = (p->press_buttons & DEMO_BUTTON_SECONDARY) != 0;
        if (tool == TOOL_LAUNCH && !secondary) {
            g.aiming = 1;
            g.aim_x = p->press_x;
            g.aim_y = p->press_y;
            g.stroke = 0;
        } else { /* the wall tools; the right button always erases */
            g.aiming = 0;
            g.stroke = 1;
            g.stroke_on = tool == TOOL_DRAW && !secondary;
            g.stroke_x = p->press_x;
            g.stroke_y = p->press_y;
            brush_disc(g.stroke_x, g.stroke_y, g.stroke_on);
        }
        g.dirty = 1;
    }
    if (g.aiming) {
        if (!p->down) { /* released: go */
            launch(g.aim_x, g.aim_y, p->x - g.aim_x, p->y - g.aim_y);
            g.aiming = 0;
        }
        g.dirty = 1;
    }
    if (g.stroke) {
        if (p->x != g.stroke_x || p->y != g.stroke_y) {
            brush_segment(g.stroke_x, g.stroke_y, p->x, p->y, g.stroke_on);
            g.stroke_x = p->x;
            g.stroke_y = p->y;
            g.dirty = 1;
        }
        if (!p->down) g.stroke = 0;
    }

    const int show = p->active && (tool == TOOL_DRAW || tool == TOOL_ERASE);
    if (show != g.cursor || (show && (p->x != g.cursor_x || p->y != g.cursor_y))) g.dirty = 1;
    g.cursor = show;
    g.cursor_x = p->x;
    g.cursor_y = p->y;

    demo_kit_pointer_consume(p);
}

/* ---- Stepping --------------------------------------------------------------------------- */

static void step_once(void *ctx)
{
    (void)ctx;
    qm_step();
    g.t_launch += SCENE_QDT;
    detect();
}

/* After the steps of one demo_advance: probability, width, exposure, charts, Repeat. */
static void after_steps(double solver_time)
{
    double sx, sy;
    qm_moments(NULL, NULL, &sx, &sy);
    g.norm = qm_norm();
    g.width = sqrt(0.5 * (sx * sx + sy * sy));

    /* Exposure: the brightest |psi|^2 in view or, with slits, behind the
     * slits once something has come through, so the faint bands are drawn
     * bright and the reflected wave, often ten times brighter, saturates. */
    const double all = max_density(EDGE);
    double target = all;
    if (has_slits()) {
        const double behind = max_density((int)(SCENE_BARRIER_X + SCENE_BARRIER_T) + 2);
        if (behind > 0.02 * all) target = behind;
    }
    g.peak += (target - g.peak) * 0.2;
    if (!(g.peak > 1e-12)) g.peak = 1e-12;

    demo_kit_trace_push(&tr_width, (float)g.t_launch, (float)g.width);
    demo_kit_trace_push(&tr_width_ref, (float)g.t_launch, (float)exact_width());
    demo_kit_trace_push(&tr_tunnel, (float)g.t_launch, (float)(100.0 * g.through));

    if (g.norm < GONE_LEVEL) {
        g.gone += solver_time;
        if (g.gone >= REPEAT_PAUSE && params[P_REPEAT].value > 0.5f) relaunch();
    } else {
        g.gone = 0.0;
    }
}

/* ---- The nine interface functions ---------------------------------------------------------- */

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
    if (scene != g.last_scene) scene_presets();
    g.last_scene = scene;
    rng_seed(&g.rng, seed);
    demo_kit_stepper_reset(&g.stepper, SCENE_DT);
    g.relaunch = g.geometry = g.potential = 0;
    g.aiming = 0;
    g.stroke = 0;
    demo_kit_pointer_consume(&g.ptr); /* a press from before the reset is stale */
    build_scene();
    g.norm = qm_norm();
    g.width = 0.0;
    {
        double sx, sy;
        qm_moments(NULL, NULL, &sx, &sy);
        g.width = sqrt(0.5 * (sx * sx + sy * sy));
    }
    g.dirty = 1;
    return 1;
}

float demo_advance(float seconds, float budget_ms)
{
    if (g.scene < 0) return 0.0f;
    apply_params();
    apply_input();
    const float done = demo_kit_advance(&g.stepper, seconds, budget_ms, step_once, NULL);
    if (g.stepper.last_steps > 0) {
        after_steps(g.stepper.last_steps * SCENE_QDT);
        g.dirty = 1;
    }
    return done;
}

void demo_pointer(int id, float x, float y, int buttons)
{
    if (id != 0) return; /* one hand at a time: the mouse or the first finger */
    demo_kit_pointer(&g.ptr, x, y, buttons);
}

void demo_set_param(int id, float value)
{
    if (!demo_kit_param_set(params, P_COUNT, id, value)) return; /* also rejects bad ids */
    if (g.scene < 0) return; /* kept; demo_init reads it */
    if (id == P_WAVELENGTH) g.relaunch = 1;
    if (id == P_GAP || id == P_WIDTH) g.geometry = 1;
    if (id == P_BARRIER) g.potential = 1;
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
    case A_LAUNCH:
        relaunch();
        break;
    case A_CLEAR_SCREEN:
        clear_screen();
        break;
    case A_CLEAR_WALLS:
        memset(wall, 0, sizeof wall);
        push_all();
        break;
    default:
        return;
    }
    g.dirty = 1;
}

/* ---- The frame -------------------------------------------------------------------------- */

/* The screen histogram and the Fraunhofer curve for the slits built,
 * projected onto the flat screen L cells behind the slits' exit face (per
 * unit height a far-field intensity F(theta) per radian becomes F cos^2 / L)
 * and scaled to the same number of dots. Returns the top of the y axis. */
static float screen_charts(void)
{
    int counts[BINS];
    memset(counts, 0, sizeof counts);
    for (int k = 0; k < g.dot_count; k++) {
        const int b = (int)((dot_y[k] - EDGE) / BIN_CELLS);
        if (b >= 0 && b < BINS) counts[b]++;
    }
    float top = 5.0f;
    for (int b = 0; b < BINS; b++) {
        hist_xy[2 * b] = (float)(EDGE + (b + 0.5) * BIN_CELLS - SCENE_AXIS_Y);
        hist_xy[2 * b + 1] = (float)counts[b];
        if (counts[b] > top) top = (float)counts[b];
    }
    double centre[2], w;
    const int ns = slit_layout(centre, &w);
    const double d = centre[1] - centre[0];
    const double L = SCENE_SCREEN_COL + 0.5 - (SCENE_BARRIER_X + SCENE_BARRIER_T);
    double area = 0.0;
    for (int k = 0; k < THEORY_PTS; k++) {
        const double y = EDGE + k - SCENE_AXIS_Y;
        const double th = atan2(y, L), s = sin(th), c = cos(th);
        const double a = PI * w * s / g.lambda;
        const double sinc = fabs(a) > 1e-9 ? sin(a) / a : 1.0;
        double f = sinc * sinc * c * c;
        if (ns == 2) {
            const double b = cos(PI * d * s / g.lambda);
            f *= b * b;
        }
        theory_xy[2 * k] = (float)y;
        theory_xy[2 * k + 1] = (float)f;
        area += (k == 0 || k == THEORY_PTS - 1) ? 0.5 * f : f;
    }
    const double scale = area > 0.0 ? (double)g.dot_count * BIN_CELLS / area : 0.0;
    for (int k = 0; k < THEORY_PTS; k++) {
        theory_xy[2 * k + 1] = (float)(theory_xy[2 * k + 1] * scale);
        if (theory_xy[2 * k + 1] > top) top = theory_xy[2 * k + 1];
    }
    return top * 1.15f;
}

static void put_point(float *o, float x, float y, float r, float value, int style)
{
    o[0] = x;
    o[1] = y;
    o[2] = r;
    o[3] = 0.0f;
    o[4] = value;
    o[5] = (float)style;
}

static void put_line(float *o, float x0, float y0, float x1, float y1, float width, float value, int style)
{
    o[0] = x0;
    o[1] = y0;
    o[2] = x1;
    o[3] = y1;
    o[4] = width;
    o[5] = value;
    o[6] = (float)style;
}

const DemoFrame *demo_frame(void)
{
    DemoFrame *f = &g.frame;
    const int edges = params[P_EDGES].value > 0.5f;
    const int w0 = edges ? 0 : EDGE, w1 = N - w0, ww = w1 - w0;
    const float px0 = (float)w1 + PANEL_GAP, px1 = px0 + PANEL_W;
    f->metric_count = M_COUNT;
    f->chart_count = 0;
    f->view[0] = (float)w0;
    f->view[1] = (float)w0;
    f->view[2] = px1 + 4.0f;
    f->view[3] = (float)w1;
    if (g.scene < 0) {
        f->changed = 0;
        f->layer_count = 0;
        return f;
    }

    f->sim_time = (float)g.stepper.sim_time;
    f->metrics[M_DETECTIONS] = (float)g.dots_total;
    f->metrics[M_IN_BOX] = (float)(100.0 * g.norm);
    f->metrics[M_THROUGH] = (float)(100.0 * g.through);
    f->metrics[M_EXACT_T] = (float)(100.0 * g.exact_t);
    f->metrics[M_WAVELENGTH] = (float)g.lambda;
    f->metrics[M_ENERGY] = (float)(0.5 * g.k * g.k);
    f->metrics[M_WIDTH] = (float)g.width;
    f->metrics[M_EXACT_WIDTH] = (float)exact_width();
    f->metrics[M_TIME] = (float)g.t_launch;
    f->metrics[M_PHYSICS] = g.stepper.last_ms;
    f->metrics[M_STEPS] = (float)g.stepper.last_steps;
    f->changed = g.dirty;
    g.dirty = 0;

    /* 1. The wave. |psi|^2 by default (heat palette), as p / (p + KNEE p_ref):
     * linear for faint waves, saturating smoothly for bright ones, so the
     * faint bands and the bright reflected wave both keep their shape. With
     * the Phase view, Re psi / (|psi| + KNEE_AMP sqrt(p_ref)) on the diverging
     * palette: the colour is the sign of Re psi (crests and troughs, so the
     * phase), the brightness grows with |psi|. p_ref is the exposure. */
    const int phase = params[P_PHASE].value > 0.5f;
    const double *re = qm_re(), *im = qm_im();
    const double knee = KNEE * g.peak, knee_amp = KNEE_AMP * sqrt(g.peak);
    for (int j = 0; j < ww; j++) {
        const int row = (j + w0) * N + w0;
        float *o = disp + j * ww;
        for (int i = 0; i < ww; i++) {
            const double a = re[row + i], b = im[row + i], p = a * a + b * b;
            o[i] = phase ? (float)(a / (sqrt(p) + knee_amp)) : (float)(p / (p + knee));
        }
    }
    int nl = 0;
    if (phase)
        demo_kit_field(&f->layers[nl++], ww, ww, disp, (float)w0, (float)w0, (float)w1, (float)w1, -1.0f, 1.0f,
                       DEMO_PAL_DIVERGE, DEMO_FLAG_SMOOTH);
    else
        demo_kit_field(&f->layers[nl++], ww, ww, disp, (float)w0, (float)w0, (float)w1, (float)w1, 0.0f, 1.0f,
                       DEMO_PAL_HEAT, DEMO_FLAG_SMOOTH);

    /* 2. Walls, added on top as grey, brighter for higher walls. */
    for (int j = 0; j < ww; j++) memcpy(wall_disp + j * ww, wall + (j + w0) * N + w0, (size_t)ww * sizeof(float));
    const float bright = 0.12f + 0.05f * params[P_BARRIER].value;
    demo_kit_field(&f->layers[nl++], ww, ww, wall_disp, (float)w0, (float)w0, (float)w1, (float)w1, 0.0f,
                   1.0f / (bright > 0.6f ? 0.6f : bright), DEMO_PAL_MONO, DEMO_FLAG_SMOOTH | DEMO_FLAG_ADDITIVE);

    /* 3. Inside view: the absorbing band, as a blue glow that rises to the edge. */
    if (edges) {
        for (int j = 0; j < N; j++) {
            const double y = j + 0.5;
            const double sy = y < EDGE ? (EDGE - y) / EDGE : y > N - EDGE ? (y - (N - EDGE)) / EDGE : 0.0;
            for (int i = 0; i < N; i++) {
                const double x = i + 0.5;
                const double sx = x < EDGE ? (EDGE - x) / EDGE : x > N - EDGE ? (x - (N - EDGE)) / EDGE : 0.0;
                edge_disp[j * N + i] = (float)(sx * sx + sy * sy);
            }
        }
        demo_kit_field(&f->layers[nl++], N, N, edge_disp, 0.0f, 0.0f, (float)N, (float)N, 0.0f, 3.0f,
                       DEMO_PAL_SPEED, DEMO_FLAG_SMOOTH | DEMO_FLAG_ADDITIVE);
    }

    /* 4. The screen panel's backdrop. */
    demo_kit_field(&f->layers[nl++], 1, 1, backdrop, px0, (float)w0, px1, (float)w1, 0.0f, 14.0f, DEMO_PAL_MONO, 0);

    /* 5. Dots: every detection on the panel; the newest larger, and also on the screen line. */
    {
        int n = 0;
        const float xs = SCENE_SCREEN_COL + 0.5f;
        for (int k = 0; k < g.dot_count; k++) {
            /* oldest first, so the newest are drawn on top */
            const int idx = (g.dot_head - g.dot_count + k + MAX_DOTS) % MAX_DOTS;
            const int recent = k >= g.dot_count - RECENT;
            if (dot_y[idx] < w0 || dot_y[idx] > w1) continue;
            put_point(dot_layer + n++ * DEMO_POINT_FLOATS, px0 + dot_z[idx] * (px1 - px0), dot_y[idx],
                      recent ? 1.4f : 0.7f, recent ? 1.0f : 0.75f, DEMO_STYLE_NORMAL);
            if (recent)
                put_point(dot_layer + n++ * DEMO_POINT_FLOATS, xs, dot_y[idx], 1.4f, 1.0f, DEMO_STYLE_NORMAL);
        }
        if (n > 0) demo_kit_layer(&f->layers[nl++], DEMO_POINTS, n, dot_layer, DEMO_PAL_SPEED, DEMO_FLAG_ADDITIVE);
    }

    /* 6. The screen line, and the aim of a launch in progress. */
    {
        int n = 0;
        const float xs = SCENE_SCREEN_COL + 0.5f;
        put_line(line_layer + n++ * DEMO_LINE_FLOATS, xs, (float)(w0 > EDGE ? w0 : EDGE), xs,
                 (float)(w1 < N - EDGE ? w1 : N - EDGE), 0.6f, 0.55f, DEMO_STYLE_NORMAL);
        if (g.aiming)
            put_line(line_layer + n++ * DEMO_LINE_FLOATS, g.aim_x, g.aim_y, g.ptr.x, g.ptr.y, 0.8f, 1.0f,
                     DEMO_STYLE_DASHED);
        demo_kit_layer(&f->layers[nl++], DEMO_LINES, n, line_layer, DEMO_PAL_MONO, 0);
    }

    /* 7. Ghosts: the packet about to be launched, or the wall brush. */
    {
        int n = 0;
        if (g.aiming)
            put_point(ghost_layer + n++ * DEMO_POINT_FLOATS, g.aim_x, g.aim_y, (float)(2.0 * g.along), 1.0f,
                      DEMO_STYLE_GHOST);
        if (g.cursor)
            put_point(ghost_layer + n++ * DEMO_POINT_FLOATS, g.cursor_x, g.cursor_y, (float)BRUSH, 1.0f,
                      DEMO_STYLE_GHOST);
        if (n > 0) demo_kit_layer(&f->layers[nl++], DEMO_POINTS, n, ghost_layer, DEMO_PAL_MONO, 0);
    }
    f->layer_count = nl;

    /* Charts: the screen against the far field (slits), the width against
     * the exact spreading (free packet), the transmission against the exact
     * formula (tunnelling). */
    if (has_slits()) {
        const float ytop = screen_charts();
        const float half = 0.5f * SCREEN_ROWS;
        DemoChart *c = demo_kit_chart(f, CHART_SCREEN, -half, 0.0f, half, ytop);
        demo_kit_chart_series(c, hist_xy, BINS);
        demo_kit_chart_series(c, theory_xy, THEORY_PTS);
    } else if (g.scene == SCENE_FREE) {
        DemoChart *c = demo_kit_chart(f, CHART_WIDTH, 0.0f, 0.0f, 0.0f, 0.0f);
        demo_kit_chart_series(c, tr_width.xy, tr_width.count);
        demo_kit_chart_series(c, tr_width_ref.xy, tr_width_ref.count);
    } else {
        float tmax = 1.0f;
        if (tr_tunnel.count > 0) tmax = tr_tunnel.xy[2 * (tr_tunnel.count - 1)];
        level_xy[0] = 0.0f;
        level_xy[1] = (float)(100.0 * g.exact_t);
        level_xy[2] = tmax > 1.0f ? tmax : 1.0f;
        level_xy[3] = level_xy[1];
        float ytop = level_xy[1];
        for (int k = 0; k < tr_tunnel.count; k++)
            if (tr_tunnel.xy[2 * k + 1] > ytop) ytop = tr_tunnel.xy[2 * k + 1];
        ytop = ytop * 1.15f > 10.0f ? ytop * 1.15f : 10.0f;
        DemoChart *c = demo_kit_chart(f, CHART_TUNNEL, 0.0f, 0.0f, 0.0f, ytop);
        demo_kit_chart_series(c, tr_tunnel.xy, tr_tunnel.count);
        demo_kit_chart_series(c, level_xy, 2);
    }
    return f;
}

/* ---- For the test (scene.h) ------------------------------------------------------------------ */

const double *quantum_screen_flux(void)
{
    return screen_flux;
}

void quantum_slit_layout(int *count, double centre[2], double *width)
{
    *count = slit_layout(centre, width);
}
