/* test.c: physics checks for the optics demo (SPEC 10.4, 12.2).
 *
 * Testing Snell's law with code built on Snell's law proves little, so every
 * angle here is measured from the traced segments alone: the direction of a
 * segment is (x1 - x0, y1 - y0), and the surface normal comes from the shape
 * this file built, never from the tracer's internals. Where a result follows
 * from the law without being written into the tracer (the minimum deviation
 * of a prism, the focus of a lens, the energy balance), it is found by
 * searching with the tracer as a black box.
 *
 * The glass in these checks has no dispersion: n = 1.5168 (BK7 at 587.6 nm)
 * at every wavelength.
 *
 * Results go to results/optics-<build>.json through shared/results.h. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "demo.h"
#include "optics.h"
#include "results.h"

#define DEG (OPT_PI / 180.0)
#define N_GLASS 1.5168
#define TEST_CAP 4096

static OptScene   scene;
static OptSegment seg[TEST_CAP];
static int        seg_count;

/* ---- Helpers ------------------------------------------------------------------------ */

static void scene_begin(void)
{
    memset(&scene, 0, sizeof scene);
    scene.box_x0 = -200.0;
    scene.box_y0 = -200.0;
    scene.box_x1 = 200.0;
    scene.box_y1 = 200.0;
}

static OptBody *scene_add(void) { return &scene.body[scene.body_count++]; }

static void no_dispersion(OptBody *b, double n)
{
    b->cauchy_a = n;
    b->cauchy_b = 0.0;
}

/* Trace one ray. min_strength 0 keeps every branch that carries any power,
 * and a small depth keeps the tree to the surfaces a check looks at. */
static int trace(double x, double y, double dx, double dy, double is, double ip, int depth,
                 double min_strength)
{
    OptRay r = {x, y, dx, dy, is, ip, 587.56};
    OptConfig cfg = {min_strength, depth, TEST_CAP};
    seg_count = opt_trace(&scene, &r, 1, &cfg, seg, NULL);
    return seg_count;
}

/* Unit direction of a traced segment, from its end points only. */
static void seg_dir(int i, double *dx, double *dy)
{
    double x = seg[i].x1 - seg[i].x0, y = seg[i].y1 - seg[i].y0;
    double l = sqrt(x * x + y * y);
    *dx = x / l;
    *dy = y / l;
}

/* Angle between two directions, 0 .. pi. atan2 of the cross and dot products
 * keeps full precision near 0 and pi, where acos loses half the digits. */
static double angle_between(double ax, double ay, double bx, double by)
{
    return atan2(fabs(ax * by - ay * bx), ax * bx + ay * by);
}

static int find_root(void)
{
    for (int i = 0; i < seg_count; i++)
        if (seg[i].parent < 0) return i;
    return -1;
}

/* The child of `parent` that crossed the surface (crosses = 1: refracted) or
 * turned back (crosses = 0: reflected), judged from geometry alone: a ray
 * that crossed still moves the same way along the surface normal (nx, ny).
 * Returns -1 if there is none. */
static int child(int parent, double nx, double ny, int crosses)
{
    if (parent < 0) return -1;
    double pdx, pdy;
    seg_dir(parent, &pdx, &pdy);
    int p_side = pdx * nx + pdy * ny > 0.0;
    for (int i = 0; i < seg_count; i++) {
        if (seg[i].parent != parent) continue;
        double cdx, cdy;
        seg_dir(i, &cdx, &cdy);
        int c_side = cdx * nx + cdy * ny > 0.0;
        if ((c_side == p_side) == (crosses != 0)) return i;
    }
    return -1;
}

/* The child of `parent` moving towards +x. For rays near the axis of a lens
 * on the x axis, that is the refracted one: reflections go back. */
static int child_forward(int parent)
{
    if (parent < 0) return -1;
    for (int i = 0; i < seg_count; i++) {
        if (seg[i].parent != parent) continue;
        if (seg[i].x1 > seg[i].x0) return i;
    }
    return -1;
}

