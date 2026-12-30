/* blob.c: pressure soft bodies on the circle engine. See blob.h. */
#include "blob.h"

#include <math.h>
#include <string.h>

#define SB_PI 3.14159265358979323846

static int slot_of(PeId id) { return (int)(id & 0xFFFFu); }

/* Engine substep length, as pe_step uses it (it clamps substeps to 1..16). */
static float substep(const PeWorld *w)
{
    int n = w->substeps < 1 ? 1 : w->substeps > 16 ? 16 : w->substeps;
    return PE_DT / (float)n;
}

void sb_reset(SbSoft *s, PeWorld *w, float friction)
{
    s->blobCount = 0;
    s->nodeCount = 0;
    s->mass = 0.0f;
    s->hertz = 0.0f;
    s->stiffnessStale = 0;
    memset(s->blob, 0, sizeof s->blob);
    memset(s->node, 0, sizeof s->node);
    memset(s->link, 0, sizeof s->link);
    memset(s->toolX, 0, sizeof s->toolX);
    memset(s->toolY, 0, sizeof s->toolY);
    memset(s->gasX, 0, sizeof s->gasX);
    memset(s->gasY, 0, sizeof s->gasY);
    memset(s->extraX, 0, sizeof s->extraX);
    memset(s->extraY, 0, sizeof s->extraY);
    memset(s->blobOf, 0, sizeof s->blobOf);
    for (int i = 0; i < PE_MAX_BODIES; i++) s->nodeOf[i] = -1;
    /* The gas presses skin circles into walls every step; a wall that bounced
     * them back would make resting blobs buzz. The walls use material 0. */
    w->materials[0].restitution = 0.0f;
    s->material = pe_add_material(w, (PeMaterial){.friction = friction, .restitution = 0.0f, .density = SB_DENSITY});
    if (s->material < 0) s->material = 0;
}

float sb_rest_edge(float R0, int n) { return (float)(2.0 * R0 * sin(SB_PI / n)); }

float sb_rest_area(float R0, int n) { return (float)(0.5 * n * (double)R0 * R0 * sin(2.0 * SB_PI / n)); }

int sb_ring_size(float R0)
{
    int n = (int)floor(2.0 * SB_PI * R0 / SB_EDGE + 0.5);
    if (n > SB_MAX_RING) n = SB_MAX_RING;
    /* Neighbours must not overlap at rest: L0 >= 2 r. */
    while (n > SB_MIN_NODES && sb_rest_edge(R0, n) < 2.0f * SB_RADIUS) n--;
    if (n < SB_MIN_NODES) n = SB_MIN_NODES;
    return n;
}

float sb_equilibrium_edge(int n, float L0, float nRT, float k)
{
    if (!(k > 0.0f) || n < 3) return L0;
    double l0 = L0, d = l0 * l0 + 8.0 * (double)nRT / ((double)n * k);
    return (float)(0.5 * (l0 + sqrt(d > 0.0 ? d : 0.0)));
}

double sb_equilibrium_area(int n, float L0, float nRT, float k)
{
    double L = sb_equilibrium_edge(n, L0, nRT, k);
    double R = L / (2.0 * sin(SB_PI / n));
    return 0.5 * n * R * R * sin(2.0 * SB_PI / n);
}

/* Engine spring frequency for stiffness k between two circles of mass m. The
 * engine makes a spring of frequency f stiff by mu (2 pi f)^2, mu the pair's
 * reduced mass (m / 2 here), in engine time; real time runs SB_SLOW times slower. */
static float spring_hertz(float k, float m)
{
    if (!(m > 0.0f) || !(k > 0.0f)) return 0.0f;
    double omega = sqrt((double)k / (0.5 * m));
    return (float)(omega / (2.0 * SB_PI) / SB_SLOW);
}

static PeId add_spring(SbSoft *s, PeWorld *w, PeId a, PeId b, float L0)
{
    PeLinkDef d = {.a = a, .b = b, .length = L0, .kind = PE_LINK_SPRING, .hertz = s->hertz,
                   .damping = SB_LINK_DAMPING, .breakForce = 0.0f};
    return pe_add_link(w, &d);
}

