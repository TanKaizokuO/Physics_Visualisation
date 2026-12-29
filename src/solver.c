/* Contact and link solver: substepped sequential impulses with warm starting.
 *
 * Each substep integrates velocities, solves them, moves the bodies, removes
 * overlap by moving positions directly, then solves velocities again. Overlap
 * never turns into velocity, so deep piles don't jitter. Pushing through impulses
 * instead was tried: soft pushes let piles sag, stiff ones made them buzz.
 * Restitution is applied once at the end of the step. */
#include "internal.h"

#include <math.h>

#define SLOP 0.001f          /* overlap that is left alone, keeps contacts alive */
#define FIX_RATE 0.3f        /* share of the overlap removed per substep */
#define FIX_SPEED 3.0f       /* fastest overlap correction, m/s */
#define BOUNCE_TIME 0.1f     /* impacts slower than gravity adds in this time don't
                              * bounce (about 1 m/s on Earth), so piles come to rest */

/* Implicit spring-damper as solver coefficients: stable at any stiffness. */
typedef struct Soft {
    float bias, mass, impulse;
} Soft;

static Soft make_soft(float hertz, float damping, float h)
{
    if (hertz <= 0) return (Soft){0, 1, 0};
    float omega = 2 * PE_PI * hertz;
    float a1 = 2 * damping + h * omega, a2 = h * omega * a1, a3 = 1 / (1 + a2);
    return (Soft){omega / a1, a2 * a3, a3};
}

/* ---- contacts ---- */

static void warm_start_contacts(PeWorld *w)
{
    PeBody *body = w->body;
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        PeBody *A = &body[c->a], *B = &body[c->b];
        float px = c->jn * c->nx - c->jt * c->ny, py = c->jn * c->ny + c->jt * c->nx;
        A->vx -= px * A->invMass;
        A->vy -= py * A->invMass;
        A->spin -= A->radius * c->jt * A->invInertia;
        B->vx += px * B->invMass;
        B->vy += py * B->invMass;
        B->spin -= B->radius * c->jt * B->invInertia;
    }
}

/* `weight` is 1 on the last pass of a substep, to add up the step's impulse. */
static void solve_contacts(PeWorld *w, float invH, float weight)
{
    PeBody *body = w->body;
    int count = w->contactCount;
    for (int i = 0; i < count; i++) {
        PeContact *c = &w->contact[i];
        PeBody *A = &body[c->a], *B = &body[c->b];
        float nx = c->nx, ny = c->ny;
        float dvx = B->vx - A->vx, dvy = B->vy - A->vy;

        /* Friction uses the normal impulse so far. With circles it can't change
         * the normal velocity, so both parts share one velocity read. */
        float vt = dvy * nx - dvx * ny - A->radius * A->spin - B->radius * B->spin -
                   c->surface;
        float limit = c->friction * c->jn;
        float jt = pe_maxf(-limit, pe_minf(c->jt - c->tangentMass * vt, limit));
        float dt = jt - c->jt;
        c->jt = jt;

        float gap = (B->x - A->x) * nx + (B->y - A->y) * ny + c->k;
        float bias = pe_maxf(gap, 0) * invH; /* may close a gap this substep, but no more */
        float vn = dvx * nx + dvy * ny;
        float jn = c->jn - c->normalMass * (vn + bias);
        jn = pe_maxf(jn, 0);
        float dn = jn - c->jn;
        c->jn = jn;
        c->total += weight * jn;

        float px = dn * nx - dt * ny, py = dn * ny + dt * nx;
        A->vx -= px * A->invMass;
        A->vy -= py * A->invMass;
        A->spin -= A->radius * dt * A->invInertia;
        B->vx += px * B->invMass;
        B->vy += py * B->invMass;
        B->spin -= B->radius * dt * B->invInertia;
    }
}

static void fix_overlap(PeWorld *w, float h)
{
    PeBody *body = w->body;
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        PeBody *A = &body[c->a], *B = &body[c->b];
        float overlap = -((B->x - A->x) * c->nx + (B->y - A->y) * c->ny + c->k) - SLOP;
        if (overlap <= 0) continue;
        float p = pe_minf(FIX_RATE * overlap, FIX_SPEED * h) * c->normalMass;
        A->x -= p * c->nx * A->invMass;
        A->y -= p * c->ny * A->invMass;
        B->x += p * c->nx * B->invMass;
        B->y += p * c->ny * B->invMass;
    }
}