/* Distance from a point to the line through a and b. */
static double dist_to_line(double px, double py, double ax, double ay, double bx, double by)
{
    double ex = bx - ax, ey = by - ay;
    return fabs((px - ax) * ey - (py - ay) * ex) / sqrt(ex * ex + ey * ey);
}

/* Unit normal of the face a -> b, pointing away from the point (cx, cy). */
static void face_normal(double ax, double ay, double bx, double by, double cx, double cy, double *nx,
                        double *ny)
{
    double ex = bx - ax, ey = by - ay, l = sqrt(ex * ex + ey * ey);
    *nx = ey / l;
    *ny = -ex / l;
    double mx = 0.5 * (ax + bx) - cx, my = 0.5 * (ay + by) - cy;
    if (*nx * mx + *ny * my < 0.0) {
        *nx = -*nx;
        *ny = -*ny;
    }
}

/* A glass block 40 x 20 cm whose top face is y = 0, x = -20 .. 20. */
static void block_scene(void)
{
    scene_begin();
    OptBody *b = scene_add();
    const double block[8] = {-20.0, -20.0, 20.0, -20.0, 20.0, 0.0, -20.0, 0.0};
    opt_body_polygon(b, block, 4);
    no_dispersion(b, N_GLASS);
    opt_body_place(b, 0.0, 0.0, 0.0);
}

/* Trace one ray at the origin of the block's top face, from the air
 * (from_glass = 0) or from inside (1), at incidence th. */
static void block_shot(double th, int from_glass, double is, double ip)
{
    if (!from_glass) trace(-5.0 * sin(th), 5.0 * cos(th), sin(th), -cos(th), is, ip, 1, 0.0);
    else trace(-5.0 * sin(th), -5.0 * cos(th), sin(th), cos(th), is, ip, 1, 0.0);
}

/* ---- Check 1: refraction angle against Snell's law --------------------------------------- */

/* Largest |measured refraction angle - Snell's prediction from the measured
 * incidence|, in degrees, over 0..89 degrees from air into glass and
 * 0..40 degrees from glass into air (below the critical angle). */
static double check_snell(void)
{
    const double nx = 0.0, ny = 1.0; /* top face normal, towards the air */
    double worst = 0.0;
    block_scene();
    for (int from_glass = 0; from_glass <= 1; from_glass++) {
        int last = from_glass ? 40 : 89;
        double n1 = from_glass ? N_GLASS : 1.0, n2 = from_glass ? 1.0 : N_GLASS;
        for (int d = 0; d <= last; d++) {
            block_shot(d * DEG, from_glass, 0.5, 0.5);
            int in = find_root();
            int out = child(in, nx, ny, 1);
            if (in < 0 || out < 0) return INFINITY;
            double idx, idy, odx, ody;
            seg_dir(in, &idx, &idy);
            seg_dir(out, &odx, &ody);
            /* m: the normal pointing the way the light crosses. */
            double s = idx * nx + idy * ny > 0.0 ? 1.0 : -1.0;
            double mx = s * nx, my = s * ny;
            double th_i = angle_between(idx, idy, mx, my);
            double th_t = angle_between(odx, ody, mx, my);
            double ref = asin(sin(th_i) * n1 / n2);
            double err = fabs(th_t - ref) / DEG;
            if (err > worst) worst = err;
        }
    }
    return worst;
}

/* ---- Check 2: critical angle, by bisection on the traced result ---------------------------- */

/* Half disc of radius 5 with its flat face on y = 0 and the arc below. A ray
 * aimed at the centre of the flat face enters the arc square on and meets the
 * flat face from inside at the source angle th. Returns 1 if a refracted ray
 * leaves through the flat face, 0 if not, -1 if the path is not the expected
 * one. *incidence is the measured angle at the flat face. */
