/* optics.c: the ray tracer behind the optics demo. See optics.h for the model
 * (units, polarisation, how the medium is decided) and README.md for the
 * equations. Everything here is double precision: the checks ask for angles
 * to 0.001 degrees, and float would leave too little margin after several
 * surfaces. */
#include "optics.h"

#include <math.h>
#include <stddef.h>

#define TWO_PI (2.0 * OPT_PI)

/* A ray must travel at least this far (cm) before it can meet a surface.
 * Scenes are tens of centimetres across and doubles round at about 1e-14
 * of that, so 1e-9 is far above rounding noise and far below anything
 * visible. The surface a ray starts on is handled exactly instead (see
 * opt_nearest_hit), so this only guards against neighbouring surfaces. */
#define OPT_EPS 1e-9

/* How far past its ends a hit still counts as on an edge: a fraction of the
 * length for a straight edge, radians for an arc. Slightly generous, so a ray
 * through the exact corner where two edges meet hits one of them rather than
 * slipping through a rounding gap between them. */
#define OPT_EDGE_TOL 1e-12

/* ---- Small vector helpers -------------------------------------------------- */

static double cross2(double ax, double ay, double bx, double by) { return ax * by - ay * bx; }

/* ---- Building shapes -------------------------------------------------------- */

static void body_begin(OptBody *b)
{
    b->edge_count = 0;
    b->cauchy_a = OPT_CAUCHY_A;
    b->cauchy_b = OPT_CAUCHY_B;
    b->x = b->y = b->angle = 0.0;
    b->bound_r = 0.0;
}

static void add_line(OptBody *b, double xa, double ya, double xb, double yb)
{
    if (b->edge_count >= OPT_MAX_EDGES) return;
    OptEdge *e = &b->local[b->edge_count++];
    e->kind = OPT_EDGE_LINE;
    e->x0 = xa;
    e->y0 = ya;
    e->x1 = xb;
    e->y1 = yb;
    e->cx = e->cy = e->r = 0.0;
    e->a0 = e->sweep = 0.0;
}

static void add_arc(OptBody *b, double cx, double cy, double r, double a0, double sweep)
{
    if (b->edge_count >= OPT_MAX_EDGES) return;
    OptEdge *e = &b->local[b->edge_count++];
    e->kind = OPT_EDGE_ARC;
    e->cx = cx;
    e->cy = cy;
    e->r = r;
    e->a0 = a0;
    e->sweep = sweep;
    e->x0 = cx + r * cos(a0);
    e->y0 = cy + r * sin(a0);
    e->x1 = cx + r * cos(a0 + sweep);
    e->y1 = cy + r * sin(a0 + sweep);
}

/* Bounding radius about the local origin, then place at the origin. For an
 * arc, |centre| + r bounds the whole circle, which is enough for a cull. */
static void body_end(OptBody *b)
{
    double br = 0.0;
    for (int i = 0; i < b->edge_count; i++) {
        const OptEdge *e = &b->local[i];
        double d;
        if (e->kind == OPT_EDGE_LINE) {
            double da = hypot(e->x0, e->y0), db = hypot(e->x1, e->y1);
            d = da > db ? da : db;
        } else {
            d = hypot(e->cx, e->cy) + e->r;
        }
        if (d > br) br = d;
    }
    b->bound_r = br * (1.0 + 1e-9) + 1e-9;
    opt_body_place(b, 0.0, 0.0, 0.0);
}

int opt_body_polygon(OptBody *b, const double *xy, int n)
{
    if (!b || !xy || n < 3 || n > OPT_MAX_EDGES) return 0;
    double area2 = 0.0; /* twice the signed area: > 0 means anticlockwise */
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area2 += cross2(xy[2 * i], xy[2 * i + 1], xy[2 * j], xy[2 * j + 1]);
    }
    if (!(fabs(area2) > 0.0) || !isfinite(area2)) return 0;
    body_begin(b);
    for (int k = 0; k < n; k++) {
        /* Walk the corners backwards if they were given clockwise. */
        int i = area2 > 0.0 ? k : n - 1 - k;
        int j = area2 > 0.0 ? (k + 1) % n : (2 * n - 2 - k) % n;
        add_line(b, xy[2 * i], xy[2 * i + 1], xy[2 * j], xy[2 * j + 1]);
    }
    body_end(b);
    return 1;
}

