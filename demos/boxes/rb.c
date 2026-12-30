/* rb.c: the boxes demo's rigid-body engine. See rb.h for the method. */
#include "rb.h"

#include <math.h>
#include <string.h>

#define RB_PI 3.14159265358979323846

/* ---- Small helpers ------------------------------------------------------------- */

static double cross2(double ax, double ay, double bx, double by) { return ax * by - ay * bx; }
static double dmin(double a, double b) { return a < b ? a : b; }
static double dmax(double a, double b) { return a > b ? a : b; }

/* Masses are whole multiples of 2^-RB_MASS_BITS kg. With every mass and the
 * total below RB_MASS_LIMIT (2^13 kg), every sum and difference of masses is
 * exact in double precision (13 + 40 = 53 bits), whatever the order: this is
 * what lets a cut keep the total mass exactly. */
static double quantize_mass(double m)
{
    const double q = ldexp(1.0, RB_MASS_BITS);
    return floor(m * q + 0.5) / q;
}

static int is_moving(const RbBody *b) { return b->alive && b->type == RB_DYNAMIC && !b->asleep; }

/* ---- Polygons -------------------------------------------------------------------- */

typedef struct Mass2 {
    double area;   /* signed area (positive for counter-clockwise)            */
    double cx, cy; /* centroid, in the frame of the vertices                  */
    double j;      /* second moment of area about the centroid (I per density) */
} Mass2;

/* Area, centroid and polar second moment of a polygon, from a fan of
 * triangles at its first vertex (as Box2D's b2ComputePolygonMass). */
static Mass2 poly_mass(const double *px, const double *py, int n)
{
    double area = 0.0, cx = 0.0, cy = 0.0, inertia = 0.0;
    const double rx = px[0], ry = py[0];
    for (int i = 0; i < n; i++) {
        const int k = (i + 1) % n;
        const double e1x = px[i] - rx, e1y = py[i] - ry;
        const double e2x = px[k] - rx, e2y = py[k] - ry;
        const double d = cross2(e1x, e1y, e2x, e2y);
        const double tri = 0.5 * d;
        area += tri;
        cx += tri * (e1x + e2x) / 3.0;
        cy += tri * (e1y + e2y) / 3.0;
        const double ix = e1x * e1x + e2x * e1x + e2x * e2x;
        const double iy = e1y * e1y + e2y * e1y + e2y * e2y;
        inertia += (0.25 / 3.0 * d) * (ix + iy);
    }
    Mass2 m;
    m.area = area;
    if (area != 0.0) {
        cx /= area;
        cy /= area;
    }
    m.cx = rx + cx;
    m.cy = ry + cy;
    m.j = inertia - area * (cx * cx + cy * cy);
    return m;
}

/* Removes repeated and collinear (or inward-turning) vertices and makes the
 * winding counter-clockwise. Returns the number of vertices left, or 0 if
 * fewer than 3 remain. */
static int clean_polygon(double *px, double *py, int n)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (m > 0) {
            const double dx = px[i] - px[m - 1], dy = py[i] - py[m - 1];
            if (dx * dx + dy * dy < 1e-12) continue;
        }
        px[m] = px[i];
        py[m] = py[i];
        m++;
    }
    while (m > 1) {
        const double dx = px[m - 1] - px[0], dy = py[m - 1] - py[0];
        if (dx * dx + dy * dy >= 1e-12) break;
        m--;
    }
    if (m < 3) return 0;
    double area2 = 0.0;
    for (int i = 0; i < m; i++) {
        const int k = (i + 1) % m;
        area2 += cross2(px[i], py[i], px[k], py[k]);
    }
    if (area2 < 0.0) {
        for (int i = 0, k = m - 1; i < k; i++, k--) {
            double t = px[i];
            px[i] = px[k];
            px[k] = t;
            t = py[i];
            py[i] = py[k];
            py[k] = t;
        }
    }
    int changed = 1;
    while (changed && m >= 3) {
        changed = 0;
        for (int i = 0; i < m; i++) {
            const int ip = (i + m - 1) % m, in = (i + 1) % m;
            const double e1x = px[i] - px[ip], e1y = py[i] - py[ip];
            const double e2x = px[in] - px[i], e2y = py[in] - py[i];
            const double l1 = sqrt(e1x * e1x + e1y * e1y), l2 = sqrt(e2x * e2x + e2y * e2y);
            if (cross2(e1x, e1y, e2x, e2y) <= 1e-9 * l1 * l2) {
                for (int k = i; k + 1 < m; k++) {
                    px[k] = px[k + 1];
                    py[k] = py[k + 1];
                }
                m--;
                changed = 1;
                break;
            }
        }
    }
    return m >= 3 ? m : 0;
}

/* Stores the shape: vertices relative to (cx, cy), edge normals, radius.
 * Returns 0 if an edge has no length. */
static int set_shape(RbBody *b, const double *px, const double *py, int n, double cx, double cy)
{
    double r = 0.0;
    for (int i = 0; i < n; i++) {
        b->lx[i] = px[i] - cx;
        b->ly[i] = py[i] - cy;
        r = dmax(r, sqrt(b->lx[i] * b->lx[i] + b->ly[i] * b->ly[i]));
    }
    for (int i = 0; i < n; i++) {
        const int k = (i + 1) % n;
        const double ex = b->lx[k] - b->lx[i], ey = b->ly[k] - b->ly[i];
        const double len = sqrt(ex * ex + ey * ey);
        if (!(len > 0.0)) return 0;
        b->lnx[i] = ey / len;
        b->lny[i] = -ex / len;
    }
    b->n = n;
    b->radius = r;
    return 1;
}

void rb_update_pose(RbBody *b)
{
    b->c = cos(b->a);
    b->s = sin(b->a);
    double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
    for (int i = 0; i < b->n; i++) {
        const double wx = b->x + b->c * b->lx[i] - b->s * b->ly[i];
        const double wy = b->y + b->s * b->lx[i] + b->c * b->ly[i];
        b->wx[i] = wx;
        b->wy[i] = wy;
        b->wnx[i] = b->c * b->lnx[i] - b->s * b->lny[i];
        b->wny[i] = b->s * b->lnx[i] + b->c * b->lny[i];
        x0 = dmin(x0, wx);
        y0 = dmin(y0, wy);
        x1 = dmax(x1, wx);
        y1 = dmax(y1, wy);
    }
    b->minx = x0;
    b->miny = y0;
    b->maxx = x1;
    b->maxy = y1;
}

/* ---- World and bodies --------------------------------------------------------------- */

void rb_world_init(RbWorld *w)
{
    memset(w, 0, sizeof *w);
    w->gx = 0.0;
    w->gy = -9.81;
    w->dt = 1.0 / 60.0;
    w->substeps = 4;
    w->iterations = 8;
    w->sleeping = 1;
    w->warm = 1;
    w->drag.hertz = 5.0;
    w->drag.damping = 0.7;
    w->drag.max_force_per_kg = 1000.0 * 9.81;
    w->order_dirty = 1;
}