int sb_add_blob(SbSoft *s, PeWorld *w, float cx, float cy, float R0, int n, float vx, float vy, float colour)
{
    if (n <= 0) n = sb_ring_size(R0);
    if (n < 3 || n > SB_MAX_RING || s->blobCount >= SB_MAX_BLOBS || s->nodeCount + n > SB_MAX_NODES) return -1;
    SbBlob *b = &s->blob[s->blobCount];
    memset(b, 0, sizeof *b);
    b->first = s->nodeCount;
    b->count = n;
    b->R0 = R0;
    b->L0 = sb_rest_edge(R0, n);
    b->A0 = sb_rest_area(R0, n);
    b->gas = 1.0f;
    b->nRT = s->pressure * b->A0;
    b->colour = colour;
    b->tear = -1;

    /* Spawn at the free equilibrium, so a blob starts neither flat nor bursting. */
    const float L = sb_equilibrium_edge(n, b->L0, b->nRT, s->stiffness);
    const double R = L / (2.0 * sin(SB_PI / n));
    for (int i = 0; i < n; i++) {
        const double a = 2.0 * SB_PI * i / n;
        PeBodyDef d = pe_body_def(cx + (float)(R * cos(a)), cy + (float)(R * sin(a)), SB_RADIUS);
        d.vx = SB_V_TO_ENGINE(vx);
        d.vy = SB_V_TO_ENGINE(vy);
        d.material = (uint8_t)s->material;
        PeId id = pe_spawn(w, &d);
        if (!id) {
            for (int k = 0; k < i; k++) pe_destroy(w, s->node[b->first + k]);
            return -1;
        }
        s->node[b->first + i] = id;
        s->blobOf[slot_of(id)] = (int16_t)(s->blobCount + 1);
        s->nodeOf[slot_of(id)] = (int16_t)(b->first + i);
    }
    if (!(s->mass > 0.0f)) s->mass = pe_mass(w, s->node[b->first]);
    s->hertz = spring_hertz(s->stiffness, s->mass);
    for (int i = 0; i < n; i++)
        s->link[b->first + i] = add_spring(s, w, s->node[b->first + i], s->node[b->first + (i + 1) % n], b->L0);
    s->nodeCount += n;
    return s->blobCount++;
}

void sb_apply_stiffness(SbSoft *s, PeWorld *w)
{
    s->stiffnessStale = 0;
    s->hertz = spring_hertz(s->stiffness, s->mass);
    /* Remove every skin link, then add them back in the same order: the engine
     * gives each the lowest free slot, so the solver's order stays the same. */
    for (int i = 0; i < s->nodeCount; i++)
        if (s->link[i]) pe_remove_link(w, s->link[i]);
    for (int k = 0; k < s->blobCount; k++) {
        const SbBlob *b = &s->blob[k];
        for (int i = 0; i < b->count; i++) {
            int e = b->first + i;
            if (s->link[e]) s->link[e] = add_spring(s, w, s->node[e], s->node[b->first + (i + 1) % b->count], b->L0);
        }
    }
}

/* ---- Shapes ----------------------------------------------------------------------- */

/* Shoelace area of blob b's centres, counter-clockwise positive, in double:
 * relative to the first centre, so large coordinates lose nothing. */
static double ring_area(const SbSoft *s, const PeWorld *w, const SbBlob *b)
{
    const PeBody *o = &w->body[slot_of(s->node[b->first])];
    double sum = 0.0;
    for (int i = 0; i < b->count; i++) {
        const PeBody *p = &w->body[slot_of(s->node[b->first + i])];
        const PeBody *q = &w->body[slot_of(s->node[b->first + (i + 1) % b->count])];
        double px = (double)p->x - o->x, py = (double)p->y - o->y;
        double qx = (double)q->x - o->x, qy = (double)q->y - o->y;
        sum += px * qy - qx * py;
    }
    return 0.5 * sum;
}

static double gas_area(const SbBlob *b, double area)
{
    double least = SB_MIN_AREA * (double)b->A0;
    return area > least ? area : least;
}

void sb_update_shapes(SbSoft *s, const PeWorld *w)
{
    for (int k = 0; k < s->blobCount; k++) {
        SbBlob *b = &s->blob[k];
        double sx = 0.0, sy = 0.0, edges = 0.0, most = 0.0;
        int live = 0;
        for (int i = 0; i < b->count; i++) {
            const int e = b->first + i;
            const PeBody *p = &w->body[slot_of(s->node[e])];
            sx += p->x;
            sy += p->y;
            if (!s->link[e]) continue;
            const PeBody *q = &w->body[slot_of(s->node[b->first + (i + 1) % b->count])];
            double dx = (double)q->x - p->x, dy = (double)q->y - p->y, L = sqrt(dx * dx + dy * dy);
            edges += L;
            if (L > most) most = L;
            live++;
        }
        b->cx = (float)(sx / b->count);
        b->cy = (float)(sy / b->count);
        b->meanEdge = live ? (float)(edges / live) : 0.0f;
        b->maxStretch = b->L0 > 0.0f ? (float)(most / b->L0) : 0.0f;
        if (b->popped) {
            b->area = 0.0f;
            b->pressure = 0.0f;
            b->nRT = 0.0f;
        } else {
            double area = ring_area(s, w, b);
            b->area = (float)area;
            b->pressure = (float)(b->nRT / gas_area(b, area));
        }
    }
}

