/* nbody.c: Barnes-Hut forces, direct forces, leapfrog and diagnostics for
 * the gravity demo. The rules are in nbody.h.
 *
 * The quadtree is rebuilt from scratch for every force evaluation, which is
 * cheap next to the walk (O(N log N) against O(N log N) with a much larger
 * constant), and keeps the tree exact for the positions it is used with.
 * Everything lives in static arrays sized for NB_MAX bodies (MEM-2). */
#include "nbody.h"

#include <math.h>
#include <string.h>

/* ---- Two lanes of doubles ---------------------------------------------------------
 * The force sums run two interactions at a time: SSE2 natively, simd128 in
 * WebAssembly, plain C elsewhere. Every path does the same IEEE operations in
 * the same order (square root and division are correctly rounded in all
 * three, and nothing is fused), so the sums are identical whichever runs. */
#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
typedef v128_t vd;
static inline vd v_set(double a) { return wasm_f64x2_splat(a); }
static inline vd v_load(const double *p) { return wasm_v128_load(p); }
static inline vd v_add(vd a, vd b) { return wasm_f64x2_add(a, b); }
static inline vd v_sub(vd a, vd b) { return wasm_f64x2_sub(a, b); }
static inline vd v_mul(vd a, vd b) { return wasm_f64x2_mul(a, b); }
static inline vd v_div(vd a, vd b) { return wasm_f64x2_div(a, b); }
static inline vd v_sqrt(vd a) { return wasm_f64x2_sqrt(a); }
/* b where a > 0, else 0 */
static inline vd v_where_pos(vd a, vd b) { return wasm_v128_and(b, wasm_f64x2_gt(a, wasm_f64x2_splat(0.0))); }
static inline double v_sum(vd a) { return wasm_f64x2_extract_lane(a, 0) + wasm_f64x2_extract_lane(a, 1); }
#elif defined(__SSE2__)
#include <emmintrin.h>
typedef __m128d vd;
static inline vd v_set(double a) { return _mm_set1_pd(a); }
static inline vd v_load(const double *p) { return _mm_loadu_pd(p); }
static inline vd v_add(vd a, vd b) { return _mm_add_pd(a, b); }
static inline vd v_sub(vd a, vd b) { return _mm_sub_pd(a, b); }
static inline vd v_mul(vd a, vd b) { return _mm_mul_pd(a, b); }
static inline vd v_div(vd a, vd b) { return _mm_div_pd(a, b); }
static inline vd v_sqrt(vd a) { return _mm_sqrt_pd(a); }
static inline vd v_where_pos(vd a, vd b) { return _mm_and_pd(b, _mm_cmpgt_pd(a, _mm_setzero_pd())); }
static inline double v_sum(vd a)
{
    double t[2];
    _mm_storeu_pd(t, a);
    return t[0] + t[1];
}
#else
typedef struct { double l[2]; } vd;
static inline vd v_set(double a) { vd r = { { a, a } }; return r; }
static inline vd v_load(const double *p) { vd r = { { p[0], p[1] } }; return r; }
static inline vd v_add(vd a, vd b) { vd r = { { a.l[0] + b.l[0], a.l[1] + b.l[1] } }; return r; }
static inline vd v_sub(vd a, vd b) { vd r = { { a.l[0] - b.l[0], a.l[1] - b.l[1] } }; return r; }
static inline vd v_mul(vd a, vd b) { vd r = { { a.l[0] * b.l[0], a.l[1] * b.l[1] } }; return r; }
static inline vd v_div(vd a, vd b) { vd r = { { a.l[0] / b.l[0], a.l[1] / b.l[1] } }; return r; }
static inline vd v_sqrt(vd a) { vd r = { { sqrt(a.l[0]), sqrt(a.l[1]) } }; return r; }
static inline vd v_where_pos(vd a, vd b)
{
    vd r = { { a.l[0] > 0.0 ? b.l[0] : 0.0, a.l[1] > 0.0 ? b.l[1] : 0.0 } };
    return r;
}
static inline double v_sum(vd a) { return a.l[0] + a.l[1]; }
#endif