static int new_slot(RbWorld *w)
{
    for (int i = 0; i < w->body_count; i++)
        if (!w->body[i].alive) return i;
    if (w->body_count < RB_MAX_BODIES) return w->body_count++;
    return -1;
}

static void set_mass(RbBody *b, double mass, const Mass2 *mp)
{
    b->area = mp->area;
    if (b->type != RB_DYNAMIC) {
        b->m = b->im = b->I = b->iI = 0.0;
        return;
    }
    b->m = mass;
    b->im = 1.0 / mass;
    b->I = mass / mp->area * mp->j;
    b->iI = b->I > 0.0 ? 1.0 / b->I : 0.0;
}

int rb_add_polygon(RbWorld *w, int type, const double *xy, int n, double x, double y, double angle,
                   double density, double friction, double restitution)
{
    if (n < 3 || n > RB_MAX_VERTS || (type != RB_DYNAMIC && type != RB_STATIC)) return -1;
    if (!isfinite(x) || !isfinite(y) || !isfinite(angle)) return -1;
    double px[RB_MAX_VERTS], py[RB_MAX_VERTS];
    for (int i = 0; i < n; i++) {
        px[i] = xy[2 * i];
        py[i] = xy[2 * i + 1];
        if (!isfinite(px[i]) || !isfinite(py[i])) return -1;
    }
    n = clean_polygon(px, py, n);
    if (n < 3) return -1;
    const Mass2 mp = poly_mass(px, py, n);
    if (!(mp.area > 1e-9)) return -1;
    double mass = 0.0;
    if (type == RB_DYNAMIC) {
        mass = quantize_mass(density * mp.area);
        if (!(mass > 0.0) || mass >= RB_MASS_LIMIT) return -1;
    }
    const int i = new_slot(w);
    if (i < 0) return -1;
    RbBody *b = &w->body[i];
    memset(b, 0, sizeof *b);
    if (!set_shape(b, px, py, n, mp.cx, mp.cy)) return -1; /* the slot stays free */
    b->type = type;
    const double c = cos(angle), s = sin(angle);
    b->x = x + c * mp.cx - s * mp.cy;
    b->y = y + s * mp.cx + c * mp.cy;
    b->a = angle;
    b->px = b->x;
    b->py = b->y;
    b->pa = b->a;
    b->friction = friction;
    b->restitution = restitution;
    set_mass(b, mass, &mp);
    b->alive = 1;
    rb_update_pose(b);
    w->alive_count++;
    w->order_dirty = 1;
    return i;
}

int rb_add_box(RbWorld *w, int type, double x, double y, double half_w, double half_h, double angle,
               double density, double friction, double restitution)
{
    const double xy[8] = { -half_w, -half_h, half_w, -half_h, half_w, half_h, -half_w, half_h };
    return rb_add_polygon(w, type, xy, 4, x, y, angle, density, friction, restitution);
}

int rb_add_regular(RbWorld *w, int type, double x, double y, double radius, int n, double angle, double density,
                   double friction, double restitution)
{
    if (n < 3 || n > RB_MAX_VERTS) return -1;
    double xy[2 * RB_MAX_VERTS];
    for (int i = 0; i < n; i++) {
        const double t = 2.0 * RB_PI * ((double)i + 0.5) / (double)n;
        xy[2 * i] = radius * cos(t);
        xy[2 * i + 1] = radius * sin(t);
    }
    return rb_add_polygon(w, type, xy, n, x, y, angle, density, friction, restitution);
}

void rb_wake(RbWorld *w, int i)
{
    if (i < 0 || i >= w->body_count) return;
    RbBody *b = &w->body[i];
    if (!b->alive || b->type != RB_DYNAMIC) return;
    b->asleep = 0;
    b->sleep_time = 0.0;
}

void rb_wake_all(RbWorld *w)
{
    for (int i = 0; i < w->body_count; i++) rb_wake(w, i);
}

/* Drops body i's contacts from the current list (keeping the others in
 * order), waking its partners if asked. */
static void forget_contacts(RbWorld *w, int i, int wake_partners)
{
    RbArbiter *list = w->arb[w->cur];
    const int n = w->arb_count[w->cur];
    int m = 0;
    for (int k = 0; k < n; k++) {
        if (list[k].a == i || list[k].b == i) {
            if (wake_partners) rb_wake(w, list[k].a == i ? list[k].b : list[k].a);
            continue;
        }
        if (m != k) list[m] = list[k];
        m++;
    }
    w->arb_count[w->cur] = m;
}

void rb_remove_body(RbWorld *w, int i)
{
    if (i < 0 || i >= w->body_count || !w->body[i].alive) return;
    forget_contacts(w, i, 1);
    for (int k = 0; k < w->joint_count; k++) {
        RbJoint *j = &w->joint[k];
        if (!j->alive || (j->a != i && j->b != i)) continue;
        j->alive = 0;
        w->joints_alive--;
        rb_wake(w, j->a == i ? j->b : j->a);
    }
    if (w->drag.active && w->drag.body == i) w->drag.active = 0;
    w->body[i].alive = 0;
    w->alive_count--;
    w->order_dirty = 1;
}

int rb_add_joint(RbWorld *w, int a, int b, double x, double y, double break_force)
{
    if (a < 0 || b < 0 || a >= w->body_count || b >= w->body_count || a == b) return -1;
    const RbBody *A = &w->body[a], *B = &w->body[b];
    if (!A->alive || !B->alive || (A->type == RB_STATIC && B->type == RB_STATIC)) return -1;
    int k = -1;
    for (int i = 0; i < w->joint_count; i++)
        if (!w->joint[i].alive) {
            k = i;
            break;
        }
    if (k < 0) {
        if (w->joint_count >= RB_MAX_JOINTS) return -1;
        k = w->joint_count++;
    }
    RbJoint *j = &w->joint[k];
    memset(j, 0, sizeof *j);
    j->a = a;
    j->b = b;
    const double qax = x - A->x, qay = y - A->y, qbx = x - B->x, qby = y - B->y;
    j->lax = A->c * qax + A->s * qay;
    j->lay = -A->s * qax + A->c * qay;
    j->lbx = B->c * qbx + B->s * qby;
    j->lby = -B->s * qbx + B->c * qby;
    j->break_force = break_force > 0.0 ? break_force : 0.0;
    j->alive = 1;
    w->joints_alive++;
    return k;
}

/* ---- Narrow phase: two convex polygons (SAT and clipping) --------------------------- */

typedef struct Manifold {
    int      count;
    double   nx, ny; /* from A to B */
    double   x[2], y[2], sep[2];
    uint32_t id[2];
} Manifold;

/* The face of p1 along which p2 is farthest away: the largest over p1's edge
 * normals of the least distance of p2's vertices in front of that edge. */
