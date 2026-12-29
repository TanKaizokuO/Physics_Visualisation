/* Narrow phase, the warm-starting cache, and wake-on-impact.
 *
 * Contacts are predicted: a pair that will meet during this step gets a contact
 * now, with the normal it will have at the moment of impact. That stops fast
 * circles passing through things, and near misses stay misses. */
#include "internal.h"

#include <math.h>
#include <string.h>

/* Bodies this close to static geometry always get a contact, in case something
 * knocks them into it mid-step. Speed is capped, so nothing can jump the gap. */
#define STATIC_REACH (PE_SKIN + PE_MAX_SPEED * PE_DT)

/* ---- impulse cache ---- */

static uint32_t cache_index(uint32_t key)
{
    return (key * 2654435769u) >> (32 - PE_CACHE_BITS);
}

void pe__cache_put(PeWorld *w, uint32_t key, float jn, float jt)
{
    uint32_t i = cache_index(key);
    while (w->cacheKey[i] != 0 && w->cacheKey[i] != key) i = (i + 1) & (PE_CACHE_SIZE - 1);
    w->cacheKey[i] = key;
    w->cacheVal[i].jn = jn;
    w->cacheVal[i].jt = jt;
}

void pe__cache_store(PeWorld *w)
{
    memset(w->cacheKey, 0, sizeof w->cacheKey);
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        if (c->jn > 0) pe__cache_put(w, pe__key(c), c->jn, c->jt);
    }
}

static void cache_get(const PeWorld *w, uint32_t key, float *jn, float *jt)
{
    uint32_t i = cache_index(key);
    while (w->cacheKey[i] != 0) {
        if (w->cacheKey[i] == key) {
            *jn = w->cacheVal[i].jn;
            *jt = w->cacheVal[i].jt;
            return;
        }
        i = (i + 1) & (PE_CACHE_SIZE - 1);
    }
}

/* ---- geometry ---- */

/* Two circles with radius sum rs; (dx,dy) from a to b, (vx,vy) = vb - va.
 * True if they touch or will touch within the step; n is the contact normal. */
static bool circles_meet(float dx, float dy, float rs, float vx, float vy, float *nx, float *ny)
{
    float d2 = dx * dx + dy * dy, v2 = vx * vx + vy * vy;
    float touch = rs + PE_SKIN;
    if (d2 < rs * rs || (d2 < touch * touch && v2 * PE_DT * PE_DT < PE_SKIN * PE_SKIN)) {
        float d = sqrtf(d2);
        if (d < 1e-6f) {
            *nx = 0;
            *ny = 1;
        } else {
            *nx = dx / d;
            *ny = dy / d;
        }
        return true;
    }
    float approach = dx * vx + dy * vy;
    if (approach >= 0) return false;
    float disc = approach * approach - v2 * (d2 - rs * rs);
    if (disc <= 0) return false;
    float t = (-approach - sqrtf(disc)) / v2;
    if (t > PE_DT) return false;
    *nx = (dx + vx * t) / rs;
    *ny = (dy + vy * t) / rs;
    return true;
}

/* Circle against a segment; q is the point on the segment that is touched. */
static bool segment_meets(const PeSegment *s, const PeBody *b, float *nx, float *ny,
                          float *qx, float *qy)
{
    float ex = s->bx - s->ax, ey = s->by - s->ay;
    float len2 = ex * ex + ey * ey, len = sqrtf(len2);
    float px = b->x - s->ax, py = b->y - s->ay;
    float u = (px * ex + py * ey) / len2;
    float mx = -ey / len, my = ex / len, dist = px * mx + py * my;
    if (dist < 0) {
        mx = -mx;
        my = -my;
        dist = -dist;
    }
    float vn = b->vx * mx + b->vy * my;
    bool over = u >= 0 && u <= 1;
    bool face = over && dist < b->radius + PE_SKIN;
    if (!face && dist > b->radius) {
        float t = vn < 0 ? (dist - b->radius) / -vn : INFINITY;
        if (t <= PE_DT) {
            float ut = u + t * (b->vx * ex + b->vy * ey) / len2;
            face = ut >= 0 && ut <= 1;
        } else {
            face = over && dist < b->radius + STATIC_REACH;
        }
    }
    if (face) {
        *nx = mx;
        *ny = my;
        *qx = s->ax;
        *qy = s->ay;
        return true;
    }
    bool nearA = u < 0.5f;
    for (int i = 0; i < 2; i++) {
        bool useA = (i == 0) == nearA;
        *qx = useA ? s->ax : s->bx;
        *qy = useA ? s->ay : s->by;
        if (circles_meet(b->x - *qx, b->y - *qy, b->radius, b->vx, b->vy, nx, ny)) return true;
    }
    return false;
}