static NbNode  nodes[NB_NODE_CAP];
static int     node_count;
static int     node_reserved; /* slots promised to children not built yet */
static int32_t order[NB_MAX]; /* light body index at each tree position    */
static int     light_count;   /* bodies in the tree                        */
static int32_t heavy_list[NB_MAX_HEAVY];
static int     heavy_count;
static int32_t scratch[NB_MAX];
static double  tx[NB_MAX], ty[NB_MAX], tm[NB_MAX]; /* bodies in tree order  */

/* Build state, set by nb_accel. */
static const double *bpx, *bpy, *bpm;
static double        inv_theta;
static int           exact;

/* ---- Tree ------------------------------------------------------------------ */

/* Builds the cell holding tree positions [lo, hi) in the square of centre
 * (cx, cy) and half side `half`, and its subtree; returns its node index.
 * Recursion depth is at most NB_MAX_DEPTH. A cell is split only while the
 * pool still has room for all its children on top of every slot already
 * promised, so the pool can never overflow: a cell that cannot be split
 * becomes a (larger) leaf, which is still summed exactly. */
static int build(int lo, int hi, double cx, double cy, double half, int depth)
{
    const int k = node_count++;
    NbNode *nd = &nodes[k];
    nd->first = lo;
    nd->count = hi - lo;
    nd->bx = (float)cx;
    nd->by = (float)cy;
    nd->half = (float)half;
    nd->depth = depth;

    int cnt[4] = { 0, 0, 0, 0 };
    int split = hi - lo > NB_LEAF_MAX && depth < NB_MAX_DEPTH;
    int nonempty = 0;
    if (split) {
        for (int t = lo; t < hi; t++) {
            const int i = order[t];
            cnt[(bpx[i] >= cx) + 2 * (bpy[i] >= cy)]++;
        }
        nonempty = (cnt[0] > 0) + (cnt[1] > 0) + (cnt[2] > 0) + (cnt[3] > 0);
        if (node_count + node_reserved + nonempty > NB_NODE_CAP) split = 0;
    }

    double m = 0.0, mx = 0.0, my = 0.0;
    int child[4], nchild = 0;
    if (split) {
        int start[5];
        start[0] = lo;
        for (int q = 0; q < 4; q++) start[q + 1] = start[q] + cnt[q];
        int pos[4] = { start[0], start[1], start[2], start[3] };
        for (int t = lo; t < hi; t++) {
            const int i = order[t];
            scratch[pos[(bpx[i] >= cx) + 2 * (bpy[i] >= cy)]++] = i;
        }
        memcpy(order + lo, scratch + lo, (size_t)(hi - lo) * sizeof order[0]);

        node_reserved += nonempty;
        const double h2 = 0.5 * half;
        for (int q = 0; q < 4; q++) {
            if (cnt[q] == 0) continue;
            node_reserved--;
            const int c = build(start[q], start[q + 1], cx + ((q & 1) ? h2 : -h2), cy + ((q & 2) ? h2 : -h2), h2,
                                depth + 1);
            child[nchild++] = c;
            m += nodes[c].m;
            mx += nodes[c].m * nodes[c].cx;
            my += nodes[c].m * nodes[c].cy;
        }
        nd = &nodes[k];
        nd->leaf = 0;
    } else {
        for (int t = lo; t < hi; t++) {
            const int i = order[t];
            m += bpm[i];
            mx += bpm[i] * bpx[i];
            my += bpm[i] * bpy[i];
        }
        nd->leaf = 1;
    }

    nd->m = m;
    if (m > 0.0) {
        nd->cx = mx / m;
        nd->cy = my / m;
    } else {
        nd->cx = cx;
        nd->cy = cy;
    }

    /* Second moments about the centre of mass: from the bodies in a leaf,
     * from the children (parallel axis theorem) in an internal cell. */
    double ixx = 0.0, ixy = 0.0, iyy = 0.0;
    if (nd->leaf) {
        for (int t = lo; t < hi; t++) {
            const int i = order[t];
            const double sx = bpx[i] - nd->cx, sy = bpy[i] - nd->cy;
            ixx += bpm[i] * sx * sx;
            ixy += bpm[i] * sx * sy;
            iyy += bpm[i] * sy * sy;
        }
    } else {
        for (int c = 0; c < nchild; c++) {
            const NbNode *ch = &nodes[child[c]];
            const double sx = ch->cx - nd->cx, sy = ch->cy - nd->cy;
            ixx += ch->ixx + ch->m * sx * sx;
            ixy += ch->ixy + ch->m * sx * sy;
            iyy += ch->iyy + ch->m * sy * sy;
        }
    }
    nd->ixx = ixx;
    nd->ixy = ixy;
    nd->iyy = iyy;
    if (exact) {
        nd->ropen2 = INFINITY;
    } else {
        const double ddx = nd->cx - cx, ddy = nd->cy - cy;
        const double r = 2.0 * half * inv_theta + sqrt(ddx * ddx + ddy * ddy);
        nd->ropen2 = r * r;
    }
    nd->skip = node_count;
    return k;
}

