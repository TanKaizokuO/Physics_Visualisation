/* Contact and link solver: substepped sequential impulses with warm starting.
 *
 * Each substep integrates velocities, solves them, moves the bodies, then solves
 * again. Both solves also remove overlap, by moving positions directly. Overlap
 * never turns into velocity, so deep piles don't jitter. Pushing through impulses
 * instead was tried: soft pushes let piles sag, stiff ones made them buzz.
 * Restitution is applied once at the end of the step.
 *
 * Contacts are coloured so that no two of one colour share a moving body. Those
 * can be solved in any order with the same result, which allows 8 at a time. */
#include "internal.h"

#include <math.h>
#include <string.h>
#ifdef __AVX2__
#include <immintrin.h>
#endif

#define SLOP 0.001f          /* overlap that is left alone, keeps contacts alive */
#define FIX_RATE 0.3f        /* share of the overlap removed per pass */
#define FIX_SPEED 3.0f       /* fastest overlap correction, m/s, in each pass */
#define RELAX 1.4f           /* resting contacts are pushed this much further than their
                              * own error asks for, so load spreads through piles sooner */
#define MIN_COLOR 32         /* colours with fewer contacts join the leftovers */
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

/* ---- contact batches ---- */

/* Bodies that can't move are read but never written: they are the only ones that
 * contacts of the same colour share. */

typedef struct Pass {
    float invH;    /* 1 / substep length */
    float weight;  /* 1 on the last pass of a substep, to add up the step's impulse */
    float fixMost; /* furthest that one pass may push */
    float h;       /* substep length */
    bool wide;     /* use SIMD */
} Pass;

static void warm_lane(PeWorld *w, const PeBatch *c, int i)
{
    PeBody *A = &w->body[c->a[i]], *B = &w->body[c->b[i]];
    float nx = c->nx[i], ny = c->ny[i], jn = c->jn[i], jt = c->jt[i];
    float px = jn * nx - jt * ny, py = jn * ny + jt * nx;
    if (A->invMass > 0) {
        A->vx -= px * A->invMass;
        A->vy -= py * A->invMass;
        A->spin -= A->radius * jt * A->invInertia;
    }
    if (B->invMass > 0) {
        B->vx += px * B->invMass;
        B->vy += py * B->invMass;
        B->spin -= B->radius * jt * B->invInertia;
    }
}

static void solve_lane(PeWorld *w, PeBatch *c, int i, const Pass *p)
{
    PeBody *A = &w->body[c->a[i]], *B = &w->body[c->b[i]];
    float nx = c->nx[i], ny = c->ny[i];
    float dvx = B->vx - A->vx, dvy = B->vy - A->vy;

    /* Friction uses the normal impulse so far. With circles it can't change
     * the normal velocity, so both parts share one velocity read. */
    float vt = dvy * nx - dvx * ny - A->radius * A->spin - B->radius * B->spin - c->surface[i];
    float limit = c->friction[i] * c->jn[i];
    float jt = pe_maxf(-limit, pe_minf(c->jt[i] - c->tangentMass[i] * vt, limit));
    float dt = jt - c->jt[i];
    c->jt[i] = jt;

    float gap = (B->x - A->x) * nx + (B->y - A->y) * ny + c->k[i];
    float bias = pe_maxf(gap, 0) * p->invH; /* may close a gap this substep, but no more */
    float vn = dvx * nx + dvy * ny;
    float jn = pe_maxf(c->jn[i] - c->normalMass[i] * (vn + bias), 0);
    float dn = jn - c->jn[i];
    c->jn[i] = jn;
    c->total[i] += p->weight * jn;

    float px = dn * nx - dt * ny, py = dn * ny + dt * nx;
    float fix = pe_maxf(pe_minf(FIX_RATE * (-gap - SLOP), p->fixMost), 0) * c->normalMass[i];
    float fx = fix * nx, fy = fix * ny;
    if (A->invMass > 0) {
        A->x -= fx * A->invMass;
        A->y -= fy * A->invMass;
        A->vx -= px * A->invMass;
        A->vy -= py * A->invMass;
        A->spin -= A->radius * dt * A->invInertia;
    }
    if (B->invMass > 0) {
        B->x += fx * B->invMass;
        B->y += fy * B->invMass;
        B->vx += px * B->invMass;
        B->vy += py * B->invMass;
        B->spin -= B->radius * dt * B->invInertia;
    }
}