static int half_disc_shot(double th, double *incidence)
{
    trace(-8.0 * sin(th), -8.0 * cos(th), sin(th), cos(th), 0.5, 0.5, 2, 0.0);
    int root = find_root();
    if (root < 0) return -1;
    /* Entry normal of the arc at the root's end point, from the centre. */
    double ex = seg[root].x1, ey = seg[root].y1, el = sqrt(ex * ex + ey * ey);
    int inside = child(root, ex / el, ey / el, 1);
    if (inside < 0) return -1;
    if (fabs(seg[inside].y1) > 1e-9 || fabs(seg[inside].x1) > 5.0) return -1;
    double dx, dy;
    seg_dir(inside, &dx, &dy);
    *incidence = angle_between(dx, dy, 0.0, 1.0);
    return child(inside, 0.0, 1.0, 1) >= 0;
}

static double check_critical(double *reference)
{
    scene_begin();
    OptBody *b = scene_add();
    opt_body_semicircle(b, 5.0);
    no_dispersion(b, N_GLASS);
    opt_body_place(b, 0.0, 0.0, 0.0);
    *reference = asin(1.0 / N_GLASS) / DEG;

    double lo = 30.0 * DEG, hi = 60.0 * DEG, inc = 0.0;
    if (half_disc_shot(lo, &inc) != 1 || half_disc_shot(hi, &inc) != 0) return NAN;
    for (int i = 0; i < 200 && hi - lo > 1e-15; i++) {
        double mid = 0.5 * (lo + hi);
        int r = half_disc_shot(mid, &inc);
        if (r < 0) return NAN;
        if (r) lo = mid;
        else hi = mid;
    }
    /* The largest angle that still lets light out is the critical angle. */
    if (half_disc_shot(lo, &inc) != 1) return NAN;
    return inc / DEG;
}

/* ---- Check 3: minimum deviation of a 60 degree prism (headline) ------------------------------ */

#define PRISM_SIDE 10.0

/* Deviation (radians) of a ray that meets the prism's left face at its
 * midpoint at incidence th, measured between the segment entering the prism
 * and the segment leaving it. NAN if the light does not go left face ->
 * right face -> air. */
static double prism_deviation(double th)
{
    const double rho = PRISM_SIDE / sqrt(3.0);
    const double tx = 0.0, ty = rho;                         /* apex        */
    const double lx = -0.5 * PRISM_SIDE, ly = -0.5 * rho;    /* base, left  */
    const double rx = 0.5 * PRISM_SIDE, ry = -0.5 * rho;     /* base, right */
    double n1x, n1y, n2x, n2y;
    face_normal(tx, ty, lx, ly, 0.0, 0.0, &n1x, &n1y);
    face_normal(tx, ty, rx, ry, 0.0, 0.0, &n2x, &n2y);
    double mx = 0.5 * (tx + lx), my = 0.5 * (ty + ly);
    /* Turn the inward normal by +th: the ray then bends towards the base. */
    double c = cos(th), s = sin(th);
    double dx = c * -n1x - s * -n1y, dy = s * -n1x + c * -n1y;
    trace(mx - 10.0 * dx, my - 10.0 * dy, dx, dy, 0.5, 0.5, 2, 0.0);

    int enter = find_root();
    int inside = child(enter, n1x, n1y, 1);
    if (inside < 0) return NAN;
    if (dist_to_line(seg[inside].x1, seg[inside].y1, tx, ty, rx, ry) > 1e-9) return NAN;
    int leave = child(inside, n2x, n2y, 1);
    if (leave < 0) return NAN;
    double ax, ay, bx, by;
    seg_dir(enter, &ax, &ay);
    seg_dir(leave, &bx, &by);
    return angle_between(ax, ay, bx, by);
}