/* Heavy bodies: flagged, and among the first NB_MAX_HEAVY flagged. */
static void find_heavy(const NbSystem *s)
{
    heavy_count = 0;
    if (!s->heavy) return;
    for (int i = 0; i < s->n && heavy_count < NB_MAX_HEAVY; i++)
        if (s->heavy[i]) heavy_list[heavy_count++] = i;
}

static int is_heavy(int i)
{
    for (int k = 0; k < heavy_count; k++)
        if (heavy_list[k] == i) return 1;
    return 0;
}

static void build_tree(const NbSystem *s)
{
    node_count = 0;
    node_reserved = 0;
    find_heavy(s);
    light_count = 0;
    for (int i = 0, k = 0; i < s->n; i++) {
        if (k < heavy_count && heavy_list[k] == i) {
            k++;
            continue;
        }
        order[light_count++] = i;
    }
    if (light_count <= 0) return;
    bpx = s->x;
    bpy = s->y;
    bpm = s->m;
    exact = !(s->theta > 0.0);
    inv_theta = exact ? 0.0 : 1.0 / (s->theta < NB_THETA_MAX ? s->theta : NB_THETA_MAX);

    const int f = order[0];
    double x0 = s->x[f], x1 = s->x[f], y0 = s->y[f], y1 = s->y[f];
    for (int t = 0; t < light_count; t++) {
        const int i = order[t];
        if (s->x[i] < x0) x0 = s->x[i];
        if (s->x[i] > x1) x1 = s->x[i];
        if (s->y[i] < y0) y0 = s->y[i];
        if (s->y[i] > y1) y1 = s->y[i];
    }
    double half = 0.5 * (x1 - x0 > y1 - y0 ? x1 - x0 : y1 - y0);
    half = half * (1.0 + 1e-9) + 1e-12; /* every body strictly inside, never 0 */
    build(0, light_count, 0.5 * (x0 + x1), 0.5 * (y0 + y1), half, 0);

    for (int t = 0; t < light_count; t++) {
        const int i = order[t];
        tx[t] = s->x[i];
        ty[t] = s->y[i];
        tm[t] = s->m[i];
    }
}

/* ---- Forces -------------------------------------------------------------------
 * Bodies are taken in groups: the largest cells holding at most NB_GROUP_MAX
 * bodies. The tree is walked once per group, against the group's bounding
 * box: a cell is accepted only if its centre of mass is far enough from the
 * nearest point of that box, which makes the rule at least as strict for every
 * body in the group as walking for that body alone. The walk fills two lists,
 * accepted cells and the bodies of opened leaves, and then every body of the
 * group sums both lists in tight loops. The group's own bodies are in the
 * body list as one run, in tree order, so each body skips exactly itself. */