static void bounce_lane(PeWorld *w, PeBatch *c, int i)
{
    if (c->total[i] == 0) return;
    PeBody *A = &w->body[c->a[i]], *B = &w->body[c->b[i]];
    float nx = c->nx[i], ny = c->ny[i];
    float vn = (B->vx - A->vx) * nx + (B->vy - A->vy) * ny;
    float total = pe_maxf(c->total[i] - c->normalMass[i] * (vn - c->k[i]), 0);
    float dn = total - c->total[i], px = dn * nx, py = dn * ny;
    c->total[i] = total;
    if (A->invMass > 0) {
        A->vx -= px * A->invMass;
        A->vy -= py * A->invMass;
    }
    if (B->invMass > 0) {
        B->vx += px * B->invMass;
        B->vy += py * B->invMass;
    }
}

#ifdef __AVX2__
typedef struct Wide {
    __m256 x, y, vx, vy, spin, invMass, invInertia, radius;
} Wide;

/* Eight bodies in, one register per field out: an 8x8 transpose. */
static inline Wide gather(const PeBody *body, const uint16_t *id)
{
    __m256 r[8];
    for (int i = 0; i < 4; i++) {
        const float *p = &body[id[i]].x, *q = &body[id[i + 4]].x;
        r[i] = _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_loadu_ps(p)), _mm_loadu_ps(q), 1);
        r[i + 4] = _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_loadu_ps(p + 4)),
                                        _mm_loadu_ps(q + 4), 1);
    }
    Wide o;
    __m256 t0 = _mm256_unpacklo_ps(r[0], r[1]), t1 = _mm256_unpackhi_ps(r[0], r[1]);
    __m256 t2 = _mm256_unpacklo_ps(r[2], r[3]), t3 = _mm256_unpackhi_ps(r[2], r[3]);
    o.x = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(1, 0, 1, 0));
    o.y = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(3, 2, 3, 2));
    o.vx = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(1, 0, 1, 0));
    o.vy = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(3, 2, 3, 2));
    t0 = _mm256_unpacklo_ps(r[4], r[5]), t1 = _mm256_unpackhi_ps(r[4], r[5]);
    t2 = _mm256_unpacklo_ps(r[6], r[7]), t3 = _mm256_unpackhi_ps(r[6], r[7]);
    o.spin = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(1, 0, 1, 0));
    o.invMass = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(3, 2, 3, 2));
    o.invInertia = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(1, 0, 1, 0));
    o.radius = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(3, 2, 3, 2));
    return o;
}

/* Writes back position, velocity and spin. Bodies that can't move are not
 * written at all, as other batches of the same colour may be reading them. */
static inline void scatter(PeBody *body, const uint16_t *id, const Wide *o)
{
    _Alignas(32) float spin[8];
    _mm256_store_ps(spin, o->spin);
    __m256 t0 = _mm256_unpacklo_ps(o->x, o->y), t1 = _mm256_unpackhi_ps(o->x, o->y);
    __m256 t2 = _mm256_unpacklo_ps(o->vx, o->vy), t3 = _mm256_unpackhi_ps(o->vx, o->vy);
    __m256 r[4] = {_mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(1, 0, 1, 0)),
                   _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(3, 2, 3, 2)),
                   _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(1, 0, 1, 0)),
                   _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(3, 2, 3, 2))};
    int moving = _mm256_movemask_ps(
        _mm256_cmp_ps(o->invMass, _mm256_setzero_ps(), _CMP_GT_OQ));
    for (int i = 0; i < 4; i++) {
        if (moving & (1 << i)) {
            PeBody *b = &body[id[i]];
            _mm_storeu_ps(&b->x, _mm256_castps256_ps128(r[i]));
            b->spin = spin[i];
        }
        if (moving & (16 << i)) {
            PeBody *b = &body[id[i + 4]];
            _mm_storeu_ps(&b->x, _mm256_extractf128_ps(r[i], 1));
            b->spin = spin[i + 4];
        }
    }
}