int opt_body_circle(OptBody *b, double r)
{
    if (!b || !(r > 0.0)) return 0;
    body_begin(b);
    add_arc(b, 0.0, 0.0, r, 0.0, TWO_PI);
    body_end(b);
    return 1;
}

int opt_body_semicircle(OptBody *b, double r)
{
    if (!b || !(r > 0.0)) return 0;
    body_begin(b);
    /* Lower half, anticlockwise from (-r, 0) through (0, -r) to (r, 0) ... */
    add_arc(b, 0.0, 0.0, r, OPT_PI, OPT_PI);
    /* ... then back along the flat face; its outward normal points up. */
    add_line(b, r, 0.0, -r, 0.0);
    body_end(b);
    return 1;
}

/* Depth of a spherical face of radius r at height y; r = 0 is flat. */
static double sag(double r, double y)
{
    if (r <= 0.0) return 0.0;
    double q = r * r - y * y;
    return r - sqrt(q > 0.0 ? q : 0.0);
}

int opt_body_lens(OptBody *b, double ra, double rb, double d)
{
    if (!b || !(d > 0.0) || !(ra >= 0.0) || !(rb >= 0.0) || (ra == 0.0 && rb == 0.0)) return 0;
    /* The faces meet at the rim height y where the two sags add up to the
     * centre thickness. The sum grows with y, so bisect; first make sure it
     * reaches d before a curved face turns vertical (y = its radius). */
    double ymax = ra > 0.0 && rb > 0.0 ? (ra < rb ? ra : rb) : (ra > 0.0 ? ra : rb);
    if (sag(ra, ymax) + sag(rb, ymax) < d) return 0;
    double lo = 0.0, hi = ymax;
    for (int i = 0; i < 100; i++) {
        double mid = 0.5 * (lo + hi);
        if (sag(ra, mid) + sag(rb, mid) < d) lo = mid;
        else hi = mid;
    }
    double y = 0.5 * (lo + hi);
    double h = 0.5 * d;
    body_begin(b);
    /* Right face, upwards. */
    if (rb > 0.0) {
        double beta = asin(y / rb);
        add_arc(b, h - rb, 0.0, rb, -beta, 2.0 * beta);
    } else {
        add_line(b, h, -y, h, y);
    }
    /* Left face, downwards. */
    if (ra > 0.0) {
        double alpha = asin(y / ra);
        add_arc(b, -h + ra, 0.0, ra, OPT_PI - alpha, 2.0 * alpha);
    } else {
        add_line(b, -h, y, -h, -y);
    }
    body_end(b);
    return 1;
}

void opt_body_place(OptBody *b, double x, double y, double angle)
{
    double c = cos(angle), s = sin(angle);
    b->x = x;
    b->y = y;
    b->angle = angle;
    for (int i = 0; i < b->edge_count; i++) {
        const OptEdge *l = &b->local[i];
        OptEdge *w = &b->world[i];
        *w = *l;
        w->x0 = x + c * l->x0 - s * l->y0;
        w->y0 = y + s * l->x0 + c * l->y0;
        w->x1 = x + c * l->x1 - s * l->y1;
        w->y1 = y + s * l->x1 + c * l->y1;
        w->cx = x + c * l->cx - s * l->cy;
        w->cy = y + s * l->cx + c * l->cy;
        w->a0 = l->a0 + angle;
    }
}

double opt_index(const OptBody *b, double lambda_nm)
{
    double l = lambda_nm * 1e-3; /* micrometres */
    return b->cauchy_a + b->cauchy_b / (l * l);
}

/* ---- Intersections ---------------------------------------------------------- */