#ifndef NB_GROUP_MAX
#define NB_GROUP_MAX 32
#endif

static double lcx[NB_NODE_CAP], lcy[NB_NODE_CAP], lcm[NB_NODE_CAP]; /* accepted cells */
static double lxx[NB_NODE_CAP], lxy[NB_NODE_CAP], lyy[NB_NODE_CAP];
static double lbx[NB_MAX], lby[NB_MAX], lbm[NB_MAX]; /* bodies of opened leaves */

/* Sums the accepted cells (mass and quadrupole) for a body at (xi, yi).
 * With d the vector to a cell's centre of mass, D = d^2 + eps^2 and I its
 * second moments, the softened potential to second order is
 *   phi = -m D^-1/2 - 3/2 (d.I.d) D^-5/2 + 1/2 tr(I) D^-3/2
 * and the acceleration, minus its gradient with respect to the body, is
 *   a = [m D^-3/2 - 3/2 tr(I) D^-5/2 + 15/2 (d.I.d) D^-7/2] d - 3 D^-5/2 I.d
 * Two cells at a time; an odd last cell is added after the two lanes. */
static void sum_cells(int nc, double xi, double yi, double eps2, double *oax, double *oay, double *ophi)
{
    const vd X = v_set(xi), Y = v_set(yi), E = v_set(eps2), one = v_set(1.0);
    const vd k15 = v_set(1.5), k75 = v_set(7.5), k3 = v_set(3.0), k05 = v_set(0.5);
    vd ax = v_set(0.0), ay = v_set(0.0), ph = v_set(0.0);
    int c = 0;
    for (; c + 2 <= nc; c += 2) {
        const vd dx = v_sub(v_load(lcx + c), X), dy = v_sub(v_load(lcy + c), Y);
        const vd inv = v_div(one, v_sqrt(v_add(v_add(v_mul(dx, dx), v_mul(dy, dy)), E)));
        const vd inv2 = v_mul(inv, inv);
        const vd inv3 = v_mul(inv, inv2), inv5 = v_mul(inv3, inv2), inv7 = v_mul(inv5, inv2);
        const vd ixx = v_load(lxx + c), ixy = v_load(lxy + c), iyy = v_load(lyy + c), m = v_load(lcm + c);
        const vd idx = v_add(v_mul(ixx, dx), v_mul(ixy, dy)), idy = v_add(v_mul(ixy, dx), v_mul(iyy, dy));
        const vd did = v_add(v_mul(dx, idx), v_mul(dy, idy)), tr = v_add(ixx, iyy);
        const vd f = v_add(v_sub(v_mul(m, inv3), v_mul(v_mul(k15, tr), inv5)), v_mul(v_mul(k75, did), inv7));
        const vd g = v_mul(k3, inv5);
        ax = v_add(ax, v_sub(v_mul(f, dx), v_mul(g, idx)));
        ay = v_add(ay, v_sub(v_mul(f, dy), v_mul(g, idy)));
        ph = v_add(ph, v_add(v_sub(v_mul(v_mul(k05, tr), inv3), v_mul(m, inv)), v_mul(v_mul(v_sub(v_set(0.0), k15), did), inv5)));
    }
    double sax = v_sum(ax), say = v_sum(ay), sph = v_sum(ph);
    if (c < nc) {
        const double dx = lcx[c] - xi, dy = lcy[c] - yi;
        const double inv = 1.0 / sqrt(dx * dx + dy * dy + eps2);
        const double inv2 = inv * inv;
        const double inv3 = inv * inv2, inv5 = inv3 * inv2, inv7 = inv5 * inv2;
        const double idx = lxx[c] * dx + lxy[c] * dy, idy = lxy[c] * dx + lyy[c] * dy;
        const double did = dx * idx + dy * idy, tr = lxx[c] + lyy[c];
        const double f = lcm[c] * inv3 - 1.5 * tr * inv5 + 7.5 * did * inv7;
        sax += f * dx - 3.0 * inv5 * idx;
        say += f * dy - 3.0 * inv5 * idy;
        sph += 0.5 * tr * inv3 - lcm[c] * inv + -1.5 * did * inv5;
    }
    *oax += sax;
    *oay += say;
    *ophi += sph;
}