#define ADD _mm256_add_ps
#define SUB _mm256_sub_ps
#define MUL _mm256_mul_ps
#define MAX _mm256_max_ps
#define MIN _mm256_min_ps
#define LOAD _mm256_loadu_ps
#define STORE _mm256_storeu_ps

/* The wide versions do the same sums in the same order as the lanes above, so
 * both give the same bits. */
static void warm_wide(PeWorld *w, const PeBatch *c)
{
    Wide A = gather(w->body, c->a), B = gather(w->body, c->b);
    __m256 nx = LOAD(c->nx), ny = LOAD(c->ny), jn = LOAD(c->jn), jt = LOAD(c->jt);
    __m256 px = SUB(MUL(jn, nx), MUL(jt, ny)), py = ADD(MUL(jn, ny), MUL(jt, nx));
    A.vx = SUB(A.vx, MUL(px, A.invMass));
    A.vy = SUB(A.vy, MUL(py, A.invMass));
    A.spin = SUB(A.spin, MUL(MUL(A.radius, jt), A.invInertia));
    B.vx = ADD(B.vx, MUL(px, B.invMass));
    B.vy = ADD(B.vy, MUL(py, B.invMass));
    B.spin = SUB(B.spin, MUL(MUL(B.radius, jt), B.invInertia));
    scatter(w->body, c->a, &A);
    scatter(w->body, c->b, &B);
}

static void solve_wide(PeWorld *w, PeBatch *c, const Pass *p)
{
    const __m256 zero = _mm256_setzero_ps();
    Wide A = gather(w->body, c->a), B = gather(w->body, c->b);
    __m256 nx = LOAD(c->nx), ny = LOAD(c->ny), normalMass = LOAD(c->normalMass);
    __m256 dvx = SUB(B.vx, A.vx), dvy = SUB(B.vy, A.vy);

    __m256 vt = SUB(MUL(dvy, nx), MUL(dvx, ny));
    vt = SUB(SUB(vt, MUL(A.radius, A.spin)), MUL(B.radius, B.spin));
    vt = SUB(vt, LOAD(c->surface));
    __m256 jn0 = LOAD(c->jn), jt0 = LOAD(c->jt);
    __m256 limit = MUL(LOAD(c->friction), jn0);
    __m256 jt = MIN(SUB(jt0, MUL(LOAD(c->tangentMass), vt)), limit);
    jt = MAX(_mm256_xor_ps(limit, _mm256_set1_ps(-0.0f)), jt);
    __m256 dt = SUB(jt, jt0);
    STORE(c->jt, jt);

    __m256 gap = ADD(MUL(SUB(B.x, A.x), nx), MUL(SUB(B.y, A.y), ny));
    gap = ADD(gap, LOAD(c->k));
    __m256 bias = MUL(MAX(gap, zero), _mm256_set1_ps(p->invH));
    __m256 vn = ADD(MUL(dvx, nx), MUL(dvy, ny));
    __m256 jn = MAX(SUB(jn0, MUL(normalMass, ADD(vn, bias))), zero);
    __m256 dn = SUB(jn, jn0);
    STORE(c->jn, jn);
    STORE(c->total, ADD(LOAD(c->total), MUL(_mm256_set1_ps(p->weight), jn)));

    __m256 px = SUB(MUL(dn, nx), MUL(dt, ny)), py = ADD(MUL(dn, ny), MUL(dt, nx));
    __m256 over = SUB(_mm256_xor_ps(gap, _mm256_set1_ps(-0.0f)), _mm256_set1_ps(SLOP));
    __m256 fix = MIN(MUL(_mm256_set1_ps(FIX_RATE), over), _mm256_set1_ps(p->fixMost));
    fix = MUL(MAX(fix, zero), normalMass);
    __m256 fx = MUL(fix, nx), fy = MUL(fix, ny);
    A.x = SUB(A.x, MUL(fx, A.invMass));
    A.y = SUB(A.y, MUL(fy, A.invMass));
    A.vx = SUB(A.vx, MUL(px, A.invMass));
    A.vy = SUB(A.vy, MUL(py, A.invMass));
    A.spin = SUB(A.spin, MUL(MUL(A.radius, dt), A.invInertia));
    B.x = ADD(B.x, MUL(fx, B.invMass));
    B.y = ADD(B.y, MUL(fy, B.invMass));
    B.vx = ADD(B.vx, MUL(px, B.invMass));
    B.vy = ADD(B.vy, MUL(py, B.invMass));
    B.spin = SUB(B.spin, MUL(MUL(B.radius, dt), B.invInertia));
    scatter(w->body, c->a, &A);
    scatter(w->body, c->b, &B);
}