/* ---- Stepping --------------------------------------------------------------------- */

/* Gas, damping and tool impulses of blob b, applied to the engine. */
static void push_blob(SbSoft *s, PeWorld *w, SbBlob *b)
{
    const int n = b->count;
    const double m = s->mass;

    /* Gas: F_i = P/2 * rot(p_{i+1} - p_{i-1}), rot(x, y) = (y, -x). This is the
     * edge force P L n shared by both ends, summed over the two edges at i. In
     * double, the differences of float coordinates are exact, so the forces of a
     * ring sum to zero to rounding of one product each. */
    double P = 0.0;
    if (!b->popped) {
        b->nRT = s->pressure * b->A0 * b->gas;
        double area = ring_area(s, w, b);
        b->area = (float)area;
        P = b->nRT / gas_area(b, area);
        b->pressure = (float)P;
    }
    for (int i = 0; i < n; i++) {
        const int e = b->first + i;
        if (P > 0.0) {
            const PeBody *nx = &w->body[slot_of(s->node[b->first + (i + 1) % n])];
            const PeBody *pv = &w->body[slot_of(s->node[b->first + (i + n - 1) % n])];
            s->gasX[e] = (float)(0.5 * P * ((double)nx->y - pv->y));
            s->gasY[e] = (float)(0.5 * P * ((double)pv->x - nx->x));
        } else {
            s->gasX[e] = s->gasY[e] = 0.0f;
        }
    }

    /* Damping of the motion relative to the rigid motion: velocity of the centre
     * of mass, and the rotation rate that carries the angular momentum (all
     * masses equal). Engine velocities; the factor is per real step. */
    double vx = 0.0, vy = 0.0, cx = 0.0, cy = 0.0;
    for (int i = 0; i < n; i++) {
        const PeBody *p = &w->body[slot_of(s->node[b->first + i])];
        vx += p->vx;
        vy += p->vy;
        cx += p->x;
        cy += p->y;
    }
    vx /= n;
    vy /= n;
    cx /= n;
    cy /= n;
    double ang = 0.0, inertia = 0.0;
    for (int i = 0; i < n; i++) {
        const PeBody *p = &w->body[slot_of(s->node[b->first + i])];
        double qx = p->x - cx, qy = p->y - cy, ux = p->vx - vx, uy = p->vy - vy;
        ang += qx * uy - qy * ux;
        inertia += qx * qx + qy * qy;
    }
    const double omega = inertia > 0.0 ? ang / inertia : 0.0;
    const double cut = s->damping > 0.0f ? 1.0 - exp(-(double)s->damping * SB_DT) : 0.0;

    for (int i = 0; i < n; i++) {
        const int e = b->first + i;
        const PeId id = s->node[e];
        const PeBody *p = &w->body[slot_of(id)];
        double qx = p->x - cx, qy = p->y - cy;
        double ux = p->vx - vx + omega * qy, uy = p->vy - vy - omega * qx; /* minus the rigid part */
        double jdx = -cut * m * ux, jdy = -cut * m * uy;           /* engine impulse */
        /* Real-force equivalents, for the measured pressure: impulse / SB_KICK. */
        s->extraX[e] = s->toolX[e] + (float)(jdx / SB_KICK);
        s->extraY[e] = s->toolY[e] + (float)(jdy / SB_KICK);
        double jx = ((double)s->gasX[e] + s->toolX[e]) * SB_KICK + jdx;
        double jy = ((double)s->gasY[e] + s->toolY[e]) * SB_KICK + jdy;
        pe_apply_impulse(w, id, (float)jx, (float)jy);
        s->toolX[e] = s->toolY[e] = 0.0f;
    }
}

void sb_step(SbSoft *s, PeWorld *w)
{
    if (s->stiffnessStale) sb_apply_stiffness(s, w);
    for (int k = 0; k < s->blobCount; k++) push_blob(s, w, &s->blob[k]);
    pe_step(w);
    sb_measure(s, w);
    if (!s->burst) return;
    for (int k = 0; k < s->blobCount; k++)
        if (!s->blob[k].popped && s->blob[k].maxStretch > SB_BURST) sb_pop(s, w, k, -1);
}