static double check_prism(double *reference)
{
    scene_begin();
    OptBody *b = scene_add();
    const double rho = PRISM_SIDE / sqrt(3.0);
    const double tri[6] = {0.0, rho, -0.5 * PRISM_SIDE, -0.5 * rho, 0.5 * PRISM_SIDE, -0.5 * rho};
    opt_body_polygon(b, tri, 3);
    no_dispersion(b, N_GLASS);
    opt_body_place(b, 0.0, 0.0, 0.0);
    *reference = (2.0 * asin(N_GLASS * sin(30.0 * DEG)) - 60.0 * DEG) / DEG;

    /* Scan, then refine round the best point with a golden-section search.
     * Deviation is smooth with one minimum, so this needs no derivative and
     * never uses the formula above. */
    const double step = 0.25 * DEG;
    double best = INFINITY, best_th = NAN;
    for (double th = 30.0 * DEG; th <= 85.0 * DEG; th += step) {
        double dv = prism_deviation(th);
        if (dv < best) {
            best = dv;
            best_th = th;
        }
    }
    if (!isfinite(best)) return NAN;
    const double gr = 0.5 * (sqrt(5.0) - 1.0);
    double a = best_th - step, z = best_th + step;
    double c = z - gr * (z - a), d = a + gr * (z - a);
    double fc = prism_deviation(c), fd = prism_deviation(d);
    for (int i = 0; i < 200 && z - a > 1e-12; i++) {
        if (!(fc >= fd)) { /* fc < fd, or fd is NAN */
            z = d;
            d = c;
            fd = fc;
            c = z - gr * (z - a);
            fc = prism_deviation(c);
        } else {
            a = c;
            c = d;
            fc = fd;
            d = a + gr * (z - a);
            fd = prism_deviation(d);
        }
        if (fc < best) best = fc;
        if (fd < best) best = fd;
    }
    return best / DEG;
}

/* ---- Check 4: focus of a lens against the lensmaker's equation ------------------------------- */

/* Back focal length (cm from the rear vertex) found from where rays near the
 * axis cross it. Two heights h and 2h remove the h^2 term of spherical
 * aberration: x(h) = x0 + a h^2, so x0 = (4 x(h) - x(2h)) / 3. */
static double lens_bfl(double ra, double rb, double d)
{
    scene_begin();
    OptBody *b = scene_add();
    if (!opt_body_lens(b, ra, rb, d)) return NAN;
    no_dispersion(b, N_GLASS);
    opt_body_place(b, 0.0, 0.0, 0.0);
    double x[2];
    for (int k = 0; k < 2; k++) {
        double h = 0.01 * (k + 1);
        trace(-40.0, h, 1.0, 0.0, 0.5, 0.5, 2, 0.0);
        int out = child_forward(child_forward(find_root()));
        if (out < 0) return NAN;
        double dx, dy;
        seg_dir(out, &dx, &dy);
        if (!(dy < 0.0)) return NAN; /* must bend towards the axis */
        x[k] = seg[out].x0 - seg[out].y0 * dx / dy;
    }
    double x0 = (4.0 * x[0] - x[1]) / 3.0;
    return x0 - 0.5 * d; /* the rear vertex is at x = d / 2 */
}

/* The thick-lens form of the lensmaker's equation (exact for rays near the
 * axis, whatever the thickness):
 *   1/f = (n - 1) [1/R1 - 1/R2 + (n - 1) d / (n R1 R2)]
 *   BFL = f [1 - (n - 1) d / (n R1)]
 * with R1 = +ra (centre behind the front face) and R2 = -rb; flat = 1/R = 0. */
static double lensmaker_bfl(double ra, double rb, double d)
{
    double n = N_GLASS;
    double c1 = ra > 0.0 ? 1.0 / ra : 0.0, c2 = rb > 0.0 ? -1.0 / rb : 0.0;
    double power = (n - 1.0) * (c1 - c2 + (n - 1.0) * d * c1 * c2 / n);
    double f = 1.0 / power;
    return f * (1.0 - (n - 1.0) * d * c1 / n);
}