static void bounce_wide(PeWorld *w, PeBatch *c)
{
    const __m256 zero = _mm256_setzero_ps();
    __m256 total0 = LOAD(c->total);
    __m256 hit = _mm256_cmp_ps(total0, zero, _CMP_NEQ_UQ);
    if (_mm256_movemask_ps(hit) == 0) return;
    Wide A = gather(w->body, c->a), B = gather(w->body, c->b);
    __m256 nx = LOAD(c->nx), ny = LOAD(c->ny);
    __m256 vn = ADD(MUL(SUB(B.vx, A.vx), nx), MUL(SUB(B.vy, A.vy), ny));
    __m256 total = SUB(total0, MUL(LOAD(c->normalMass), SUB(vn, LOAD(c->k))));
    total = _mm256_and_ps(MAX(total, zero), hit);
    STORE(c->total, total);
    __m256 dn = SUB(total, total0), px = MUL(dn, nx), py = MUL(dn, ny);
    A.vx = SUB(A.vx, MUL(px, A.invMass));
    A.vy = SUB(A.vy, MUL(py, A.invMass));
    B.vx = ADD(B.vx, MUL(px, B.invMass));
    B.vy = ADD(B.vy, MUL(py, B.invMass));
    scatter(w->body, c->a, &A);
    scatter(w->body, c->b, &B);
}
#define WIDE(w) (!(w)->scalarSolve)
#else
#define WIDE(w) false
#define warm_wide(w, c) ((void)0)
#define solve_wide(w, c, p) ((void)0)
#define bounce_wide(w, c) ((void)0)
#endif

/* Each pass works on a range of batches and keeps no shared state, so a colour
 * can be split into ranges that run in any order, or at the same time. */
#define MIN_SPLIT 48 /* a colour with fewer batches is not worth splitting: about 2 us */

static void warm_batches(PeWorld *w, const void *arg, int first, int last)
{
    const Pass *p = arg;
    for (int n = first; n < last; n++) {
        if (p->wide) {
            warm_wide(w, &w->batch[n]);
            continue;
        }
        for (int i = 0; i < PE_LANES; i++) warm_lane(w, &w->batch[n], i);
    }
}

static void solve_batches(PeWorld *w, const void *arg, int first, int last)
{
    const Pass *p = arg;
    for (int n = first; n < last; n++) {
        if (p->wide) {
            solve_wide(w, &w->batch[n], p);
            continue;
        }
        for (int i = 0; i < PE_LANES; i++) solve_lane(w, &w->batch[n], i, p);
    }
}