static double max_separation(const RbBody *p1, const RbBody *p2, int *edge)
{
    double best = -INFINITY;
    int bi = 0;
    for (int i = 0; i < p1->n; i++) {
        const double nx = p1->wnx[i], ny = p1->wny[i], vx = p1->wx[i], vy = p1->wy[i];
        double si = INFINITY;
        for (int j = 0; j < p2->n; j++) {
            const double d = nx * (p2->wx[j] - vx) + ny * (p2->wy[j] - vy);
            if (d < si) si = d;
        }
        if (si > best) {
            best = si;
            bi = i;
        }
    }
    *edge = bi;
    return best;
}

typedef struct ClipVertex {
    double   x, y;
    uint32_t id;
} ClipVertex;

/* Keeps the part of segment `in` behind the line n.p = offset. */
static int clip_segment(ClipVertex out[2], const ClipVertex in[2], double nx, double ny, double offset,
                        uint32_t clip_id)
{
    int k = 0;
    const double d0 = nx * in[0].x + ny * in[0].y - offset;
    const double d1 = nx * in[1].x + ny * in[1].y - offset;
    if (d0 <= 0.0) out[k++] = in[0];
    if (d1 <= 0.0) out[k++] = in[1];
    if (d0 * d1 < 0.0) {
        const double t = d0 / (d0 - d1);
        out[k].x = in[0].x + t * (in[1].x - in[0].x);
        out[k].y = in[0].y + t * (in[1].y - in[0].y);
        out[k].id = clip_id | (in[0].id & 0x0Fu);
        k++;
    }
    return k;
}

/* Box2D's polygon-polygon manifold (b2CollidePolygons), with the points kept
 * while their separation is below `spec` (speculative contacts). */
static int collide_polygons(const RbBody *A, const RbBody *B, double spec, Manifold *m)
{
    m->count = 0;
    int ea, eb;
    const double sa = max_separation(A, B, &ea);
    if (sa > spec) return 0;
    const double sb = max_separation(B, A, &eb);
    if (sb > spec) return 0;

    const RbBody *p1, *p2;
    int e1, flip;
    if (sb > sa + 0.1 * RB_LINEAR_SLOP) {
        p1 = B;
        p2 = A;
        e1 = eb;
        flip = 1;
    } else {
        p1 = A;
        p2 = B;
        e1 = ea;
        flip = 0;
    }
    const double n1x = p1->wnx[e1], n1y = p1->wny[e1];

    /* incident edge: the edge of p2 facing most against the reference normal */
    int e2 = 0;
    double least = INFINITY;
    for (int i = 0; i < p2->n; i++) {
        const double d = n1x * p2->wnx[i] + n1y * p2->wny[i];
        if (d < least) {
            least = d;
            e2 = i;
        }
    }
    const int i1 = e2, i2 = (e2 + 1) % p2->n;
    ClipVertex inc[2] = { { p2->wx[i1], p2->wy[i1], (uint32_t)i1 }, { p2->wx[i2], p2->wy[i2], (uint32_t)i2 } };

    const int k1 = e1, k2 = (e1 + 1) % p1->n;
    const double v1x = p1->wx[k1], v1y = p1->wy[k1], v2x = p1->wx[k2], v2y = p1->wy[k2];
    double tx = v2x - v1x, ty = v2y - v1y;
    const double tl = sqrt(tx * tx + ty * ty);
    if (!(tl > 0.0)) return 0;
    tx /= tl;
    ty /= tl;
    const double front = n1x * v1x + n1y * v1y;
    const double side1 = -(tx * v1x + ty * v1y);
    const double side2 = tx * v2x + ty * v2y;

    ClipVertex c1[2], c2[2];
    if (clip_segment(c1, inc, -tx, -ty, side1, 0x10u) < 2) return 0;
    if (clip_segment(c2, c1, tx, ty, side2, 0x20u) < 2) return 0;

    m->nx = flip ? -n1x : n1x;
    m->ny = flip ? -n1y : n1y;
    for (int k = 0; k < 2; k++) {
        const double sep = n1x * c2[k].x + n1y * c2[k].y - front;
        if (sep > spec) continue;
        const int q = m->count++;
        m->sep[q] = sep;
        m->x[q] = c2[k].x - 0.5 * sep * n1x; /* halfway between the surfaces */
        m->y[q] = c2[k].y - 0.5 * sep * n1y;
        m->id[q] = ((uint32_t)flip << 20) | ((uint32_t)e1 << 12) | ((uint32_t)e2 << 8) | c2[k].id;
    }
    return m->count;
}

/* ---- Broad phase: sweep and prune on x, contacts matched to the last list ------------ */

static uint32_t hash_slot(uint32_t key) { return (key * 2654435761u) >> (32 - RB_HASH_BITS); }

static void hash_build(RbWorld *w, const RbArbiter *list, int n)
{
    const uint32_t mask = (1u << RB_HASH_BITS) - 1u;
    w->stamp++;
    if (w->stamp == 0u) { /* wrapped: clear so old stamps cannot match */
        memset(w->hash, 0, sizeof w->hash);
        w->stamp = 1u;
    }
    for (int k = 0; k < n; k++) {
        uint32_t h = hash_slot(list[k].key);
        while (w->hash[h].stamp == w->stamp) h = (h + 1u) & mask;
        w->hash[h].key = list[k].key;
        w->hash[h].index = k;
        w->hash[h].stamp = w->stamp;
    }
}

static int hash_find(const RbWorld *w, uint32_t key)
{
    const uint32_t mask = (1u << RB_HASH_BITS) - 1u;
    uint32_t h = hash_slot(key);
    while (w->hash[h].stamp == w->stamp) {
        if (w->hash[h].key == key) return w->hash[h].index;
        h = (h + 1u) & mask;
    }
    return -1;
}

/* Alive bodies by the left edge of their bounds; insertion sort, since the
 * order hardly changes between substeps. Ties go by index. */
static void sort_order(RbWorld *w)
{
    if (w->order_dirty) {
        w->order_count = 0;
        for (int i = 0; i < w->body_count; i++)
            if (w->body[i].alive) w->order[w->order_count++] = i;
        w->order_dirty = 0;
    }
    for (int i = 1; i < w->order_count; i++) {
        const int k = w->order[i];
        const double key = w->body[k].minx;
        int j = i - 1;
        while (j >= 0) {
            const int o = w->order[j];
            const double ok = w->body[o].minx;
            if (ok < key || (ok == key && o < k)) break;
            w->order[j + 1] = o;
            j--;
        }
        w->order[j + 1] = k;
    }
}

static void prepare_bodies(RbWorld *w, double h)
{
    for (int i = 0; i < w->body_count; i++) {
        RbBody *b = &w->body[i];
        if (!b->alive) continue;
        const int moving = is_moving(b);
        b->ime = moving ? b->im : 0.0;
        b->iie = moving ? b->iI : 0.0;
        rb_update_pose(b);
        double margin = 0.5 * RB_SPECULATIVE;
        if (moving) margin += h * (sqrt(b->vx * b->vx + b->vy * b->vy) + fabs(b->w) * b->radius);
        if (margin > 0.5) margin = 0.5;
        b->margin = margin;
        b->minx -= margin;
        b->miny -= margin;
        b->maxx += margin;
        b->maxy += margin;
        b->pvx = b->pvy = b->pw = 0.0;
    }
}