/* ---- Check 5: reflected plus refracted power ----------------------------------------------------- */

/* Largest |R + T - 1| at one surface, in percent, over several angles, both
 * polarisations and both directions. R and T are the powers on the two
 * traced segments leaving the surface, over the power arriving. */
static double check_energy(double *worst_sum)
{
    static const double air_deg[] = {0, 10, 20, 30, 45, 56.6, 60, 75, 85, 89};
    static const double glass_deg[] = {0, 10, 20, 30, 33.4, 40, 41};
    const double nx = 0.0, ny = 1.0;
    double worst = 0.0;
    *worst_sum = 1.0;
    block_scene();
    for (int from_glass = 0; from_glass <= 1; from_glass++) {
        const double *list = from_glass ? glass_deg : air_deg;
        int count = from_glass ? (int)(sizeof glass_deg / sizeof glass_deg[0])
                               : (int)(sizeof air_deg / sizeof air_deg[0]);
        for (int k = 0; k < count; k++) {
            for (int pol = 0; pol < 2; pol++) {
                block_shot(list[k] * DEG, from_glass, pol == 0 ? 1.0 : 0.0, pol == 0 ? 0.0 : 1.0);
                int in = find_root();
                int refl = child(in, nx, ny, 0), refr = child(in, nx, ny, 1);
                if (in < 0 || refl < 0 || refr < 0) {
                    /* At Brewster's angle (56.6 and 33.4 degrees) p light
                     * has no reflection, so that branch is rightly absent. */
                    if (in >= 0 && refr >= 0 && refl < 0 && pol == 1) {
                        double t = (seg[refr].is + seg[refr].ip) / (seg[in].is + seg[in].ip);
                        double e = fabs(t - 1.0) * 100.0;
                        if (e > worst) {
                            worst = e;
                            *worst_sum = t;
                        }
                        continue;
                    }
                    *worst_sum = NAN;
                    return INFINITY;
                }
                double p_in = seg[in].is + seg[in].ip;
                double sum = (seg[refl].is + seg[refl].ip + seg[refr].is + seg[refr].ip) / p_in;
                double e = fabs(sum - 1.0) * 100.0;
                if (e > worst) {
                    worst = e;
                    *worst_sum = sum;
                }
            }
        }
    }
    return worst;
}

/* ---- Check 6: the stopping rules ------------------------------------------------------------------- */

/* A ray inside a glass disc meets the surface at the same angle every time
 * (sin i = 4/5, past the critical angle), so it reflects totally for ever:
 * only the 32-surface rule can stop it. Returns the surfaces met on the
 * longest path. */
static double check_depth_rule(void)
{
    scene_begin();
    OptBody *b = scene_add();
    opt_body_circle(b, 5.0);
    no_dispersion(b, N_GLASS);
    opt_body_place(b, 0.0, 0.0, 0.0);
    trace(0.0, -4.0, 1.0, 0.0, 0.5, 0.5, OPT_MAX_DEPTH, 0.005);
    int deepest = -1;
    for (int i = 0; i < seg_count; i++)
        if (seg[i].depth > deepest) deepest = seg[i].depth;
    return deepest;
}

/* Through a glass block at 30 degrees with the demo's 0.5% rule, the faint
 * internal reflections must be cut. Returns the weakest drawn segment's power
 * in percent of the source; *cut is 1 if some branch was dropped by power
 * (a segment that ends on glass, before the depth limit, with no children). */