/* ---- contact creation ---- */

static void add_contact(PeWorld *w, int a, int b, float nx, float ny, float k)
{
    const PeBody *A = &w->body[a], *B = &w->body[b];
    float approach = (B->vx - A->vx) * nx + (B->vy - A->vy) * ny;
    float gap = (B->x - A->x) * nx + (B->y - A->y) * ny + k;

    /* An impact on a sleeping body wakes its pile. Gentle contacts don't: until
     * the push gets heavy (see pe__sleep_update) the pile acts as solid ground. */
    if (approach < -0.5f && gap + approach * PE_DT < 0) {
        if (a < PE_MAX_BODIES && (w->flags[a] & PE_ASLEEP)) pe__flag_wake(w, a);
        if (w->flags[b] & PE_ASLEEP) pe__flag_wake(w, b);
    }
    /* Falling onto something fixed: add the speed gravity gives before impact. */
    if (A->invMass == 0 && approach < 0)
        approach += (w->gravityX * nx + w->gravityY * ny) *
                    pe_minf(pe_maxf(gap, 0) / -approach, PE_DT);

    if (w->contactCount + w->parkedCount >= PE_MAX_CONTACTS) {
        w->stats.droppedContacts++;
        return;
    }
    PeContact *c = &w->contact[w->contactCount++];
    float im = A->invMass + B->invMass;
    float ra = A->radius, rb = B->radius;
    const PeMaterial *ma = &w->materials[w->material[a]], *mb = &w->materials[w->material[b]];
    c->a = (uint16_t)a;
    c->b = (uint16_t)b;
    c->nx = nx;
    c->ny = ny;
    c->k = k;
    c->normalMass = 1.0f / im;
    c->tangentMass = 1.0f / (im + ra * ra * A->invInertia + rb * rb * B->invInertia);
    c->friction = sqrtf(ma->friction * mb->friction);
    c->approach = approach;
    c->surface = a >= PE_FIRST_SEGMENT ? pe__belt_surface(w, a - PE_FIRST_SEGMENT, nx, ny) : 0;
    c->total = 0;
    c->jn = 0;
    c->jt = 0;
    bool fresh = (w->flags[b] & PE_FRESH) || (a < PE_MAX_BODIES && (w->flags[a] & PE_FRESH));
    if (!fresh) cache_get(w, pe__key(c), &c->jn, &c->jt);
}

/* The grid's copy of a body is enough to rule out nearly all pairs. */
static inline void meet_pair(PeWorld *w, int i, int j, const PeGridItem *p, const PeGridItem *q)
{
    float rs = p->r + q->r, nx, ny;
    if (!circles_meet(q->x - p->x, q->y - p->y, rs, q->vx - p->vx, q->vy - p->vy, &nx, &ny)) return;
    if (w->flags[i] & w->flags[j] & PE_ASLEEP) return;
    if (!(w->mask[i] & w->category[j]) || !(w->mask[j] & w->category[i])) return;
    if (i < j) add_contact(w, i, j, nx, ny, -rs);
    else add_contact(w, j, i, -nx, -ny, -rs);
}

/* A quick test that most candidates fail; |x| + |y| is a cheap bound on length. */
static inline void try_pair(PeWorld *w, int i, int j, const PeGridItem *p, const PeGridItem *q)
{
    float dx = q->x - p->x, dy = q->y - p->y;
    float closing = (fabsf(q->vx - p->vx) + fabsf(q->vy - p->vy)) * PE_DT;
    float reach = p->r + q->r + PE_SKIN + closing;
    if (dx * dx + dy * dy < reach * reach) meet_pair(w, i, j, p, q);
}