/* Ray o + t d against the segment a + u (b - a), u in [0, 1]. */
static int hit_line(const OptEdge *e, double ox, double oy, double dx, double dy, double *t_out)
{
    double ex = e->x1 - e->x0, ey = e->y1 - e->y0;
    double den = cross2(dx, dy, ex, ey);
    if (fabs(den) <= 1e-14 * sqrt(ex * ex + ey * ey)) return 0; /* parallel */
    double wx = e->x0 - ox, wy = e->y0 - oy;
    double t = cross2(wx, wy, ex, ey) / den;
    double u = cross2(wx, wy, dx, dy) / den;
    if (!(t > OPT_EPS) || u < -OPT_EDGE_TOL || u > 1.0 + OPT_EDGE_TOL) return 0;
    *t_out = t;
    return 1;
}

/* Is the point (on the arc's circle) inside the arc's angular range? */
static int arc_has_point(const OptEdge *e, double px, double py)
{
    double span = fabs(e->sweep);
    if (span >= TWO_PI - OPT_EDGE_TOL) return 1; /* full circle */
    double lo = e->sweep >= 0.0 ? e->a0 : e->a0 + e->sweep;
    double th = atan2(py - e->cy, px - e->cx);
    double k = th - lo;
    k -= TWO_PI * floor(k / TWO_PI); /* into [0, 2 pi) */
    return k <= span + OPT_EDGE_TOL || k >= TWO_PI - OPT_EDGE_TOL;
}

/* Ray against an arc. `same` = the ray starts on this arc. */
static int hit_arc(const OptEdge *e, double ox, double oy, double dx, double dy, int same,
                   double *t_out)
{
    double wx = ox - e->cx, wy = oy - e->cy;
    double b = wx * dx + wy * dy; /* |o + t d - c|^2 = r^2  ->  t^2 + 2 b t + c = 0 */
    if (same) {
        /* The start point is on the circle, so one root is t = 0 and the
         * other is exactly -2b. Taking it directly avoids deciding whether a
         * tiny computed root is the start point or a real hit. */
        double t = -2.0 * b;
        if (!(t > OPT_EPS)) return 0;
        if (!arc_has_point(e, ox + t * dx, oy + t * dy)) return 0;
        *t_out = t;
        return 1;
    }
    double c = wx * wx + wy * wy - e->r * e->r;
    double disc = b * b - c;
    if (!(disc >= 0.0)) return 0;
    double sq = sqrt(disc);
    /* The numerically stable pair of roots: q, then c / q. */
    double q = b >= 0.0 ? -(b + sq) : -(b - sq);
    if (q == 0.0) return 0; /* both roots at the origin */
    double ta = q, tb = c / q;
    if (ta > tb) {
        double tmp = ta;
        ta = tb;
        tb = tmp;
    }
    if (ta > OPT_EPS && arc_has_point(e, ox + ta * dx, oy + ta * dy)) {
        *t_out = ta;
        return 1;
    }
    if (tb > OPT_EPS && arc_has_point(e, ox + tb * dx, oy + tb * dy)) {
        *t_out = tb;
        return 1;
    }
    return 0;
}

/* Outward unit normal of an edge at a point on it. A line's is the right-hand
 * normal of its direction (boundaries run anticlockwise). An arc's is radial,
 * outwards for a convex arc (sweep > 0) and inwards for a concave one. */
static void edge_normal(const OptEdge *e, double px, double py, double *nx, double *ny)
{
    if (e->kind == OPT_EDGE_LINE) {
        double ex = e->x1 - e->x0, ey = e->y1 - e->y0;
        double len = sqrt(ex * ex + ey * ey);
        *nx = ey / len;
        *ny = -ex / len;
    } else {
        double sgn = e->sweep >= 0.0 ? 1.0 : -1.0;
        double vx = px - e->cx, vy = py - e->cy;
        double len = sqrt(vx * vx + vy * vy);
        *nx = sgn * vx / len;
        *ny = sgn * vy / len;
    }
}