static void wake_now(RbBody *b)
{
    b->asleep = 0;
    b->sleep_time = 0.0;
    b->ime = b->im;
    b->iie = b->iI;
}

static void collide(RbWorld *w)
{
    const int old = w->cur, nw = 1 - w->cur;
    const RbArbiter *olds = w->arb[old];
    RbArbiter *list = w->arb[nw];
    int n = 0;
    hash_build(w, olds, w->arb_count[old]);
    sort_order(w);
    w->arb_dropped = 0;

    for (int oi = 0; oi < w->order_count; oi++) {
        const int i = w->order[oi];
        const RbBody *bi = &w->body[i];
        for (int oj = oi + 1; oj < w->order_count; oj++) {
            const int j = w->order[oj];
            const RbBody *bj = &w->body[j];
            if (bj->minx > bi->maxx) break;
            if (bj->miny > bi->maxy || bj->maxy < bi->miny) continue;
            if (bi->type == RB_STATIC && bj->type == RB_STATIC) continue;
            const int a = i < j ? i : j, b = i < j ? j : i;
            RbBody *A = &w->body[a], *B = &w->body[b];
            const uint32_t key = ((uint32_t)a << 16) | (uint32_t)b;
            const int k_old = hash_find(w, key);
            const int ma = is_moving(A), mb = is_moving(B);
            if (!ma && !mb) { /* nothing moved: keep the old contacts as they were */
                if (k_old >= 0) {
                    if (n < RB_MAX_ARBITERS) list[n++] = olds[k_old];
                    else w->arb_dropped++;
                }
                continue;
            }
            Manifold m;
            if (!collide_polygons(A, B, A->margin + B->margin, &m)) continue;
            if (n >= RB_MAX_ARBITERS) {
                w->arb_dropped++;
                continue;
            }
            /* A moving body reaching a sleeping one wakes it now, so it is not
             * treated as fixed for the rest of this step. */
            if (ma && !mb && B->type == RB_DYNAMIC && A->sleep_time == 0.0) wake_now(B);
            if (mb && !ma && A->type == RB_DYNAMIC && B->sleep_time == 0.0) wake_now(A);

            RbArbiter *r = &list[n++];
            r->key = key;
            r->a = a;
            r->b = b;
            r->count = m.count;
            r->active = 0;
            r->nx = m.nx;
            r->ny = m.ny;
            r->friction = dmin(A->friction, B->friction);
            r->restitution = dmax(A->restitution, B->restitution);
            const RbArbiter *o = k_old >= 0 ? &olds[k_old] : NULL;
            for (int q = 0; q < m.count; q++) {
                RbContact *c = &r->c[q];
                memset(c, 0, sizeof *c);
                c->x = m.x[q];
                c->y = m.y[q];
                c->sep = m.sep[q];
                c->id = m.id[q];
                w->deepest = dmax(w->deepest, -c->sep);
                if (o && w->warm) {
                    for (int p = 0; p < o->count; p++) {
                        if (o->c[p].id != c->id) continue;
                        c->pn = o->c[p].pn;
                        c->pt = o->c[p].pt;
                        break;
                    }
                }
            }
        }
    }
    w->arb_count[nw] = n;
    w->cur = nw;
}

/* ---- Solver ---------------------------------------------------------------------------- */

static void apply_impulse(RbBody *A, RbBody *B, double rax, double ray, double rbx, double rby, double px,
                          double py)
{
    A->vx -= A->ime * px;
    A->vy -= A->ime * py;
    A->w -= A->iie * cross2(rax, ray, px, py);
    B->vx += B->ime * px;
    B->vy += B->ime * py;
    B->w += B->iie * cross2(rbx, rby, px, py);
}

static void apply_pseudo(RbBody *A, RbBody *B, double rax, double ray, double rbx, double rby, double px,
                         double py)
{
    A->pvx -= A->ime * px;
    A->pvy -= A->ime * py;
    A->pw -= A->iie * cross2(rax, ray, px, py);
    B->pvx += B->ime * px;
    B->pvy += B->ime * py;
    B->pw += B->iie * cross2(rbx, rby, px, py);
}

static void prepare_contacts(RbWorld *w, double h)
{
    RbArbiter *list = w->arb[w->cur];
    const int n = w->arb_count[w->cur];
    for (int k = 0; k < n; k++) {
        RbArbiter *r = &list[k];
        RbBody *A = &w->body[r->a], *B = &w->body[r->b];
        r->active = A->ime > 0.0 || B->ime > 0.0;
        if (!r->active) continue;
        const double nx = r->nx, ny = r->ny, tx = ny, ty = -nx;
        int impact = 0;
        for (int q = 0; q < r->count; q++) {
            RbContact *c = &r->c[q];
            c->rax = c->x - A->x;
            c->ray = c->y - A->y;
            c->rbx = c->x - B->x;
            c->rby = c->y - B->y;
            const double rna = cross2(c->rax, c->ray, nx, ny), rnb = cross2(c->rbx, c->rby, nx, ny);
            const double kn = A->ime + B->ime + A->iie * rna * rna + B->iie * rnb * rnb;
            c->nmass = kn > 0.0 ? 1.0 / kn : 0.0;
            const double rta = cross2(c->rax, c->ray, tx, ty), rtb = cross2(c->rbx, c->rby, tx, ty);
            const double kt = A->ime + B->ime + A->iie * rta * rta + B->iie * rtb * rtb;
            c->tmass = kt > 0.0 ? 1.0 / kt : 0.0;
            const double dvx = B->vx - B->w * c->rby - A->vx + A->w * c->ray;
            const double dvy = B->vy + B->w * c->rbx - A->vy - A->w * c->rax;
            const double vn = dvx * nx + dvy * ny;
            /* Speculative: still apart, so the bodies may close the gap in this
             * substep but no more. Touching: no approach at all. */
            c->target = c->sep > 0.0 ? -c->sep / h : 0.0;
            /* Restitution, once the surfaces meet within this substep. */
            if (r->restitution > 0.0 && vn < -RB_RESTITUTION_THRESHOLD && c->sep + vn * h < 0.0)
                c->target = -r->restitution * vn;
            if (vn <= -RB_IMPACT_SPEED && c->sep + vn * h < 0.0) impact = 1;
            const double depth = -c->sep - RB_LINEAR_SLOP;
            c->bias = depth > 0.0 ? dmin(RB_BAUMGARTE * depth, RB_MAX_CORRECTION) / h : 0.0;
            c->pb = 0.0;
            if (!w->warm) c->pn = c->pt = 0.0;
        }
        w->impacts += (uint32_t)impact; /* counted only: nothing in the step reads it */
    }
}