/* Sums bodies [j0, j1) of the arrays px, py, pm exactly for a body at
 * (xi, yi), two at a time. A pair at zero distance with no softening adds
 * nothing. */
static void sum_direct(const double *px, const double *py, const double *pm, int j0, int j1, double xi, double yi,
                       double eps2, double *oax, double *oay, double *ophi)
{
    const vd X = v_set(xi), Y = v_set(yi), E = v_set(eps2), one = v_set(1.0);
    vd ax = v_set(0.0), ay = v_set(0.0), ph = v_set(0.0);
    int j = j0;
    for (; j + 2 <= j1; j += 2) {
        const vd dx = v_sub(v_load(px + j), X), dy = v_sub(v_load(py + j), Y);
        const vd s2 = v_add(v_add(v_mul(dx, dx), v_mul(dy, dy)), E);
        const vd inv = v_where_pos(s2, v_div(one, v_sqrt(s2)));
        const vd mi = v_mul(v_load(pm + j), inv);
        const vd f = v_mul(v_mul(mi, inv), inv);
        ax = v_add(ax, v_mul(f, dx));
        ay = v_add(ay, v_mul(f, dy));
        ph = v_sub(ph, mi);
    }
    double sax = v_sum(ax), say = v_sum(ay), sph = v_sum(ph);
    if (j < j1) {
        const double dx = px[j] - xi, dy = py[j] - yi;
        const double s2 = dx * dx + dy * dy + eps2;
        if (s2 > 0.0) {
            const double inv = 1.0 / sqrt(s2);
            const double mi = pm[j] * inv;
            const double f = mi * inv * inv;
            sax += f * dx;
            say += f * dy;
            sph -= mi;
        }
    }
    *oax += sax;
    *oay += say;
    *ophi += sph;
}

/* One pair term: the pull on a body at (xi, yi) from a mass m at (x, y). */
static void pair(double x, double y, double m, double xi, double yi, double eps2, double *ax, double *ay, double *phi)
{
    const double dx = x - xi, dy = y - yi;
    const double s2 = dx * dx + dy * dy + eps2;
    if (!(s2 > 0.0)) return;
    const double inv = 1.0 / sqrt(s2);
    const double mi = m * inv;
    const double f = mi * inv * inv;
    *ax += f * dx;
    *ay += f * dy;
    *phi -= mi;
}

static void attract(const NbSystem *s, double xi, double yi, double *ax, double *ay)
{
    if (!s->attract) return;
    double unused = 0.0;
    pair(s->attract_x, s->attract_y, s->attract_m, xi, yi, s->attract_eps * s->attract_eps, ax, ay, &unused);
}