/* Nearest hit on one body closer than *best_t. Returns the edge or -1. */
static int body_hit(const OptBody *b, double ox, double oy, double dx, double dy, int skip_edge,
                    double *best_t)
{
    /* Cull: the ray's line misses the bounding circle, or it lies behind,
     * or beyond the best hit so far. */
    double wx = b->x - ox, wy = b->y - oy;
    double tca = wx * dx + wy * dy;
    double d2 = wx * wx + wy * wy - tca * tca;
    double br = b->bound_r;
    if (d2 > br * br || tca < -br || tca - br > *best_t) return -1;
    int found = -1;
    for (int i = 0; i < b->edge_count; i++) {
        const OptEdge *e = &b->world[i];
        int same = i == skip_edge;
        double t;
        int ok;
        if (e->kind == OPT_EDGE_LINE) {
            if (same) continue; /* a straight line meets a ray only once */
            ok = hit_line(e, ox, oy, dx, dy, &t);
        } else {
            ok = hit_arc(e, ox, oy, dx, dy, same, &t);
        }
        if (ok && t < *best_t) {
            *best_t = t;
            found = i;
        }
    }
    return found;
}

int opt_nearest_hit(const OptScene *s, double ox, double oy, double dx, double dy, int skip_body,
                    int skip_edge, OptHit *hit)
{
    double best = INFINITY;
    int hb = -1, he = -1;
    for (int i = 0; i < s->body_count; i++) {
        int e = body_hit(&s->body[i], ox, oy, dx, dy, i == skip_body ? skip_edge : -1, &best);
        if (e >= 0) {
            hb = i;
            he = e;
        }
    }
    if (hb < 0) return 0;
    hit->t = best;
    hit->body = hb;
    hit->edge = he;
    edge_normal(&s->body[hb].world[he], ox + best * dx, oy + best * dy, &hit->nx, &hit->ny);
    return 1;
}

int opt_body_contains(const OptBody *b, double x, double y)
{
    /* Cast a ray and look at the first boundary it meets: if the ray leaves
     * the glass there, the start was inside. The direction (36 degrees) is
     * arbitrary but not along any axis, so it rarely runs through a corner. */
    const double dx = 0.80901699437494742, dy = 0.58778525229247313;
    double best = INFINITY;
    int e = body_hit(b, x, y, dx, dy, -1, &best);
    if (e < 0) return 0;
    double nx, ny;
    edge_normal(&b->world[e], x + best * dx, y + best * dy, &nx, &ny);
    return dx * nx + dy * ny > 0.0;
}

int opt_body_outline(const OptBody *b, double max_angle, double *xy, int max_points)
{
    int n = 0;
    if (!(max_angle > 1e-3)) max_angle = 1e-3;
    for (int i = 0; i < b->edge_count; i++) {
        const OptEdge *e = &b->world[i];
        int pieces = 1;
        if (e->kind == OPT_EDGE_ARC) {
            pieces = (int)ceil(fabs(e->sweep) / max_angle);
            if (pieces < 1) pieces = 1;
        }
        /* The start of each piece; the end is the next edge's start. */
        for (int k = 0; k < pieces && n < max_points; k++) {
            if (e->kind == OPT_EDGE_LINE) {
                xy[2 * n] = e->x0;
                xy[2 * n + 1] = e->y0;
            } else {
                double a = e->a0 + e->sweep * (double)k / (double)pieces;
                xy[2 * n] = e->cx + e->r * cos(a);
                xy[2 * n + 1] = e->cy + e->r * sin(a);
            }
            n++;
        }
    }
    return n;
}

/* ---- Fresnel ------------------------------------------------------------------ */