static void warm_start_contacts(RbWorld *w)
{
    RbArbiter *list = w->arb[w->cur];
    const int n = w->arb_count[w->cur];
    for (int k = 0; k < n; k++) {
        RbArbiter *r = &list[k];
        if (!r->active) continue;
        RbBody *A = &w->body[r->a], *B = &w->body[r->b];
        const double nx = r->nx, ny = r->ny, tx = ny, ty = -nx;
        for (int q = 0; q < r->count; q++) {
            const RbContact *c = &r->c[q];
            apply_impulse(A, B, c->rax, c->ray, c->rbx, c->rby, c->pn * nx + c->pt * tx, c->pn * ny + c->pt * ty);
        }
    }
}

static void solve_contacts(RbWorld *w)
{
    RbArbiter *list = w->arb[w->cur];
    const int n = w->arb_count[w->cur];
    for (int k = 0; k < n; k++) {
        RbArbiter *r = &list[k];
        if (!r->active) continue;
        RbBody *A = &w->body[r->a], *B = &w->body[r->b];
        const double nx = r->nx, ny = r->ny, tx = ny, ty = -nx;
        /* friction first, within the cone of the normal impulse so far */
        for (int q = 0; q < r->count; q++) {
            RbContact *c = &r->c[q];
            const double dvx = B->vx - B->w * c->rby - A->vx + A->w * c->ray;
            const double dvy = B->vy + B->w * c->rbx - A->vy - A->w * c->rax;
            const double vt = dvx * tx + dvy * ty;
            const double maxf = r->friction * c->pn;
            double np = c->pt - c->tmass * vt;
            np = np < -maxf ? -maxf : np > maxf ? maxf : np;
            const double d = np - c->pt;
            c->pt = np;
            apply_impulse(A, B, c->rax, c->ray, c->rbx, c->rby, d * tx, d * ty);
        }
        for (int q = 0; q < r->count; q++) {
            RbContact *c = &r->c[q];
            const double dvx = B->vx - B->w * c->rby - A->vx + A->w * c->ray;
            const double dvy = B->vy + B->w * c->rbx - A->vy - A->w * c->rax;
            const double vn = dvx * nx + dvy * ny;
            const double np = dmax(c->pn - c->nmass * (vn - c->target), 0.0);
            const double d = np - c->pn;
            c->pn = np;
            apply_impulse(A, B, c->rax, c->ray, c->rbx, c->rby, d * nx, d * ny);
        }
    }
}

static void solve_contacts_pseudo(RbWorld *w)
{
    RbArbiter *list = w->arb[w->cur];
    const int n = w->arb_count[w->cur];
    for (int k = 0; k < n; k++) {
        RbArbiter *r = &list[k];
        if (!r->active) continue;
        RbBody *A = &w->body[r->a], *B = &w->body[r->b];
        const double nx = r->nx, ny = r->ny;
        for (int q = 0; q < r->count; q++) {
            RbContact *c = &r->c[q];
            const double dvx = B->pvx - B->pw * c->rby - A->pvx + A->pw * c->ray;
            const double dvy = B->pvy + B->pw * c->rbx - A->pvy - A->pw * c->rax;
            const double vn = dvx * nx + dvy * ny;
            const double np = dmax(c->pb + c->nmass * (c->bias - vn), 0.0);
            const double d = np - c->pb;
            c->pb = np;
            apply_pseudo(A, B, c->rax, c->ray, c->rbx, c->rby, d * nx, d * ny);
        }
    }
}

static int joint_active(const RbWorld *w, const RbJoint *j)
{
    return j->alive && (w->body[j->a].ime > 0.0 || w->body[j->b].ime > 0.0);
}

static void prepare_joints(RbWorld *w, double h)
{
    for (int k = 0; k < w->joint_count; k++) {
        RbJoint *j = &w->joint[k];
        if (!joint_active(w, j)) continue;
        RbBody *A = &w->body[j->a], *B = &w->body[j->b];
        j->rax = A->c * j->lax - A->s * j->lay;
        j->ray = A->s * j->lax + A->c * j->lay;
        j->rbx = B->c * j->lbx - B->s * j->lby;
        j->rby = B->s * j->lbx + B->c * j->lby;
        const double ms = A->ime + B->ime;
        const double k11 = ms + A->iie * j->ray * j->ray + B->iie * j->rby * j->rby;
        const double k12 = -A->iie * j->rax * j->ray - B->iie * j->rbx * j->rby;
        const double k22 = ms + A->iie * j->rax * j->rax + B->iie * j->rbx * j->rbx;
        double det = k11 * k22 - k12 * k12;
        det = det != 0.0 ? 1.0 / det : 0.0;
        j->m11 = det * k22;
        j->m12 = -det * k12;
        j->m22 = det * k11;
        /* position error, removed through pseudo velocities like overlap */
        const double cx = B->x + j->rbx - A->x - j->rax, cy = B->y + j->rby - A->y - j->ray;
        double bx = -RB_BAUMGARTE * cx, by = -RB_BAUMGARTE * cy;
        const double bl = sqrt(bx * bx + by * by);
        if (bl > RB_MAX_CORRECTION) {
            bx *= RB_MAX_CORRECTION / bl;
            by *= RB_MAX_CORRECTION / bl;
        }
        j->bx = bx / h;
        j->by = by / h;
        if (!w->warm) j->px = j->py = 0.0;
        apply_impulse(A, B, j->rax, j->ray, j->rbx, j->rby, j->px, j->py);
    }
}

static void solve_joints(RbWorld *w)
{
    for (int k = 0; k < w->joint_count; k++) {
        RbJoint *j = &w->joint[k];
        if (!joint_active(w, j)) continue;
        RbBody *A = &w->body[j->a], *B = &w->body[j->b];
        const double cdx = B->vx - B->w * j->rby - A->vx + A->w * j->ray;
        const double cdy = B->vy + B->w * j->rbx - A->vy - A->w * j->rax;
        const double lx = -(j->m11 * cdx + j->m12 * cdy), ly = -(j->m12 * cdx + j->m22 * cdy);
        j->px += lx;
        j->py += ly;
        apply_impulse(A, B, j->rax, j->ray, j->rbx, j->rby, lx, ly);
    }
}

static void solve_joints_pseudo(RbWorld *w)
{
    for (int k = 0; k < w->joint_count; k++) {
        RbJoint *j = &w->joint[k];
        if (!joint_active(w, j)) continue;
        RbBody *A = &w->body[j->a], *B = &w->body[j->b];
        const double cdx = B->pvx - B->pw * j->rby - A->pvx + A->pw * j->ray - j->bx;
        const double cdy = B->pvy + B->pw * j->rbx - A->pvy - A->pw * j->rax - j->by;
        const double lx = -(j->m11 * cdx + j->m12 * cdy), ly = -(j->m12 * cdx + j->m22 * cdy);
        apply_pseudo(A, B, j->rax, j->ray, j->rbx, j->rby, lx, ly);
    }
}

/* A joint breaks when the impulse it needed in this substep, over the
 * substep, passes its breaking force. */
static void break_joints(RbWorld *w, double h)
{
    for (int k = 0; k < w->joint_count; k++) {
        RbJoint *j = &w->joint[k];
        if (!joint_active(w, j)) continue;
        j->load = sqrt(j->px * j->px + j->py * j->py) / h;
        if (j->break_force > 0.0 && j->load > j->break_force) {
            j->alive = 0;
            w->joints_alive--;
            w->joints_broken++;
            rb_wake(w, j->a);
            rb_wake(w, j->b);
        }
    }
}