static void meet_segment(PeWorld *w, int s, int i)
{
    const PeSegment *g = &w->segment[s];
    float nx, ny, qx, qy;
    if (segment_meets(g, &w->body[i], &nx, &ny, &qx, &qy))
        add_contact(w, PE_FIRST_SEGMENT + s, i, nx, ny, -(qx * nx + qy * ny) - w->body[i].radius);
}

static void wall_contacts(PeWorld *w)
{
    for (int n = 0; n < w->awakeCount; n++) {
        int i = w->awake[n];
        const PeBody *b = &w->body[i];
        float r = b->radius, e = r + STATIC_REACH;
        if (b->x < e) add_contact(w, PE_WALL_LEFT, i, 1, 0, -r);
        if (b->x > w->width - e) add_contact(w, PE_WALL_RIGHT, i, -1, 0, w->width - r);
        if (b->y < e) add_contact(w, PE_WALL_FLOOR, i, 0, 1, -r);
        if (b->y > w->height - e) add_contact(w, PE_WALL_CEILING, i, 0, -1, w->height - r);
    }
}

static void segment_contacts(PeWorld *w, int s, const PeGridLevel *g)
{
    const PeSegment *q = &w->segment[s];
    float e = g->maxRadius + STATIC_REACH;
    int c0 = pe__col(g, pe_minf(q->ax, q->bx) - e), c1 = pe__col(g, pe_maxf(q->ax, q->bx) + e);
    for (int c = c0; c <= c1; c++) {
        int r0, r1;
        if (!pe__column_rows(g, q->ax, q->ay, q->bx, q->by, e, c, &r0, &r1)) continue;
        for (int r = r0; r <= r1; r++) {
            int cell = g->first + r * g->cols + c;
            if (!w->cellAwake[cell]) continue;
            for (int at = w->cellStart[cell]; at < w->cellStart[cell + 1]; at++)
                if (!(w->flags[w->gridId[at]] & PE_ASLEEP)) meet_segment(w, s, w->gridId[at]);
        }
    }
}

/* ---- finding pairs ---- */

/* Pairs of one level in the same or neighbouring cells. */
static void near_pairs(PeWorld *w, const PeGridLevel *g)
{
    const PeGridItem *item = w->gridItem;
    const uint16_t *id = w->gridId, *start = w->cellStart;
    int cols = g->cols, rows = g->rows;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int cell = g->first + r * cols + c;
            int s0 = start[cell], s1 = start[cell + 1];
            if (s0 == s1) continue;
            /* Own cell and the one to the right are adjacent in memory, and so
             * are the three above. Together they cover each pair once. */
            int right = c + 1 < cols ? cell + 2 : cell + 1;
            int u0 = 0, u1 = 0;
            bool awake = w->cellAwake[cell] || (c + 1 < cols && w->cellAwake[cell + 1]);
            if (r + 1 < rows) {
                int first = cell + cols - (c > 0), last = cell + cols + (c + 1 < cols);
                u0 = start[first];
                u1 = start[last + 1];
                for (int k = first; k <= last; k++) awake |= w->cellAwake[k];
            }
            if (!awake) continue;
            int e1 = start[right];
            for (int i = s0; i < s1; i++) {
                for (int j = i + 1; j < e1; j++) try_pair(w, id[i], id[j], &item[i], &item[j]);
                for (int j = u0; j < u1; j++) try_pair(w, id[i], id[j], &item[i], &item[j]);
            }
        }
    }
}

static float speed2(const PeGridItem *p)
{
    return p->vx * p->vx + p->vy * p->vy;
}

typedef struct Range {
    float x0, x1, y0, y1;
} Range;

static float legal(float v)
{
    return pe_maxf(-PE_MAX_SPEED, pe_minf(v, PE_MAX_SPEED));
}

/* The velocities found in the world, sleeping bodies' zero included. */
static Range velocity_range(const PeWorld *w)
{
    Range v = {0, 0, 0, 0};
    for (int n = 0; n < w->awakeCount; n++) {
        const PeBody *b = &w->body[w->awake[n]];
        v.x0 = pe_minf(v.x0, b->vx);
        v.x1 = pe_maxf(v.x1, b->vx);
        v.y0 = pe_minf(v.y0, b->vy);
        v.y1 = pe_maxf(v.y1, b->vy);
    }
    return (Range){legal(v.x0), legal(v.x1), legal(v.y0), legal(v.y1)};
}