void opt_fresnel(double n1, double n2, double cos_i, OptFresnel *f)
{
    if (cos_i > 1.0) cos_i = 1.0;
    if (cos_i < 0.0) cos_i = 0.0;
    double eta = n1 / n2;
    double sin2_t = eta * eta * (1.0 - cos_i * cos_i); /* Snell: n1 sin i = n2 sin t */
    if (sin2_t > 1.0) {
        f->rs = f->rp = 1.0;
        f->ts = f->tp = 0.0;
        f->cos_t = 0.0;
        f->tir = 1;
        return;
    }
    double cos_t = sqrt(1.0 - sin2_t);
    /* s: field out of the plane; p: field in the plane. With
     * a = n1 cos i, b = n2 cos t (s) and c = n2 cos i, d = n1 cos t (p):
     *   r_s = (a - b) / (a + b),  R_s = r_s^2
     *   t_s = 2 a / (a + b),      T_s = (b / a) t_s^2 = 4ab / (a + b)^2
     * and the same with c, d for p, where cd = ab. T is written without the
     * division by a, so grazing incidence (a = 0) needs no special case. The
     * factor b / a is the change in beam width and wave impedance across the
     * surface; without it R + T would not be 1. */
    double a = n1 * cos_i, b = n2 * cos_t;
    double c = n2 * cos_i, d = n1 * cos_t;
    double ds = a + b, dp = c + d;
    f->cos_t = cos_t;
    f->tir = 0;
    if (!(ds > 0.0) || !(dp > 0.0)) {
        /* Grazing incidence onto equal indices: nothing to split. */
        f->rs = f->rp = 0.0;
        f->ts = f->tp = 1.0;
        return;
    }
    double rs = (a - b) / ds, rp = (c - d) / dp;
    f->rs = rs * rs;
    f->rp = rp * rp;
    f->ts = 4.0 * a * b / (ds * ds);
    f->tp = 4.0 * c * d / (dp * dp);
}

/* ---- The trace ------------------------------------------------------------------ */

typedef struct Pending {
    double x, y, dx, dy, is, ip;
    int    parent, depth, from_body, from_edge;
} Pending;

/* Distance along the ray to the scene box, or <= 0 if it starts outside and
 * points away. */
static double box_exit(const OptScene *s, double ox, double oy, double dx, double dy)
{
    double t = INFINITY;
    if (dx > 0.0) t = fmin(t, (s->box_x1 - ox) / dx);
    else if (dx < 0.0) t = fmin(t, (s->box_x0 - ox) / dx);
    if (dy > 0.0) t = fmin(t, (s->box_y1 - oy) / dy);
    else if (dy < 0.0) t = fmin(t, (s->box_y0 - oy) / dy);
    return t;
}

static void emit(OptSegment *out, int *n, const Pending *p, double lambda_nm, double xe, double ye,
                 int body, int edge)
{
    OptSegment *sg = &out[(*n)++];
    sg->x0 = p->x;
    sg->y0 = p->y;
    sg->x1 = xe;
    sg->y1 = ye;
    sg->is = p->is;
    sg->ip = p->ip;
    sg->lambda_nm = (float)lambda_nm;
    sg->parent = p->parent;
    sg->depth = (int16_t)p->depth;
    sg->end_body = (int8_t)body;
    sg->end_edge = (int8_t)edge;
}