static void bounce_batches(PeWorld *w, const void *arg, int first, int last)
{
    const Pass *p = arg;
    for (int n = first; n < last; n++) {
        if (p->wide) {
            bounce_wide(w, &w->batch[n]);
            continue;
        }
        for (int i = 0; i < PE_LANES; i++) bounce_lane(w, &w->batch[n], i);
    }
}

static void run_colors(PeWorld *w, PeRangeFn *fn, const Pass *p)
{
    const int *start = w->colorStart;
    Pass one = *p, wide = *p;
    wide.wide = WIDE(w);
    fn(w, &one, start[PE_COLORS], start[PE_COLORS + 1]);
    for (int c = 0; c < PE_COLORS; c++) {
        if (w->reverseSolve)
            for (int n = start[c + 1] - 1; n >= start[c]; n--) fn(w, &wide, n, n + 1);
        else if (w->usingPool && start[c + 1] - start[c] >= MIN_SPLIT)
            pe__parallel_parts(w, fn, &wide, w->colorPart[c]);
        else fn(w, &wide, start[c], start[c + 1]);
    }
}

/* Give every contact the first colour that neither of its bodies has yet. */
static void color_contacts(PeWorld *w)
{
    memset(w->colorsUsed, 0, (size_t)w->slotCount * sizeof w->colorsUsed[0]);
    memset(w->colorCount, 0, sizeof w->colorCount);
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        uint32_t none = 0;
        uint32_t *a = w->body[c->a].invMass > 0 ? &w->colorsUsed[c->a] : &none;
        uint32_t *b = w->body[c->b].invMass > 0 ? &w->colorsUsed[c->b] : &none;
        uint32_t open = ~(*a | *b);
        int color = __builtin_ctz(open | 1u << PE_COLORS);
        *a |= 1u << color;
        *b |= 1u << color;
        w->colorOf[i] = (uint8_t)color;
        w->colorCount[color]++;
    }
}

static void fill_batches(PeWorld *w)
{
    int next[PE_COLORS + 1]; /* lane to fill, counted over all batches */
    uint8_t group[PE_COLORS + 1];
    for (int c = 0; c <= PE_COLORS; c++) {
        bool small = c < PE_COLORS && w->colorCount[c] < MIN_COLOR;
        group[c] = (uint8_t)(small ? PE_COLORS : c);
        if (!small) continue;
        w->colorCount[PE_COLORS] += w->colorCount[c];
        w->colorCount[c] = 0;
    }
    w->colorStart[0] = 0;
    for (int c = 0; c <= PE_COLORS; c++) {
        int first = w->colorStart[c], count = w->colorCount[c];
        next[c] = first * PE_LANES;
        w->colorStart[c + 1] = first + (count + PE_LANES - 1) / PE_LANES;
        if (count % PE_LANES == 0) continue;
        /* Unused lanes link a wall to itself, which does nothing. */
        PeBatch *last = &w->batch[w->colorStart[c + 1] - 1];
        memset(last, 0, sizeof *last);
        for (int i = 0; i < PE_LANES; i++) {
            last->a[i] = last->b[i] = PE_WALL_LEFT;
            last->contact[i] = -1;
        }
    }
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        int at = next[group[w->colorOf[i]]]++, l = at % PE_LANES;
        PeBatch *b = &w->batch[at / PE_LANES];
        b->a[l] = c->a;
        b->b[l] = c->b;
        b->contact[l] = i;
        b->nx[l] = c->nx;
        b->ny[l] = c->ny;
        b->k[l] = c->k;
        /* Only contacts that already carried load: relaxing an impact would
         * throw the bodies apart. */
        b->normalMass[l] = c->jn > 0 ? RELAX * c->normalMass : c->normalMass;
        b->tangentMass[l] = c->tangentMass;
        b->friction[l] = c->friction;
        b->jn[l] = c->jn;
        b->jt[l] = c->jt;
        b->surface[l] = c->surface;
        b->total[l] = 0;
    }
}