/* ---- Measured pressure (virial) ------------------------------------------------------ */

static double vir[SB_MAX_BLOBS];

void sb_measure(SbSoft *s, const PeWorld *w)
{
    sb_update_shapes(s, w);
    const double h = substep(w);
    for (int k = 0; k < s->blobCount; k++) vir[k] = 0.0;

    /* Springs: the elastic force k (L - L0), positive when stretched, pulls the
     * pair together, so the pair contributes -k (L - L0) L (engine force: the
     * real one / SB_SLOW^2). The engine's soft spring reaches exactly this force
     * at rest. Its damping part is left out: read at the end of a step it is
     * biased by the small in-step swing that the once-per-step gas impulse
     * causes (0.7% of the tension in the squeeze test when it was included),
     * and over time a damping force adds nothing to the virial, since
     * c (dL/dt) L = (c/2) d(L^2)/dt averages to zero. */
    const double kEngine = (double)s->stiffness / ((double)SB_SLOW * SB_SLOW);
    for (int k = 0; k < s->blobCount; k++) {
        const SbBlob *b = &s->blob[k];
        if (b->popped) continue;
        for (int i = 0; i < b->count; i++) {
            if (!s->link[b->first + i]) continue;
            const PeBody *A = &w->body[slot_of(s->node[b->first + i])];
            const PeBody *B = &w->body[slot_of(s->node[b->first + (i + 1) % b->count])];
            double dx = (double)B->x - A->x, dy = (double)B->y - A->y, L = sqrt(dx * dx + dy * dy);
            vir[k] -= kEngine * (L - b->L0) * L;
        }
    }

    /* Contacts: the normal impulse over the whole step, and the tangential
     * impulse of the last substep, act on b along (n, t) and on a the other way. */
    for (int c = 0; c < w->contactCount; c++) {
        const PeContact *ct = &w->contact[c];
        const int kb = s->blobOf[ct->b] - 1;
        const int ka = ct->a < PE_MAX_BODIES ? s->blobOf[ct->a] - 1 : -1;
        if (kb < 0 && ka < 0) continue;
        const double fn = (double)ct->total / PE_DT, ft = (double)ct->jt / h;
        const double fx = fn * ct->nx - ft * ct->ny, fy = fn * ct->ny + ft * ct->nx;
        if (kb >= 0 && !s->blob[kb].popped) {
            const PeBody *B = &w->body[ct->b];
            vir[kb] += ((double)B->x - s->blob[kb].cx) * fx + ((double)B->y - s->blob[kb].cy) * fy;
        }
        if (ka >= 0 && !s->blob[ka].popped) {
            const PeBody *A = &w->body[ct->a];
            vir[ka] -= ((double)A->x - s->blob[ka].cx) * fx + ((double)A->y - s->blob[ka].cy) * fy;
        }
    }

    /* Tools and damping (real newtons; engine force is F / SB_SLOW^2), and the
     * kinetic term. Gravity adds nothing: equal masses about their centre. */
    for (int k = 0; k < s->blobCount; k++) {
        SbBlob *b = &s->blob[k];
        if (b->popped) {
            b->gauge = 0.0f;
            continue;
        }
        double vx = 0.0, vy = 0.0;
        for (int i = 0; i < b->count; i++) {
            const PeBody *p = &w->body[slot_of(s->node[b->first + i])];
            vx += p->vx;
            vy += p->vy;
        }
        vx /= b->count;
        vy /= b->count;
        const double toEngine = 1.0 / ((double)SB_SLOW * SB_SLOW);
        double kin = 0.0;
        for (int i = 0; i < b->count; i++) {
            const int e = b->first + i;
            const PeBody *p = &w->body[slot_of(s->node[e])];
            double qx = (double)p->x - b->cx, qy = (double)p->y - b->cy;
            vir[k] += (qx * s->extraX[e] + qy * s->extraY[e]) * toEngine;
            double ux = p->vx - vx, uy = p->vy - vy;
            kin += s->mass * (ux * ux + uy * uy);
        }
        /* 2 P A = -(virial of the other forces) - sum m u^2, engine units; real
         * pressure is SB_SLOW^2 times the engine one. */
        double pe = -(vir[k] + kin) / (2.0 * gas_area(b, b->area));
        b->gauge = (float)(pe * SB_SLOW * SB_SLOW);
    }
}

/* ---- Popping, momentum, topology ------------------------------------------------------ */