int opt_trace(const OptScene *s, const OptRay *rays, int nrays, const OptConfig *cfg,
              OptSegment *out, OptStats *stats)
{
    OptStats local_stats;
    OptStats *st = stats ? stats : &local_stats;
    st->count = st->truncated = st->tir = 0;
    if (!s || !rays || !cfg || !out || nrays <= 0 || cfg->cap <= 0) return 0;

    int cap = cfg->cap;
    int max_depth = cfg->max_depth < 0 ? 0 : cfg->max_depth > OPT_MAX_DEPTH ? OPT_MAX_DEPTH
                                                                              : cfg->max_depth;
    double min_strength = cfg->min_strength > 0.0 ? cfg->min_strength : 0.0;
    int n = 0;

    for (int r = 0; r < nrays && n < cap; r++) {
        const OptRay *src = &rays[r];
        double len = sqrt(src->dx * src->dx + src->dy * src->dy);
        double i0 = src->is + src->ip;
        if (!(len > 0.0) || !isfinite(len) || !isfinite(src->x) || !isfinite(src->y) ||
            !(i0 > 0.0) || !isfinite(i0) || !isfinite(src->lambda_nm))
            continue;
        double cut = min_strength * i0;

        /* An equal share of the space still free (at least one segment). */
        int share = (cap - n) / (nrays - r);
        if (share < 1) share = 1;
        int tree_end = n + share > cap ? cap : n + share;

        /* Depth-first walk. Each step pops one ray and pushes at most two
         * children one level deeper, so the stack holds at most one waiting
         * sibling per level plus the pair just pushed: max_depth + 1. */
        Pending stack[OPT_MAX_DEPTH + 2];
        int sp = 0;
        Pending root = {src->x, src->y, src->dx / len, src->dy / len, src->is, src->ip, -1, 0, -1, -1};
        stack[sp++] = root;

        while (sp > 0) {
            if (n >= tree_end) {
                st->truncated = 1;
                break;
            }
            Pending p = stack[--sp];
            OptHit h;
            if (!opt_nearest_hit(s, p.x, p.y, p.dx, p.dy, p.from_body, p.from_edge, &h)) {
                double t = box_exit(s, p.x, p.y, p.dx, p.dy);
                if (t > 0.0 && isfinite(t))
                    emit(out, &n, &p, src->lambda_nm, p.x + t * p.dx, p.y + t * p.dy, -1, -1);
                continue;
            }
            double hx = p.x + h.t * p.dx, hy = p.y + h.t * p.dy;
            int self = n;
            emit(out, &n, &p, src->lambda_nm, hx, hy, h.body, h.edge);
            if (p.depth + 1 > max_depth) continue; /* met its last surface */

            /* Which side is glass: the outward normal faces the ray when the
             * ray is entering. N is the normal on the incoming side. */
            double nb = opt_index(&s->body[h.body], src->lambda_nm);
            double cos_o = p.dx * h.nx + p.dy * h.ny;
            double n1, n2, nx, ny;
            if (cos_o < 0.0) {
                n1 = 1.0;
                n2 = nb;
                nx = h.nx;
                ny = h.ny;
            } else {
                n1 = nb;
                n2 = 1.0;
                nx = -h.nx;
                ny = -h.ny;
            }
            double cos_i = fabs(cos_o);
            if (cos_i > 1.0) cos_i = 1.0;
            OptFresnel f;
            opt_fresnel(n1, n2, cos_i, &f);

            Pending child;
            child.x = hx;
            child.y = hy;
            child.parent = self;
            child.depth = p.depth + 1;
            child.from_body = h.body;
            child.from_edge = h.edge;

            /* Refracted: t = eta d + (eta cos i - cos t) N, the vector form
             * of Snell's law. Pushed first, so the reflected ray is walked
             * first; the order changes nothing but the output order. */
            if (!f.tir) {
                double eta = n1 / n2;
                double k = eta * cos_i - f.cos_t;
                double tx = eta * p.dx + k * nx, ty = eta * p.dy + k * ny;
                double tl = sqrt(tx * tx + ty * ty);
                child.is = p.is * f.ts;
                child.ip = p.ip * f.tp;
                if (tl > 0.0 && child.is + child.ip > cut && sp < OPT_MAX_DEPTH + 2) {
                    child.dx = tx / tl;
                    child.dy = ty / tl;
                    stack[sp++] = child;
                }
            } else {
                st->tir++;
            }

            /* Reflected: r = d + 2 cos i N. */
            {
                double rx = p.dx + 2.0 * cos_i * nx, ry = p.dy + 2.0 * cos_i * ny;
                double rl = sqrt(rx * rx + ry * ry);
                child.is = p.is * f.rs;
                child.ip = p.ip * f.rp;
                if (rl > 0.0 && child.is + child.ip > cut && sp < OPT_MAX_DEPTH + 2) {
                    child.dx = rx / rl;
                    child.dy = ry / rl;
                    stack[sp++] = child;
                }
            }
        }
    }
    st->count = n;
    return n;
}