/* Pairs of item `at` with everything in level g that could cross its path. Seen
 * from the item, others move by (their velocity - its own) x dt, which bounds
 * where they can start. With `far` set, g is the item's own level: near_pairs()
 * has done the neighbouring cells, and the faster of the two finds the pair. */
static void path_pairs(PeWorld *w, int at, const PeGridLevel *g, const Range *v, bool far)
{
    const PeGridItem *p = &w->gridItem[at];
    int i = w->gridId[at];
    float vx = legal(p->vx), vy = legal(p->vy);
    float left = pe_maxf(v->x1 - vx, 0) * PE_DT, right = pe_maxf(vx - v->x0, 0) * PE_DT;
    float down = pe_maxf(v->y1 - vy, 0) * PE_DT, up = pe_maxf(vy - v->y0, 0) * PE_DT;
    if (far && pe_maxf(pe_maxf(left, right), pe_maxf(down, up)) < PE_PAIR_REACH) return;

    float e = p->r + g->maxRadius + PE_SKIN;
    int c0 = pe__col(g, p->x - e - left), c1 = pe__col(g, p->x + e + right);
    int r0 = pe__row(g, p->y - e - down), r1 = pe__row(g, p->y + e + up);
    int pc = pe__col(g, p->x), pr = pe__row(g, p->y);
    if (far && c0 >= pc - 1 && c1 <= pc + 1 && r0 >= pr - 1 && r1 <= pr + 1) return;

    bool asleep = w->flags[i] & PE_ASLEEP;
    float own = speed2(p);
    for (int r = r0; r <= r1; r++) {
        bool nearRow = far && r >= pr - 1 && r <= pr + 1;
        for (int c = c0; c <= c1; c++) {
            if (nearRow && c >= pc - 1 && c <= pc + 1) continue;
            int cell = g->first + r * g->cols + c;
            if (asleep && !w->cellAwake[cell]) continue;
            for (int j = w->cellStart[cell]; j < w->cellStart[cell + 1]; j++) {
                const PeGridItem *q = &w->gridItem[j];
                if (far && (speed2(q) > own || (speed2(q) == own && j > at))) continue;
                try_pair(w, i, w->gridId[j], p, q);
            }
        }
    }
}

void pe__find_contacts(PeWorld *w)
{
    w->contactCount = 0;
    w->stats.droppedContacts = 0;
    wall_contacts(w);
    for (int s = 0; s < w->segmentCount; s++)
        for (int l = 0; l < PE_GRID_LEVELS; l++)
            if (w->segment[s].active && w->level[l].count > 0) segment_contacts(w, s, &w->level[l]);

    /* A pair can only outrun its neighbourhood if one of the two covers half of
     * the distance, so slow bodies need no search of their own. */
    const float half = PE_PAIR_REACH / (2 * PE_DT), fast2 = half * half;
    Range v = {0, 0, 0, 0};
    bool ranged = false;
    for (int l = 0, first = 0; l < PE_GRID_LEVELS; l++) {
        const PeGridLevel *g = &w->level[l];
        int end = first + g->count;
        if (g->count > 0) near_pairs(w, g);
        if (!ranged && g->count > 0 && (l > 0 || w->topSpeed2 >= fast2)) {
            v = velocity_range(w);
            ranged = true;
        }
        if (w->topSpeed2 >= fast2)
            for (int at = first; at < end; at++)
                if (speed2(&w->gridItem[at]) >= fast2) path_pairs(w, at, g, &v, true);
        for (int k = 0; k < l; k++) /* the bigger circle looks for the smaller ones */
            if (w->level[k].count > 0)
                for (int at = first; at < end; at++) path_pairs(w, at, &w->level[k], &v, false);
        first = end;
    }
}

void pe__find_contacts_brute(PeWorld *w)
{
    w->contactCount = 0;
    w->stats.droppedContacts = 0;
    for (int n = 0; n < w->bodyCount; n++)
        for (int m = n + 1; m < w->bodyCount; m++)
            meet_pair(w, w->gridId[n], w->gridId[m], &w->gridItem[n], &w->gridItem[m]);
    wall_contacts(w);
    for (int s = 0; s < w->segmentCount; s++)
        for (int n = 0; n < w->awakeCount; n++)
            if (w->segment[s].active) meet_segment(w, s, w->awake[n]);
}