int sb_pop(SbSoft *s, PeWorld *w, int k, int edge)
{
    if (k < 0 || k >= s->blobCount) return 0;
    SbBlob *b = &s->blob[k];
    if (b->popped) return 0;
    if (edge < 0 || edge >= b->count) {
        double most = -1.0;
        edge = 0;
        for (int i = 0; i < b->count; i++) {
            const PeBody *p = &w->body[slot_of(s->node[b->first + i])];
            const PeBody *q = &w->body[slot_of(s->node[b->first + (i + 1) % b->count])];
            double dx = (double)q->x - p->x, dy = (double)q->y - p->y, L2 = dx * dx + dy * dy;
            if (L2 > most) {
                most = L2;
                edge = i;
            }
        }
    }
    const int e = b->first + edge;
    if (s->link[e]) pe_remove_link(w, s->link[e]);
    s->link[e] = 0;
    b->popped = 1;
    b->tear = edge;
    b->nRT = 0.0f;
    b->pressure = 0.0f;
    b->area = 0.0f;
    b->gauge = 0.0f;
    return 1;
}

void sb_momentum(const SbSoft *s, const PeWorld *w, double *px, double *py)
{
    *px = *py = 0.0;
    for (int i = 0; i < s->nodeCount; i++) {
        const PeBody *p = pe_get(w, s->node[i]);
        if (!p) continue;
        double m = pe_mass(w, s->node[i]);
        *px += m * p->vx;
        *py += m * p->vy;
    }
}

static double cross3(double ax, double ay, double bx, double by, double cx, double cy)
{
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

/* 1 if segments p1p2 and p3p4 cross at a point inside both. */
static int segments_cross(double x1, double y1, double x2, double y2, double x3, double y3, double x4, double y4)
{
    double d1 = cross3(x3, y3, x4, y4, x1, y1), d2 = cross3(x3, y3, x4, y4, x2, y2);
    double d3 = cross3(x1, y1, x2, y2, x3, y3), d4 = cross3(x1, y1, x2, y2, x4, y4);
    return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}

static int inside_ring(const SbSoft *s, const PeWorld *w, const SbBlob *b, double x, double y)
{
    int in = 0;
    for (int i = 0, j = b->count - 1; i < b->count; j = i++) {
        const PeBody *p = &w->body[slot_of(s->node[b->first + i])];
        const PeBody *q = &w->body[slot_of(s->node[b->first + j])];
        if ((p->y > y) != (q->y > y) &&
            x < (double)q->x + ((double)p->x - q->x) * (y - q->y) / ((double)p->y - q->y))
            in = !in;
    }
    return in;
}

SbTopology sb_topology(const SbSoft *s, const PeWorld *w)
{
    SbTopology t = {0, 0, 0};
    for (int k = 0; k < s->blobCount; k++) {
        const SbBlob *b = &s->blob[k];
        if (b->popped) continue;
        const int n = b->count;
        if (!(ring_area(s, w, b) > 0.0)) t.inverted++;
        float x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
        for (int i = 0; i < n; i++) {
            const PeBody *p = &w->body[slot_of(s->node[b->first + i])];
            x0 = fminf(x0, p->x);
            y0 = fminf(y0, p->y);
            x1 = fmaxf(x1, p->x);
            y1 = fmaxf(y1, p->y);
        }
        for (int i = 0; i < n; i++) {
            const PeBody *a0 = &w->body[slot_of(s->node[b->first + i])];
            const PeBody *a1 = &w->body[slot_of(s->node[b->first + (i + 1) % n])];
            for (int j = i + 2; j < n; j++) {
                if (i == 0 && j == n - 1) continue; /* neighbours through the closing edge */
                const PeBody *b0 = &w->body[slot_of(s->node[b->first + j])];
                const PeBody *b1 = &w->body[slot_of(s->node[b->first + (j + 1) % n])];
                if (segments_cross(a0->x, a0->y, a1->x, a1->y, b0->x, b0->y, b1->x, b1->y)) t.crossings++;
            }
        }
        for (int sl = 0; sl < w->slotCount; sl++) {
            if (s->blobOf[sl] == k + 1 || !pe_id_at(w, sl)) continue;
            const PeBody *p = &w->body[sl];
            if (p->x < x0 || p->x > x1 || p->y < y0 || p->y > y1) continue;
            if (inside_ring(s, w, b, p->x, p->y)) t.intruders++;
        }
    }
    return t;
}

int sb_blob_at(const SbSoft *s, const PeWorld *w, float x, float y)
{
    for (int k = 0; k < s->blobCount; k++) {
        const SbBlob *b = &s->blob[k];
        if (!b->popped && inside_ring(s, w, b, x, y)) return k;
    }
    return -1;
}