static double check_strength_rule(int *cut)
{
    scene_begin();
    OptBody *b = scene_add();
    const double slab[8] = {-6.0, -1.0, 6.0, -1.0, 6.0, 1.0, -6.0, 1.0};
    opt_body_polygon(b, slab, 4);
    no_dispersion(b, N_GLASS);
    opt_body_place(b, 0.0, 0.0, 0.0);
    const double th = 30.0 * DEG;
    trace(-3.0 - 5.0 * sin(th), 1.0 + 5.0 * cos(th), sin(th), -cos(th), 0.5, 0.5, OPT_MAX_DEPTH, 0.005);
    double weakest = INFINITY;
    *cut = 0;
    for (int i = 0; i < seg_count; i++) {
        double p = seg[i].is + seg[i].ip;
        if (p < weakest) weakest = p;
        if (seg[i].end_body >= 0 && seg[i].depth < OPT_MAX_DEPTH) {
            int kids = 0;
            for (int j = 0; j < seg_count; j++)
                if (seg[j].parent == i) kids++;
            if (kids < 2) *cut = 1; /* no TIR here, so a missing child was cut */
        }
    }
    return weakest * 100.0;
}

/* ---- Check 7: the live charts -----------------------------------------------------------------
 * Through the interface, as the page shows them. Prism scene: the deviation
 * chart's two series must be filled and finite, and every traced point must
 * match the deviation of a 60 degree prism worked out here, independently:
 * delta = i + asin(n sin(60 - asin(sin i / n))) - 60, with n the demo's
 * index at the d line (the parameter, 1.5168 as a float), to the 0.01 degree
 * of the minimum-deviation check. The stem marking the current beam is three
 * points at one x (up, down, up); points that share their x with a
 * neighbour are not part of the curve and are skipped. Total internal
 * reflection scene: the flat-face chart filled and finite, and every traced
 * point against the Fresnel equations for unpolarised light worked out here,
 * to 0.001 percentage points. Returns the number of bad points; *points
 * counts those compared. */
static int on_stem(const DemoSeries *sr, int j)
{
    const float x = sr->data[2 * j];
    return (j > 0 && sr->data[2 * (j - 1)] == x) || (j + 1 < sr->count && sr->data[2 * (j + 1)] == x);
}

static double check_live_charts(long *points, double *worst_dev, double *worst_refl)
{
    const double n = (double)1.5168f;
    long bad = 0;
    *points = 0;
    *worst_dev = 0.0;
    *worst_refl = 0.0;
    for (int pass = 0; pass < 2; pass++) {
        const int demo_scene = pass == 0 ? 0 : 3; /* Prism, Total internal reflection */
        if (!demo_init(1, demo_scene)) return 1e9;
        demo_advance(1.0f / 60.0f, 0.0f);
        const DemoFrame *f = demo_frame();
        if (f->chart_count != 1 || f->charts[0].info != pass || f->charts[0].series_count != 2) {
            printf("     live charts: scene %d sends %d charts\n", demo_scene, (int)f->chart_count);
            bad++;
            continue;
        }
        const DemoSeries *meas = &f->charts[0].series[0], *ref = &f->charts[0].series[1];
        if (meas->count < 50 || ref->count < 50) {
            printf("     live charts: scene %d series have %d and %d points\n", demo_scene, (int)meas->count,
                   (int)ref->count);
            bad++;
        }
        for (int k = 0; k < 2; k++) {
            const DemoSeries *sr = &f->charts[0].series[k];
            for (int j = 0; j < 2 * sr->count; j++)
                if (!isfinite(sr->data[j])) bad++;
        }
        for (int j = 0; j < meas->count; j++) {
            if (on_stem(meas, j)) continue;
            const double x = (double)meas->data[2 * j] * DEG, y = meas->data[2 * j + 1];
            (*points)++;
            if (pass == 0) {
                const double e = asin(n * sin(60.0 * DEG - asin(sin(x) / n)));
                const double dev = (x + e - 60.0 * DEG) / DEG;
                const double err = fabs(y - dev);
                if (!(err <= *worst_dev)) *worst_dev = err;
            } else {
                const double ci = cos(x), st = n * sin(x);
                double r = 1.0;
                if (st < 1.0) {
                    const double ct = sqrt(1.0 - st * st);
                    const double rs = (n * ci - ct) / (n * ci + ct), rp = (ci - n * ct) / (ci + n * ct);
                    r = 0.5 * (rs * rs + rp * rp);
                }
                const double err = fabs(y - 100.0 * r);
                if (!(err <= *worst_refl)) *worst_refl = err;
            }
        }
    }
    return (double)bad;
}