/* Forces on the bodies of group cell g. Returns the force terms summed. */
static long group(int g, NbSystem *s, double eps2, double epsh2)
{
    const NbNode *gn = &nodes[g];
    const int first = gn->first, count = gn->count;
    double gx0 = tx[first], gx1 = tx[first], gy0 = ty[first], gy1 = ty[first];
    for (int t = first + 1; t < first + count; t++) {
        if (tx[t] < gx0) gx0 = tx[t];
        if (tx[t] > gx1) gx1 = tx[t];
        if (ty[t] < gy0) gy0 = ty[t];
        if (ty[t] > gy1) gy1 = ty[t];
    }
    const double gcx = 0.5 * (gx0 + gx1), gcy = 0.5 * (gy0 + gy1);
    const double ghx = 0.5 * (gx1 - gx0), ghy = 0.5 * (gy1 - gy0);

    int nc = 0, nb = 0, self0 = -1;
    int k = 0;
    const int nn = node_count;
    while (k < nn) {
        const NbNode *nd = &nodes[k];
        double ex = fabs(nd->cx - gcx) - ghx, ey = fabs(nd->cy - gcy) - ghy;
        if (ex < 0.0) ex = 0.0;
        if (ey < 0.0) ey = 0.0;
        if (ex * ex + ey * ey >= nd->ropen2) { /* far from the whole group */
            lcx[nc] = nd->cx;
            lcy[nc] = nd->cy;
            lcm[nc] = nd->m;
            lxx[nc] = nd->ixx;
            lxy[nc] = nd->ixy;
            lyy[nc] = nd->iyy;
            nc++;
            k = nd->skip;
        } else if (nd->leaf) {
            if (nd->first == first && self0 < 0) self0 = nb; /* the group's own run starts */
            for (int j = nd->first; j < nd->first + nd->count; j++) {
                lbx[nb] = tx[j];
                lby[nb] = ty[j];
                lbm[nb] = tm[j];
                nb++;
            }
            k = nd->skip;
        } else {
            k++;
        }
    }
    if (self0 < 0) self0 = 0; /* cannot happen: the group's own leaves are always opened */

    for (int t = first; t < first + count; t++) {
        const double xi = tx[t], yi = ty[t];
        const int self = self0 + (t - first);
        double ax = 0.0, ay = 0.0, phi = 0.0;
        sum_cells(nc, xi, yi, eps2, &ax, &ay, &phi);
        sum_direct(lbx, lby, lbm, 0, self, xi, yi, eps2, &ax, &ay, &phi);
        sum_direct(lbx, lby, lbm, self + 1, nb, xi, yi, eps2, &ax, &ay, &phi);
        for (int q = 0; q < heavy_count; q++) {
            const int h = heavy_list[q];
            pair(s->x[h], s->y[h], s->m[h], xi, yi, epsh2, &ax, &ay, &phi);
        }
        attract(s, xi, yi, &ax, &ay);
        const int i = order[t];
        s->ax[i] = ax;
        s->ay[i] = ay;
        s->phi[i] = phi;
    }
    return (long)count * (nc + nb - 1 + heavy_count);
}

void nb_accel(NbSystem *s)
{
    build_tree(s);
    s->nodes = node_count;
    const double eps2 = s->eps * s->eps;
    const double epsh2 = s->eps_heavy * s->eps_heavy;
    long terms = 0;
    /* Light bodies in groups, in depth-first order: the largest cells with at
     * most NB_GROUP_MAX bodies, or leaves (which may hold more at the depth
     * limit or when the pool is short). Together they cover every light body
     * once. */
    int k = 0;
    while (k < node_count) {
        if (nodes[k].leaf || nodes[k].count <= NB_GROUP_MAX) {
            terms += group(k, s, eps2, epsh2);
            k = nodes[k].skip;
        } else {
            k++;
        }
    }
    /* Heavy bodies: every other body, directly, with the heavy softening. */
    for (int q = 0; q < heavy_count; q++) {
        const int h = heavy_list[q];
        const double xh = s->x[h], yh = s->y[h];
        double ax = 0.0, ay = 0.0, phi = 0.0;
        sum_direct(tx, ty, tm, 0, light_count, xh, yh, epsh2, &ax, &ay, &phi);
        for (int r = 0; r < heavy_count; r++) {
            if (r == q) continue;
            const int o = heavy_list[r];
            pair(s->x[o], s->y[o], s->m[o], xh, yh, epsh2, &ax, &ay, &phi);
        }
        attract(s, xh, yh, &ax, &ay);
        s->ax[h] = ax;
        s->ay[h] = ay;
        s->phi[h] = phi;
        terms += light_count + heavy_count - 1;
    }
    s->interactions = terms;
}