static float restitution(const PeWorld *w, const PeContact *c)
{
    return pe_maxf(w->materials[w->material[c->a]].restitution,
                   w->materials[w->material[c->b]].restitution);
}

static void report_hit(PeWorld *w, const PeContact *c)
{
    if (w->hitCount == PE_MAX_HITS) return;
    const PeBody *B = &w->body[c->b];
    bool fixed = c->a >= PE_MAX_BODIES;
    w->hit[w->hitCount++] = (PeHit){
        .a = fixed ? 0 : pe_id_at(w, c->a),
        .b = pe_id_at(w, c->b),
        .staticSlot = fixed ? c->a : -1,
        .x = B->x - B->radius * c->nx,
        .y = B->y - B->radius * c->ny,
        .speed = -c->approach,
    };
}

/* Every contact that took load during the step is solved together, so that it
 * leaves at -e times the speed it came in with. Doing this against the speeds at
 * the start of the step is what conserves energy at e = 1: the work done by each
 * impulse is proportional to (speed in + speed out), which is then zero. It needs
 * the contacts to agree with each other, hence several passes when e is high. */
static void bounce(PeWorld *w)
{
    float slowest = BOUNCE_TIME * hypotf(w->gravityX, w->gravityY), top = 0;
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        if (c->total == 0 || c->approach >= 0) continue;
        if (c->approach <= -w->hitSpeed) report_hit(w, c);
        if (c->approach < -slowest) top = pe_maxf(top, restitution(w, c));
    }
    if (top <= 0) return;

    int passes = 1 + (int)ceilf(7 * pe_minf(top, 1));
    for (int pass = 0; pass < passes; pass++) {
        for (int i = 0; i < w->contactCount; i++) {
            PeContact *c = &w->contact[i];
            if (c->total == 0) continue;
            PeBody *A = &w->body[c->a], *B = &w->body[c->b];
            float out = 0;
            if (slowest == 0 || c->approach < -slowest) out = -restitution(w, c) * c->approach;
            float vn = (B->vx - A->vx) * c->nx + (B->vy - A->vy) * c->ny;
            float total = pe_maxf(c->total - c->normalMass * (vn - out), 0);
            float dn = total - c->total;
            c->total = total;
            A->vx -= dn * c->nx * A->invMass;
            A->vy -= dn * c->ny * A->invMass;
            B->vx += dn * c->nx * B->invMass;
            B->vy += dn * c->ny * B->invMass;
        }
    }
}

/* ---- links ---- */

static void prepare_links(PeWorld *w)
{
    for (int i = 0; i < w->linkSlots; i++) {
        PeLink *l = &w->link[i];
        float im = w->body[l->a].invMass + w->body[l->b].invMass;
        l->mass = l->active && im > 0 ? 1 / im : 0;
        l->peak = 0;
    }
}

static void solve_links(PeWorld *w, float h, bool warm)
{
    for (int i = 0; i < w->linkSlots; i++) {
        PeLink *l = &w->link[i];
        if (l->mass == 0) continue;
        PeBody *A = &w->body[l->a], *B = &w->body[l->b];
        float dx = B->x - A->x - l->ox, dy = B->y - A->y - l->oy;
        float len = sqrtf(dx * dx + dy * dy);
        if (len < 1e-6f) continue;
        float ux = dx / len, uy = dy / len, dj = l->j;
        if (!warm) {
            float c = len - l->length;
            float v = (B->vx - A->vx) * ux + (B->vy - A->vy) * uy;
            Soft s = {0, 1, 0};
            float bias = 0;
            if (l->kind == PE_LINK_SPRING) {
                s = make_soft(l->hertz, l->damping, h);
                bias = s.bias * c;
            } else if (l->kind == PE_LINK_ROPE && c < 0) {
                bias = c / h; /* slack: may tighten this substep, but no more */
            }
            float j = l->j - l->mass * s.mass * (v + bias) - s.impulse * l->j;
            if (l->kind == PE_LINK_ROPE) j = pe_minf(j, 0);
            dj = j - l->j;
            l->j = j;
            l->peak = pe_maxf(l->peak, fabsf(j));
        }
        A->vx -= dj * ux * A->invMass;
        A->vy -= dj * uy * A->invMass;
        B->vx += dj * ux * B->invMass;
        B->vy += dj * uy * B->invMass;
    }
}