/* Box2D's mouse joint: a spring of `hertz` with damping ratio `damping`,
 * as a soft constraint, its force capped at max_force_per_kg times the mass. */
static void prepare_drag(RbWorld *w, double h)
{
    RbDrag *d = &w->drag;
    if (!d->active) return;
    RbBody *b = &w->body[d->body];
    if (!b->alive || b->ime == 0.0) {
        d->active = 0;
        return;
    }
    const double omega = 2.0 * RB_PI * d->hertz;
    const double k = b->m * omega * omega, c = 2.0 * b->m * d->damping * omega;
    double g = h * (c + h * k);
    g = g > 0.0 ? 1.0 / g : 0.0;
    const double beta = h * k * g;
    d->rx = b->c * d->lx - b->s * d->ly;
    d->ry = b->s * d->lx + b->c * d->ly;
    const double k11 = b->ime + b->iie * d->ry * d->ry + g;
    const double k12 = -b->iie * d->rx * d->ry;
    const double k22 = b->ime + b->iie * d->rx * d->rx + g;
    double det = k11 * k22 - k12 * k12;
    det = det != 0.0 ? 1.0 / det : 0.0;
    d->m11 = det * k22;
    d->m12 = -det * k12;
    d->m22 = det * k11;
    d->gamma_ = g;
    d->cx = (b->x + d->rx - d->tx) * beta;
    d->cy = (b->y + d->ry - d->ty) * beta;
    b->w *= 0.98; /* as Box2D: keeps a held body from spinning up */
    b->vx += b->ime * d->px;
    b->vy += b->ime * d->py;
    b->w += b->iie * cross2(d->rx, d->ry, d->px, d->py);
}

static void solve_drag(RbWorld *w, double h)
{
    RbDrag *d = &w->drag;
    if (!d->active) return;
    RbBody *b = &w->body[d->body];
    const double cdx = b->vx - b->w * d->ry, cdy = b->vy + b->w * d->rx;
    const double ex = cdx + d->cx + d->gamma_ * d->px, ey = cdy + d->cy + d->gamma_ * d->py;
    double ix = -(d->m11 * ex + d->m12 * ey), iy = -(d->m12 * ex + d->m22 * ey);
    const double ox = d->px, oy = d->py;
    d->px += ix;
    d->py += iy;
    const double max_impulse = h * d->max_force_per_kg * b->m;
    const double len = sqrt(d->px * d->px + d->py * d->py);
    if (len > max_impulse) {
        d->px *= max_impulse / len;
        d->py *= max_impulse / len;
    }
    ix = d->px - ox;
    iy = d->py - oy;
    b->vx += b->ime * ix;
    b->vy += b->ime * iy;
    b->w += b->iie * cross2(d->rx, d->ry, ix, iy);
}

/* ---- Sleeping by islands ------------------------------------------------------------------ */