void nb_accel_direct(const NbSystem *s, double *ax, double *ay, double *phi)
{
    find_heavy(s);
    const double eps2 = s->eps * s->eps, epsh2 = s->eps_heavy * s->eps_heavy;
    for (int i = 0; i < s->n; i++) {
        const int hi = is_heavy(i);
        double sx = 0.0, sy = 0.0, sp = 0.0;
        for (int j = 0; j < s->n; j++) {
            if (j == i) continue;
            pair(s->x[j], s->y[j], s->m[j], s->x[i], s->y[i], hi || is_heavy(j) ? epsh2 : eps2, &sx, &sy, &sp);
        }
        ax[i] = sx;
        ay[i] = sy;
        phi[i] = sp;
    }
}

/* ---- Leapfrog ------------------------------------------------------------------- */

void nb_step(NbSystem *s, double h)
{
    const double hh = 0.5 * h;
    for (int i = 0; i < s->n; i++) { /* kick half a step, then drift a whole one */
        s->vx[i] += hh * s->ax[i];
        s->vy[i] += hh * s->ay[i];
        s->x[i] += h * s->vx[i];
        s->y[i] += h * s->vy[i];
    }
    nb_accel(s);
    for (int i = 0; i < s->n; i++) { /* the second half kick, at the new positions */
        s->vx[i] += hh * s->ax[i];
        s->vy[i] += hh * s->ay[i];
    }
}

/* ---- Diagnostics -------------------------------------------------------------------- */

double nb_kinetic(const NbSystem *s)
{
    double k = 0.0;
    for (int i = 0; i < s->n; i++) k += s->m[i] * (s->vx[i] * s->vx[i] + s->vy[i] * s->vy[i]);
    return 0.5 * k;
}

double nb_potential(const NbSystem *s)
{
    double w = 0.0;
    for (int i = 0; i < s->n; i++) w += s->m[i] * s->phi[i];
    return 0.5 * w;
}

double nb_potential_direct(const NbSystem *s)
{
    find_heavy(s);
    const double eps2 = s->eps * s->eps, epsh2 = s->eps_heavy * s->eps_heavy;
    double w = 0.0;
    for (int i = 0; i < s->n; i++) {
        const int hi = is_heavy(i);
        double wi = 0.0;
        for (int j = i + 1; j < s->n; j++) {
            const double dx = s->x[j] - s->x[i], dy = s->y[j] - s->y[i];
            const double s2 = dx * dx + dy * dy + (hi || is_heavy(j) ? epsh2 : eps2);
            if (s2 > 0.0) wi -= s->m[j] / sqrt(s2);
        }
        w += s->m[i] * wi;
    }
    return w;
}

void nb_momentum(const NbSystem *s, double *px, double *py)
{
    double ux = 0.0, uy = 0.0;
    for (int i = 0; i < s->n; i++) {
        ux += s->m[i] * s->vx[i];
        uy += s->m[i] * s->vy[i];
    }
    *px = ux;
    *py = uy;
}

double nb_angular_momentum(const NbSystem *s)
{
    double l = 0.0;
    for (int i = 0; i < s->n; i++) l += s->m[i] * (s->x[i] * s->vy[i] - s->y[i] * s->vx[i]);
    return l;
}

void nb_center_of_mass(const NbSystem *s, double *cx, double *cy, double *vx, double *vy)
{
    double m = 0.0, sx = 0.0, sy = 0.0, su = 0.0, sv = 0.0;
    for (int i = 0; i < s->n; i++) {
        m += s->m[i];
        sx += s->m[i] * s->x[i];
        sy += s->m[i] * s->y[i];
        su += s->m[i] * s->vx[i];
        sv += s->m[i] * s->vy[i];
    }
    if (!(m > 0.0)) m = 1.0;
    *cx = sx / m;
    *cy = sy / m;
    *vx = su / m;
    *vy = sv / m;
}

const NbNode *nb_tree(int *count)
{
    *count = node_count;
    return nodes;
}