/* Contacts are found row by row, so their order is roughly their place in the
 * world. Every colour is cut at the same contacts: each thread then keeps to its
 * own band of the world, and only bodies on the borders move between cores. */
static void split_colors(PeWorld *w)
{
    for (int c = 0; c < PE_COLORS; c++) {
        int n = w->colorStart[c], last = w->colorStart[c + 1];
        for (int t = 0; t < w->threads; t++) {
            int from = (int)((int64_t)w->contactCount * t / w->threads);
            while (n < last && w->batch[n].contact[0] < from) n++;
            w->colorPart[c][t] = n;
        }
        w->colorPart[c][w->threads] = last;
    }
}

static void store_impulses(PeWorld *w)
{
    for (int n = 0; n < w->colorStart[PE_COLORS + 1]; n++) {
        const PeBatch *b = &w->batch[n];
        for (int i = 0; i < PE_LANES && b->contact[i] >= 0; i++) {
            PeContact *c = &w->contact[b->contact[i]];
            c->jn = b->jn[i];
            c->jt = b->jt[i];
            c->total = b->total[i];
        }
    }
}

/* ---- bouncing ---- */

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

    for (int n = 0; n < w->colorStart[PE_COLORS + 1]; n++) {
        PeBatch *b = &w->batch[n];
        for (int i = 0; i < PE_LANES && b->contact[i] >= 0; i++) {
            const PeContact *c = &w->contact[b->contact[i]];
            bool fast = slowest == 0 || c->approach < -slowest;
            b->normalMass[i] = c->normalMass;
            b->k[i] = fast ? -restitution(w, c) * c->approach : 0;
        }
    }
    int passes = 1 + (int)ceilf(7 * pe_minf(top, 1));
    const Pass p = {0};
    for (int pass = 0; pass < passes; pass++) run_colors(w, bounce_batches, &p);
    store_impulses(w);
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

/* These two take a range of w->awake, for the same reason as the batch passes. */
#define MIN_BODIES 512

static void accelerate(PeWorld *w, const void *arg, int first, int last)
{
    float h = ((const Pass *)arg)->h;
    float spinKeep = 1 / (1 + h * w->angularDamping);
    float keep = 1 / (1 + h * w->linearDamping);
    float gx = w->gravityX * h, gy = w->gravityY * h;
    for (int n = first; n < last; n++) {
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
}

static void move(PeWorld *w, const void *arg, int first, int last)
{
    float h = ((const Pass *)arg)->h;
    for (int n = first; n < last; n++) {
        int i = w->awake[n];
        PeBody *b = &w->body[i];
        b->x += b->vx * h;
        b->y += b->vy * h;
        w->angle[i] += b->spin * h;
    }
}

void pe__solve(PeWorld *w)
{
    int substeps = pe_clampi(w->substeps, 1, 16);
    float h = PE_DT / (float)substeps, invH = 1 / h;

    prepare_links(w);
    color_contacts(w);
    fill_batches(w);
    pe__threads_begin(w);
    if (w->usingPool) split_colors(w);
    const Pass before = {.invH = invH, .weight = 0, .fixMost = FIX_SPEED * h, .h = h};
    const Pass after = {.invH = invH, .weight = 1, .fixMost = FIX_SPEED * h, .h = h};
    for (int s = 0; s < substeps; s++) {
        pe__parallel(w, accelerate, &before, 0, w->awakeCount, MIN_BODIES);
        pe__apply_forces(w, h);
        solve_drag(w, h, true);
        solve_links(w, h, true);
        run_colors(w, warm_batches, &before);

        solve_drag(w, h, false);
        solve_links(w, h, false);
        run_colors(w, solve_batches, &before);

        pe__parallel(w, move, &before, 0, w->awakeCount, MIN_BODIES);
        fix_link_lengths(w);
        solve_links(w, h, false);
        run_colors(w, solve_batches, &after);
    }
    store_impulses(w);
    bounce(w);
    pe__threads_end(w);
    break_links(w, h);
}