static int find_root(int *parent, int i)
{
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

static void unite(int *parent, int a, int b)
{
    a = find_root(parent, a);
    b = find_root(parent, b);
    if (a == b) return;
    if (a < b) parent[b] = a;
    else parent[a] = b;
}

static void update_sleep(RbWorld *w)
{
    const double lin2 = RB_SLEEP_LINEAR * RB_SLEEP_LINEAR, ang2 = RB_SLEEP_ANGULAR * RB_SLEEP_ANGULAR;
    for (int i = 0; i < w->body_count; i++) {
        RbBody *b = &w->body[i];
        w->parent[i] = i;
        if (!is_moving(b)) continue;
        const int held = w->drag.active && w->drag.body == i;
        if (held || b->vx * b->vx + b->vy * b->vy > lin2 || b->w * b->w > ang2) b->sleep_time = 0.0;
        else b->sleep_time += w->dt;
    }
    if (!w->sleeping) { /* timers count only while sleeping is allowed */
        for (int i = 0; i < w->body_count; i++) rb_wake(w, i);
        return;
    }
    int na;
    const RbArbiter *list = rb_arbiters(w, &na);
    for (int k = 0; k < na; k++) {
        const RbArbiter *r = &list[k];
        if (w->body[r->a].type != RB_DYNAMIC || w->body[r->b].type != RB_DYNAMIC) continue;
        double least = INFINITY;
        for (int q = 0; q < r->count; q++) least = dmin(least, r->c[q].sep);
        if (least < RB_LINEAR_SLOP) unite(w->parent, r->a, r->b);
    }
    for (int k = 0; k < w->joint_count; k++) {
        const RbJoint *j = &w->joint[k];
        if (!j->alive || w->body[j->a].type != RB_DYNAMIC || w->body[j->b].type != RB_DYNAMIC) continue;
        unite(w->parent, j->a, j->b);
    }
    for (int i = 0; i < w->body_count; i++) w->island_min[i] = INFINITY;
    for (int i = 0; i < w->body_count; i++) {
        const RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        const int r = find_root(w->parent, i);
        w->island_min[r] = dmin(w->island_min[r], b->asleep ? INFINITY : b->sleep_time);
    }
    for (int i = 0; i < w->body_count; i++) {
        RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        const int r = find_root(w->parent, i);
        if (w->island_min[r] >= RB_SLEEP_TIME) {
            if (!b->asleep) {
                b->asleep = 1;
                b->vx = b->vy = b->w = 0.0;
            }
        } else if (b->asleep) {
            b->asleep = 0;
            b->sleep_time = 0.0;
        }
    }
}

/* ---- Step ---------------------------------------------------------------------------------- */

void rb_step(RbWorld *w)
{
    const int sub = w->substeps < 1 ? 1 : w->substeps > 64 ? 64 : w->substeps;
    const int iters = w->iterations < 1 ? 1 : w->iterations > 100 ? 100 : w->iterations;
    const double h = w->dt / sub;

    for (int i = 0; i < w->body_count; i++) {
        RbBody *b = &w->body[i];
        if (!b->alive) continue;
        b->px = b->x;
        b->py = b->y;
        b->pa = b->a;
    }
    if (w->drag.active) {
        if (w->drag.body >= 0 && w->drag.body < w->body_count && w->body[w->drag.body].alive)
            rb_wake(w, w->drag.body);
        else w->drag.active = 0;
    }

    for (int s = 0; s < sub; s++) {
        prepare_bodies(w, h);
        collide(w);
        for (int i = 0; i < w->body_count; i++) {
            RbBody *b = &w->body[i];
            if (b->ime == 0.0 || !b->alive) continue;
            b->vx += h * (w->gx + b->fx * b->im);
            b->vy += h * (w->gy + b->fy * b->im);
        }
        prepare_contacts(w, h); /* reads velocities before any warm start */
        prepare_joints(w, h);
        prepare_drag(w, h);
        warm_start_contacts(w);
        for (int it = 0; it < iters; it++) {
            solve_joints(w);
            solve_drag(w, h);
            solve_contacts(w);
        }
        break_joints(w, h);
        for (int it = 0; it < iters; it++) {
            solve_joints_pseudo(w);
            solve_contacts_pseudo(w);
        }
        for (int i = 0; i < w->body_count; i++) {
            RbBody *b = &w->body[i];
            if (b->ime == 0.0 || !b->alive) continue;
            b->x += h * (b->vx + b->pvx);
            b->y += h * (b->vy + b->pvy);
            b->a += h * (b->w + b->pw);
        }
    }

    for (int i = 0; i < w->body_count; i++) {
        RbBody *b = &w->body[i];
        if (!b->alive) continue;
        rb_update_pose(b);
    }
    update_sleep(w);

    /* Safety: a body that left the world or went non-finite is removed. */
    for (int i = 0; i < w->body_count; i++) {
        RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        const int bad = !isfinite(b->x) || !isfinite(b->y) || !isfinite(b->a) || !isfinite(b->vx) ||
                        !isfinite(b->vy) || !isfinite(b->w);
        if (bad || b->y < -100.0 || b->y > 1000.0 || fabs(b->x) > 1000.0) rb_remove_body(w, i);
    }
    w->sim_time += w->dt;
    w->steps++;
}

/* ---- Picking and dragging ------------------------------------------------------------------------ */

int rb_point_inside(const RbBody *b, double x, double y)
{
    for (int i = 0; i < b->n; i++)
        if (b->wnx[i] * (x - b->wx[i]) + b->wny[i] * (y - b->wy[i]) > 0.0) return 0;
    return 1;
}

int rb_pick(const RbWorld *w, double x, double y, double reach)
{
    int best = -1;
    double best_d = reach;
    for (int i = 0; i < w->body_count; i++) {
        const RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        if (rb_point_inside(b, x, y)) return i;
        /* distance outside the polygon: the largest edge distance is a lower
         * bound, exact in front of a face */
        double d = -INFINITY;
        for (int k = 0; k < b->n; k++) d = dmax(d, b->wnx[k] * (x - b->wx[k]) + b->wny[k] * (y - b->wy[k]));
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

void rb_drag_begin(RbWorld *w, int body, double x, double y)
{
    if (body < 0 || body >= w->body_count) return;
    const RbBody *b = &w->body[body];
    if (!b->alive || b->type != RB_DYNAMIC) return;
    RbDrag *d = &w->drag;
    d->active = 1;
    d->body = body;
    const double qx = x - b->x, qy = y - b->y;
    d->lx = b->c * qx + b->s * qy;
    d->ly = -b->s * qx + b->c * qy;
    d->tx = x;
    d->ty = y;
    d->px = d->py = 0.0;
    rb_wake(w, body);
}

void rb_drag_move(RbWorld *w, double x, double y)
{
    if (!w->drag.active || !isfinite(x) || !isfinite(y)) return;
    w->drag.tx = x;
    w->drag.ty = y;
}

void rb_drag_end(RbWorld *w) { w->drag.active = 0; }

/* ---- Cutting ------------------------------------------------------------------------------------------ */

static int piece_ok(const Mass2 *mp, const double *px, const double *py, int n)
{
    if (!(mp->area >= RB_CUT_MIN_AREA)) return 0;
    double perimeter = 0.0;
    for (int i = 0; i < n; i++) {
        const int k = (i + 1) % n;
        const double dx = px[k] - px[i], dy = py[k] - py[i];
        perimeter += sqrt(dx * dx + dy * dy);
    }
    return 2.0 * mp->area / perimeter >= RB_CUT_MIN_WIDTH;
}

/* One piece of body `o`: vertices in o's frame, its mass properties in that
 * frame, and its share of the mass. The piece moves exactly as that part of
 * o did: v + w x (c - c_o), the same w. */
static void make_piece(RbBody *p, const RbBody *o, const double *vx, const double *vy, int n, const Mass2 *mp,
                       double mass)
{
    *p = *o;
    set_shape(p, vx, vy, n, mp->cx, mp->cy);
    const double ox = o->c * mp->cx - o->s * mp->cy, oy = o->s * mp->cx + o->c * mp->cy;
    p->x = o->x + ox;
    p->y = o->y + oy;
    p->a = o->a;
    p->vx = o->vx - o->w * oy;
    p->vy = o->vy + o->w * ox;
    p->w = o->w;
    const double pc = cos(o->pa), ps = sin(o->pa);
    p->px = o->px + pc * mp->cx - ps * mp->cy;
    p->py = o->py + ps * mp->cx + pc * mp->cy;
    p->pa = o->pa;
    set_mass(p, mass, mp);
    p->asleep = 0;
    p->sleep_time = 0.0;
    p->fx = p->fy = 0.0;
    p->pvx = p->pvy = p->pw = 0.0;
    rb_update_pose(p);
}

int rb_cut(RbWorld *w, int i, double x0, double y0, double x1, double y1)
{
    if (i < 0 || i >= w->body_count) return -1;
    RbBody *b = &w->body[i];
    if (!b->alive || b->type != RB_DYNAMIC) return -1;
    double dx = x1 - x0, dy = y1 - y0;
    const double len = sqrt(dx * dx + dy * dy);
    if (!(len > 1e-9) || !isfinite(len)) return -1;
    dx /= len;
    dy /= len;
    rb_update_pose(b);
    /* the line in the body's frame */
    const double qx = x0 - b->x, qy = y0 - b->y;
    const double lpx = b->c * qx + b->s * qy, lpy = -b->s * qx + b->c * qy;
    const double ldx = b->c * dx + b->s * dy, ldy = -b->s * dx + b->c * dy;
    const double eps = 1e-9;
    double sd[RB_MAX_VERTS];
    int pos = 0, neg = 0;
    for (int k = 0; k < b->n; k++) {
        sd[k] = cross2(ldx, ldy, b->lx[k] - lpx, b->ly[k] - lpy); /* > 0: left of the line */
        if (sd[k] > eps) pos++;
        if (sd[k] < -eps) neg++;
    }
    if (!pos || !neg) return -1;

    double ax[2 * RB_MAX_VERTS], ay[2 * RB_MAX_VERTS], bx[2 * RB_MAX_VERTS], by[2 * RB_MAX_VERTS];
    int na = 0, nb = 0;
    for (int k = 0; k < b->n; k++) {
        const int kn = (k + 1) % b->n;
        if (sd[k] >= -eps) {
            ax[na] = b->lx[k];
            ay[na++] = b->ly[k];
        }
        if (sd[k] <= eps) {
            bx[nb] = b->lx[k];
            by[nb++] = b->ly[k];
        }
        if ((sd[k] > eps && sd[kn] < -eps) || (sd[k] < -eps && sd[kn] > eps)) {
            const double t = sd[k] / (sd[k] - sd[kn]);
            const double ix = b->lx[k] + t * (b->lx[kn] - b->lx[k]), iy = b->ly[k] + t * (b->ly[kn] - b->ly[k]);
            ax[na] = ix;
            ay[na++] = iy;
            bx[nb] = ix;
            by[nb++] = iy;
        }
    }
    na = clean_polygon(ax, ay, na);
    nb = clean_polygon(bx, by, nb);
    if (na < 3 || nb < 3 || na > RB_MAX_VERTS || nb > RB_MAX_VERTS) return -1;
    const Mass2 ma = poly_mass(ax, ay, na), mb = poly_mass(bx, by, nb);
    if (!piece_ok(&ma, ax, ay, na) || !piece_ok(&mb, bx, by, nb)) return -1;

    /* The larger piece's mass is rounded to the mass grid and the smaller one
     * gets the rest, which is exact on the grid: mA + mB == m. */
    const double m = b->m, total = ma.area + mb.area;
    double mA, mB;
    if (ma.area >= mb.area) {
        mA = quantize_mass(m * (ma.area / total));
        mB = m - mA;
    } else {
        mB = quantize_mass(m * (mb.area / total));
        mA = m - mB;
    }
    if (!(mA > 0.0) || !(mB > 0.0)) return -1;
    const int k = new_slot(w);
    if (k < 0) return -1;

    const RbBody old = *b;
    make_piece(&w->body[i], &old, ax, ay, na, &ma, mA);
    make_piece(&w->body[k], &old, bx, by, nb, &mb, mB);

    /* Joints go with the piece their anchor is on. */
    for (int q = 0; q < w->joint_count; q++) {
        RbJoint *j = &w->joint[q];
        if (!j->alive) continue;
        if (j->a == i) {
            if (cross2(ldx, ldy, j->lax - lpx, j->lay - lpy) >= 0.0) {
                j->lax -= ma.cx;
                j->lay -= ma.cy;
            } else {
                j->a = k;
                j->lax -= mb.cx;
                j->lay -= mb.cy;
            }
        }
        if (j->b == i) {
            if (cross2(ldx, ldy, j->lbx - lpx, j->lby - lpy) >= 0.0) {
                j->lbx -= ma.cx;
                j->lby -= ma.cy;
            } else {
                j->b = k;
                j->lbx -= mb.cx;
                j->lby -= mb.cy;
            }
        }
    }
    if (w->drag.active && w->drag.body == i) w->drag.active = 0;
    forget_contacts(w, i, 0);
    w->alive_count++;
    w->order_dirty = 1;
    return k;
}

/* Does the segment cross polygon b from side to side? Cyrus-Beck clipping:
 * it enters at te and leaves at tl, both strictly inside (0, 1). */
static int segment_crosses(const RbBody *b, double x0, double y0, double dx, double dy)
{
    double te = -INFINITY, tl = INFINITY;
    for (int i = 0; i < b->n; i++) {
        const double num = b->wnx[i] * (b->wx[i] - x0) + b->wny[i] * (b->wy[i] - y0);
        const double den = b->wnx[i] * dx + b->wny[i] * dy;
        if (fabs(den) < 1e-12) {
            if (num < 0.0) return 0; /* parallel and outside this edge */
            continue;
        }
        const double t = num / den;
        if (den < 0.0) te = dmax(te, t);
        else tl = dmin(tl, t);
    }
    return te < tl && te > 0.0 && tl < 1.0;
}

int rb_cut_segment(RbWorld *w, double x0, double y0, double x1, double y1, int max_cuts)
{
    const double dx = x1 - x0, dy = y1 - y0;
    if (!isfinite(dx) || !isfinite(dy) || dx * dx + dy * dy < 1e-12) return 0;
    int cuts = 0;
    const int count = w->body_count;
    for (int i = 0; i < count && cuts < max_cuts; i++) {
        const RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        if (!segment_crosses(b, x0, y0, dx, dy)) continue;
        if (rb_cut(w, i, x0, y0, x1, y1) >= 0) cuts++;
    }
    return cuts;
}

void rb_explode(RbWorld *w, double x, double y, double radius, double speed)
{
    if (!(radius > 0.0) || !isfinite(x) || !isfinite(y)) return;
    for (int i = 0; i < w->body_count; i++) {
        RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        double dx = b->x - x, dy = b->y - y;
        const double d = sqrt(dx * dx + dy * dy);
        if (d >= radius) continue;
        if (d > 1e-9) {
            dx /= d;
            dy /= d;
        } else {
            dx = 0.0;
            dy = 1.0;
        }
        const double dv = speed * (1.0 - d / radius);
        b->vx += dx * dv;
        b->vy += dy * dv;
        rb_wake(w, i);
    }
}

/* ---- Measurements ---------------------------------------------------------------------------------------- */

double rb_total_mass(const RbWorld *w)
{
    double m = 0.0;
    for (int i = 0; i < w->body_count; i++)
        if (w->body[i].alive && w->body[i].type == RB_DYNAMIC) m += w->body[i].m;
    return m;
}

void rb_momentum(const RbWorld *w, double *px, double *py)
{
    double x = 0.0, y = 0.0;
    for (int i = 0; i < w->body_count; i++) {
        const RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        x += b->m * b->vx;
        y += b->m * b->vy;
    }
    *px = x;
    *py = y;
}

double rb_angular_momentum(const RbWorld *w)
{
    double l = 0.0;
    for (int i = 0; i < w->body_count; i++) {
        const RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        l += b->I * b->w + b->m * cross2(b->x, b->y, b->vx, b->vy);
    }
    return l;
}

double rb_kinetic_energy(const RbWorld *w)
{
    double e = 0.0;
    for (int i = 0; i < w->body_count; i++) {
        const RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        e += 0.5 * b->m * (b->vx * b->vx + b->vy * b->vy) + 0.5 * b->I * b->w * b->w;
    }
    return e;
}

double rb_energy(const RbWorld *w)
{
    double e = rb_kinetic_energy(w);
    for (int i = 0; i < w->body_count; i++) {
        const RbBody *b = &w->body[i];
        if (!b->alive || b->type != RB_DYNAMIC) continue;
        e -= b->m * (w->gx * b->x + w->gy * b->y);
    }
    return e;
}

int rb_contact_points(const RbWorld *w)
{
    int n, p = 0;
    const RbArbiter *list = rb_arbiters(w, &n);
    for (int k = 0; k < n; k++) p += list[k].count;
    return p;
}

int rb_asleep_count(const RbWorld *w)
{
    int n = 0;
    for (int i = 0; i < w->body_count; i++)
        if (w->body[i].alive && w->body[i].type == RB_DYNAMIC && w->body[i].asleep) n++;
    return n;
}

int rb_dynamic_count(const RbWorld *w)
{
    int n = 0;
    for (int i = 0; i < w->body_count; i++)
        if (w->body[i].alive && w->body[i].type == RB_DYNAMIC) n++;
    return n;
}

double rb_max_overlap(const RbWorld *w)
{
    int n;
    double d = 0.0;
    const RbArbiter *list = rb_arbiters(w, &n);
    for (int k = 0; k < n; k++)
        for (int q = 0; q < list[k].count; q++) d = dmax(d, -list[k].c[q].sep);
    return d;
}