/* ---- Main ------------------------------------------------------------------------------------------- */

int main(void)
{
    results_begin("optics");

    double snell = check_snell();
    results_check("Refraction angle vs Snell's law, 0-89 deg from air, 0-40 from glass (max error)", snell, 0.0,
                  snell, 0.001, "deg", snell <= 0.001, 0);

    double crit_ref = 0.0;
    double crit = check_critical(&crit_ref);
    double crit_err = fabs(crit - crit_ref);
    results_check("Critical angle, n = 1.5168, by bisection on the trace", crit, crit_ref, crit_err,
                  0.01, "deg", crit_err <= 0.01, 0);

    double dev_ref = 0.0;
    double dev = check_prism(&dev_ref);
    double dev_err = fabs(dev - dev_ref);
    results_check("Minimum deviation, 60 deg prism, n = 1.5168", dev, dev_ref, dev_err, 0.01, "deg",
                  dev_err <= 0.01, 1);

    double bfl_a = lens_bfl(15.0, 15.0, 0.8), bfl_a_ref = lensmaker_bfl(15.0, 15.0, 0.8);
    double bfl_a_err = fabs(bfl_a - bfl_a_ref) / bfl_a_ref;
    results_check("Lens focus, biconvex R 15 d 0.8, thick-lens lensmaker (rel. error)", bfl_a,
                  bfl_a_ref, bfl_a_err, 0.01, "cm", bfl_a_err <= 0.01, 0);

    double bfl_b = lens_bfl(12.0, 0.0, 1.0), bfl_b_ref = lensmaker_bfl(12.0, 0.0, 1.0);
    double bfl_b_err = fabs(bfl_b - bfl_b_ref) / bfl_b_ref;
    results_check("Lens focus, plano-convex R 12 d 1, thick-lens lensmaker (rel. error)", bfl_b,
                  bfl_b_ref, bfl_b_err, 0.01, "cm", bfl_b_err <= 0.01, 0);

    double sum = 0.0;
    double energy = check_energy(&sum);
    results_check("Reflected + refracted power at one surface, s and p (max error)", sum * 100.0,
                  100.0, energy, 0.0001, "%", energy <= 0.0001, 0);

    double depth = check_depth_rule();
    results_check("Stopping rule: surfaces met by a trapped ray", depth, OPT_MAX_DEPTH,
                  fabs(depth - OPT_MAX_DEPTH), 0.0, "", depth == OPT_MAX_DEPTH, 0);

    int cut = 0;
    double weakest = check_strength_rule(&cut);
    double short_by = weakest < 0.5 ? 0.5 - weakest : 0.0;
    results_check("Stopping rule: weakest drawn ray (0.5% cut-off)", weakest, 0.5, short_by, 0.0, "%",
                  weakest >= 0.5 && cut, 0);

    long chart_points = 0;
    double worst_dev = 0.0, worst_refl = 0.0;
    double chart_bad = check_live_charts(&chart_points, &worst_dev, &worst_refl);
    results_check("Live charts: prism and flat-face series filled, every point finite", (double)chart_points,
                  0.0, chart_bad, 0.0, "bad points", chart_bad == 0.0 && chart_points > 100, 0);
    results_check("Live prism chart: traced deviation vs 60 deg prism formula (max error)", worst_dev, 0.0,
                  worst_dev, 0.01, "deg", worst_dev <= 0.01 && chart_points > 0, 0);
    results_check("Live flat-face chart: traced reflection vs Fresnel, unpolarised (max error)", worst_refl,
                  0.0, worst_refl, 0.001, "% points", worst_refl <= 0.001 && chart_points > 0, 0);

    return results_end();
}