static void fix_link_lengths(PeWorld *w)
{
    for (int i = 0; i < w->linkSlots; i++) {
        const PeLink *l = &w->link[i];
        if (l->mass == 0 || l->kind == PE_LINK_SPRING) continue;
        PeBody *A = &w->body[l->a], *B = &w->body[l->b];
        float dx = B->x - A->x - l->ox, dy = B->y - A->y - l->oy;
        float len = sqrtf(dx * dx + dy * dy), c = len - l->length;
        if (len < 1e-6f || (l->kind == PE_LINK_ROPE && c < 0)) continue;
        float p = c * l->mass / len;
        A->x += p * dx * A->invMass;
        A->y += p * dy * A->invMass;
        B->x -= p * dx * B->invMass;
        B->y -= p * dy * B->invMass;
    }
}

static void break_links(PeWorld *w, float h)
{
    for (int i = 0; i < w->linkSlots; i++) {
        PeLink *l = &w->link[i];
        if (l->mass > 0 && l->breakForce > 0 && l->peak > l->breakForce * h) l->active = false;
    }
}

/* ---- dragging ---- */

static void solve_drag(PeWorld *w, float h, bool warm)
{
    if (!w->drag.active) return;
    PeBody *b = &w->body[w->drag.slot];
    if (warm) {
        b->vx += w->drag.jx * b->invMass;
        b->vy += w->drag.jy * b->invMass;
        return;
    }
    Soft s = make_soft(6, 1, h);
    float m = 1 / b->invMass;
    float jx = w->drag.jx * (1 - s.impulse) -
               m * s.mass * (b->vx + s.bias * (b->x - w->drag.tx));
    float jy = w->drag.jy * (1 - s.impulse) -
               m * s.mass * (b->vy + s.bias * (b->y - w->drag.ty));
    /* The cap keeps a trapped circle from being forced through a pile. */
    float cap = 600.0f * m * h, len = sqrtf(jx * jx + jy * jy);
    if (len > cap) {
        jx *= cap / len;
        jy *= cap / len;
    }
    b->vx += (jx - w->drag.jx) * b->invMass;
    b->vy += (jy - w->drag.jy) * b->invMass;
    w->drag.jx = jx;
    w->drag.jy = jy;
}

/* ---- step ---- */

void pe__solve(PeWorld *w)
{
    int substeps = pe_clampi(w->substeps, 1, 16);
    float h = PE_DT / (float)substeps, invH = 1 / h;
    float spinKeep = 1 / (1 + h * w->angularDamping);
    float keep = 1 / (1 + h * w->linearDamping);
    float gx = w->gravityX * h, gy = w->gravityY * h;

    prepare_links(w);
    for (int s = 0; s < substeps; s++) {
        for (int n = 0; n < w->awakeCount; n++) {
            PeBody *b = &w->body[w->awake[n]];
            b->vx = (b->vx + gx) * keep;
            b->vy = (b->vy + gy) * keep;
            b->spin *= spinKeep;
            float v2 = b->vx * b->vx + b->vy * b->vy;
            if (v2 > PE_MAX_SPEED * PE_MAX_SPEED) {
                float f = PE_MAX_SPEED / sqrtf(v2);
                b->vx *= f;
                b->vy *= f;
            }
        }
        pe__apply_forces(w, h);
        solve_drag(w, h, true);
        solve_links(w, h, true);
        warm_start_contacts(w);

        solve_drag(w, h, false);
        solve_links(w, h, false);
        solve_contacts(w, invH, 0);

        for (int n = 0; n < w->awakeCount; n++) {
            int i = w->awake[n];
            PeBody *b = &w->body[i];
            b->x += b->vx * h;
            b->y += b->vy * h;
            w->angle[i] += b->spin * h;
        }
        fix_link_lengths(w);
        fix_overlap(w, h);
        solve_links(w, h, false);
        solve_contacts(w, invH, 1);
    }
    bounce(w);
    break_links(w, h);
}
