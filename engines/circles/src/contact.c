/* Narrow phase, the warm-starting cache, and wake-on-impact.
 *
 * Contacts are predicted: a pair that will meet during this step gets a contact
 * now, with the normal it will have at the moment of impact. That stops fast
 * circles passing through things, and near misses stay misses.
 *
 * Band mode (src/bands.c) runs the same search one band of grid columns at a time,
 * on several threads if there are any, then sorts the contacts by solver group. */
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

/* Where new contacts go. The plain search writes straight into w->contact. In band
 * mode each band gets its own stretch of w->found. On several threads a band that runs
 * out of room or meets too many sleepers to wake "fails" instead of dropping anything,
 * and the whole search is done again on one thread, which always finishes. */
typedef struct Sink {
    PeContact *out;
    int count, room;
    int dropped;    /* contacts that did not fit */
    bool strict;    /* fail instead of dropping */
    bool failed;
    uint16_t *wake; /* sleepers to wake once the threads are done; NULL wakes them now */
    int wakes;
    int *groups;    /* band mode: contacts per solver group */
} Sink;

/* Waking only sets flags, so doing it later, or twice, gives the same result. */
static void wake_body(PeWorld *w, Sink *s, int slot)
{
    if (!s->wake) pe__flag_wake(w, slot);
    else if (s->wakes < PE_BAND_WAKES) s->wake[s->wakes++] = (uint16_t)slot;
    else s->failed = true;
}

static void add_contact(PeWorld *w, Sink *s, int a, int b, float nx, float ny, float k)
{
    const PeBody *A = &w->body[a], *B = &w->body[b];
    float approach = (B->vx - A->vx) * nx + (B->vy - A->vy) * ny;
    float gap = (B->x - A->x) * nx + (B->y - A->y) * ny + k;

    /* An impact on a sleeping body wakes its pile. Gentle contacts don't: until
     * the push gets heavy (see pe__sleep_update) the pile acts as solid ground. */
    if (approach < -0.5f && gap + approach * PE_DT < 0) {
        if (a < PE_MAX_BODIES && (w->flags[a] & PE_ASLEEP)) wake_body(w, s, a);
        if (w->flags[b] & PE_ASLEEP) wake_body(w, s, b);
    }
    /* Falling onto something fixed: add the speed gravity gives before impact. */
    if (A->invMass == 0 && approach < 0)
        approach += (w->gravityX * nx + w->gravityY * ny) *
                    pe_minf(pe_maxf(gap, 0) / -approach, PE_DT);

    if (s->count >= s->room) {
        if (s->strict) s->failed = true;
        else s->dropped++;
        return;
    }
    PeContact *c = &s->out[s->count++];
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
    if (s->groups) s->groups[pe__group_of(w, a, b)]++;
}

/* The grid's copy of a body is enough to rule out nearly all pairs. */
static inline void meet_pair(PeWorld *w, Sink *s, int i, int j, const PeGridItem *p,
                             const PeGridItem *q)
{
    float rs = p->r + q->r, nx, ny;
    if (!circles_meet(q->x - p->x, q->y - p->y, rs, q->vx - p->vx, q->vy - p->vy, &nx, &ny)) return;
    if (w->flags[i] & w->flags[j] & PE_ASLEEP) return;
    if (!(w->mask[i] & w->category[j]) || !(w->mask[j] & w->category[i])) return;
    if (i < j) add_contact(w, s, i, j, nx, ny, -rs);
    else add_contact(w, s, j, i, -nx, -ny, -rs);
}

/* A quick test that most candidates fail; |x| + |y| is a cheap bound on length. */
static inline void try_pair(PeWorld *w, Sink *s, int i, int j, const PeGridItem *p,
                            const PeGridItem *q)
{
    float dx = q->x - p->x, dy = q->y - p->y;
    float closing = (fabsf(q->vx - p->vx) + fabsf(q->vy - p->vy)) * PE_DT;
    float reach = p->r + q->r + PE_SKIN + closing;
    if (dx * dx + dy * dy < reach * reach) meet_pair(w, s, i, j, p, q);
}

static void meet_segment(PeWorld *w, Sink *s, int seg, int i)
{
    const PeSegment *g = &w->segment[seg];
    float nx, ny, qx, qy;
    if (segment_meets(g, &w->body[i], &nx, &ny, &qx, &qy))
        add_contact(w, s, PE_FIRST_SEGMENT + seg, i, nx, ny, -(qx * nx + qy * ny) - w->body[i].radius);
}

static void wall_contacts(PeWorld *w, Sink *s, int i)
{
    const PeBody *b = &w->body[i];
    float r = b->radius, e = r + STATIC_REACH;
    if (b->x < e) add_contact(w, s, PE_WALL_LEFT, i, 1, 0, -r);
    if (b->x > w->width - e) add_contact(w, s, PE_WALL_RIGHT, i, -1, 0, w->width - r);
    if (b->y < e) add_contact(w, s, PE_WALL_FLOOR, i, 0, 1, -r);
    if (b->y > w->height - e) add_contact(w, s, PE_WALL_CEILING, i, 0, -1, w->height - r);
}

/* Bodies of level g near segment seg, in grid columns cfirst to clast - 1. */
static void segment_contacts(PeWorld *w, Sink *s, int seg, const PeGridLevel *g, int cfirst,
                             int clast)
{
    const PeSegment *q = &w->segment[seg];
    float e = g->maxRadius + STATIC_REACH;
    int c0 = pe__col(g, pe_minf(q->ax, q->bx) - e), c1 = pe__col(g, pe_maxf(q->ax, q->bx) + e);
    if (c0 < cfirst) c0 = cfirst;
    if (c1 > clast - 1) c1 = clast - 1;
    for (int c = c0; c <= c1; c++) {
        int r0, r1;
        if (!pe__column_rows(g, q->ax, q->ay, q->bx, q->by, e, c, &r0, &r1)) continue;
        for (int r = r0; r <= r1; r++) {
            int cell = g->first + r * g->cols + c;
            if (!w->cellAwake[cell]) continue;
            for (int at = w->cellStart[cell]; at < w->cellStart[cell + 1]; at++)
                if (!(w->flags[w->gridId[at]] & PE_ASLEEP)) meet_segment(w, s, seg, w->gridId[at]);
        }
    }
}

/* ---- finding pairs ---- */

/* Pairs of one level in the same or neighbouring cells, for the pairs whose lower left
 * cell is in columns cfirst to clast - 1. */
static void near_pairs(PeWorld *w, Sink *s, const PeGridLevel *g, int cfirst, int clast)
{
    const PeGridItem *item = w->gridItem;
    const uint16_t *id = w->gridId, *start = w->cellStart;
    int cols = g->cols, rows = g->rows;
    for (int r = 0; r < rows; r++) {
        for (int c = cfirst; c < clast; c++) {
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
                for (int j = i + 1; j < e1; j++) try_pair(w, s, id[i], id[j], &item[i], &item[j]);
                for (int j = u0; j < u1; j++) try_pair(w, s, id[i], id[j], &item[i], &item[j]);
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
static void path_pairs(PeWorld *w, Sink *s, int at, const PeGridLevel *g, const Range *v, bool far)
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
                try_pair(w, s, i, w->gridId[j], p, q);
            }
        }
    }
}


/* ---- the plain search ---- */

/* A pair can only outrun its neighbourhood if one of the two covers half of the
 * distance, so slow bodies need no search of their own. */
static float fast_speed2(void)
{
    const float half = PE_PAIR_REACH / (2 * PE_DT);
    return half * half;
}

static void find_banded(PeWorld *w);

void pe__find_contacts(PeWorld *w)
{
    w->bandsReady = false;
    if (w->bands > 0) {
        find_banded(w);
        return;
    }
    Sink s = {.out = w->contact, .room = PE_MAX_CONTACTS - w->parkedCount};
    for (int n = 0; n < w->awakeCount; n++) wall_contacts(w, &s, w->awake[n]);
    for (int q = 0; q < w->segmentCount; q++)
        for (int l = 0; l < PE_GRID_LEVELS; l++)
            if (w->segment[q].active && w->level[l].count > 0)
                segment_contacts(w, &s, q, &w->level[l], 0, w->level[l].cols);

    const float fast2 = fast_speed2();
    Range v = {0, 0, 0, 0};
    bool ranged = false;
    for (int l = 0, first = 0; l < PE_GRID_LEVELS; l++) {
        const PeGridLevel *g = &w->level[l];
        int end = first + g->count;
        if (g->count > 0) near_pairs(w, &s, g, 0, g->cols);
        if (!ranged && g->count > 0 && (l > 0 || w->topSpeed2 >= fast2)) {
            v = velocity_range(w);
            ranged = true;
        }
        if (w->topSpeed2 >= fast2)
            for (int at = first; at < end; at++)
                if (speed2(&w->gridItem[at]) >= fast2) path_pairs(w, &s, at, g, &v, true);
        for (int k = 0; k < l; k++) /* the bigger circle looks for the smaller ones */
            if (w->level[k].count > 0)
                for (int at = first; at < end; at++) path_pairs(w, &s, at, &w->level[k], &v, false);
        first = end;
    }
    w->contactCount = s.count;
    w->stats.droppedContacts = s.dropped;
}

void pe__find_contacts_brute(PeWorld *w)
{
    w->bandsReady = false;
    Sink s = {.out = w->contact, .room = PE_MAX_CONTACTS - w->parkedCount};
    for (int n = 0; n < w->bodyCount; n++)
        for (int m = n + 1; m < w->bodyCount; m++)
            meet_pair(w, &s, w->gridId[n], w->gridId[m], &w->gridItem[n], &w->gridItem[m]);
    for (int n = 0; n < w->awakeCount; n++) wall_contacts(w, &s, w->awake[n]);
    for (int q = 0; q < w->segmentCount; q++)
        for (int n = 0; n < w->awakeCount; n++)
            if (w->segment[q].active) meet_segment(w, &s, q, w->awake[n]);
    w->contactCount = s.count;
    w->stats.droppedContacts = s.dropped;
}

/* ---- band mode ---- */

/* Everything the plain search does, limited to the grid columns and awake bodies of
 * one band. Every column and every awake body is in exactly one band, so the bands
 * together find exactly the plain search's contacts, only in another order. */
static void search_band(PeWorld *w, Sink *s, int band, const Range *v)
{
    for (int n = w->bandBodyStart[band]; n < w->bandBodyStart[band + 1]; n++)
        wall_contacts(w, s, w->bandBody[n]);
    for (int q = 0; q < w->segmentCount; q++)
        for (int l = 0; l < PE_GRID_LEVELS; l++)
            if (w->segment[q].active && w->level[l].count > 0)
                segment_contacts(w, s, q, &w->level[l], w->bandColumn[l][band],
                                 w->bandColumn[l][band + 1]);

    const float fast2 = fast_speed2();
    for (int l = 0; l < PE_GRID_LEVELS && !s->failed; l++) {
        const PeGridLevel *g = &w->level[l];
        int c0 = w->bandColumn[l][band], c1 = w->bandColumn[l][band + 1];
        if (g->count == 0 || c0 == c1) continue;
        near_pairs(w, s, g, c0, c1);
        /* The band's items of this level, row by row: cells c0 to c1 - 1 of a row are
         * next to each other in the grid. */
        if (w->topSpeed2 >= fast2)
            for (int r = 0; r < g->rows; r++) {
                int row = g->first + r * g->cols;
                for (int at = w->cellStart[row + c0]; at < w->cellStart[row + c1]; at++)
                    if (speed2(&w->gridItem[at]) >= fast2) path_pairs(w, s, at, g, v, true);
            }
        for (int k = 0; k < l; k++) {
            if (w->level[k].count == 0) continue;
            for (int r = 0; r < g->rows; r++) {
                int row = g->first + r * g->cols;
                for (int at = w->cellStart[row + c0]; at < w->cellStart[row + c1]; at++)
                    path_pairs(w, s, at, &w->level[k], v, false);
            }
        }
    }
}

/* One thread's bands, each in its own stretch of w->found. Everything the search reads
 * stays unchanged until it ends; it writes only its band's entries. */
static void search_bands(PeWorld *w, const void *arg, int first, int last)
{
    const Range *v = arg;
    for (int b = first; b < last; b++) {
        memset(w->foundGroups[b], 0, sizeof w->foundGroups[b]);
        Sink s = {.out = w->found + w->foundStart[b], .room = w->foundRoom[b], .strict = true,
                  .wake = w->foundWake[b], .groups = w->foundGroups[b]};
        search_band(w, &s, b, v);
        w->foundCount[b] = s.count;
        w->foundWakes[b] = s.wakes;
        w->foundFailed[b] = s.failed;
    }
}

/* The same on one thread: bands follow each other in w->found, and sleepers are woken
 * at once. Returns the contacts that did not fit. */
static int search_bands_alone(PeWorld *w, const Range *v)
{
    const int room = (int)(sizeof w->found / sizeof w->found[0]);
    int used = 0, dropped = 0;
    for (int b = 0; b < w->bands; b++) {
        memset(w->foundGroups[b], 0, sizeof w->foundGroups[b]);
        Sink s = {.out = w->found + used, .room = room - used, .groups = w->foundGroups[b]};
        search_band(w, &s, b, v);
        w->foundStart[b] = used;
        w->foundCount[b] = s.count;
        used += s.count;
        dropped += s.dropped;
    }
    return dropped;
}

/* Splits w->found between the bands for the threaded search, by guessing each band's
 * contacts from its bodies and from what it found last step. A wrong guess costs a
 * second search on one thread, never a different result. */
static void plan_rooms(PeWorld *w)
{
    const int64_t room = (int64_t)(sizeof w->found / sizeof w->found[0]);
    int64_t want[PE_MAX_BANDS], sum = 0;
    for (int b = 0; b < w->bands; b++) {
        int64_t bodies = w->bandBodyStart[b + 1] - w->bandBodyStart[b], last = w->foundCount[b];
        want[b] = (last + last / 4 > 4 * bodies ? last + last / 4 : 4 * bodies) + 64;
        sum += want[b];
    }
    int64_t below = 0;
    for (int b = 0; b < w->bands; b++) {
        w->foundStart[b] = (int)(room * below / sum);
        below += want[b];
        w->foundRoom[b] = (int)(room * below / sum) - w->foundStart[b];
    }
}

/* Moves one thread's bands from w->found into w->contact, sorted by solver group. Within
 * a group, contacts keep the order of the bands and of the search. */
static void place_bands(PeWorld *w, const void *arg, int first, int last)
{
    (void)arg;
    int groups = 2 * w->bands;
    for (int b = first; b < last; b++) {
        int at[PE_MAX_GROUPS];
        for (int g = 0; g < groups; g++) {
            at[g] = w->groupStart[g];
            for (int e = 0; e < b; e++) at[g] += w->foundGroups[e][g];
        }
        const PeContact *c = w->found + w->foundStart[b];
        for (int i = 0; i < w->foundCount[b]; i++) w->contact[at[pe__group_of(w, c[i].a, c[i].b)]++] = c[i];
    }
}

/* Band mode's pe__find_contacts(). */
static void find_banded(PeWorld *w)
{
    pe__bands_build(w);
    Range v = {0, 0, 0, 0};
    bool ranged = w->topSpeed2 >= fast_speed2();
    for (int l = 1; l < PE_GRID_LEVELS; l++) ranged |= w->level[l].count > 0;
    if (ranged) v = velocity_range(w); /* the same numbers the plain search works out */

    int dropped = 0;
    bool done = false;
    if (w->usingPool) {
        plan_rooms(w);
        pe__parallel_parts(w, search_bands, &v, w->bandPart);
        done = true;
        for (int b = 0; b < w->bands; b++) done &= !w->foundFailed[b];
        if (done)
            for (int b = 0; b < w->bands; b++)
                for (int i = 0; i < w->foundWakes[b]; i++) pe__flag_wake(w, w->foundWake[b][i]);
    }
    if (!done) dropped = search_bands_alone(w, &v);

    /* Keep the contacts that fit, the first ones in band order, as the plain search keeps
     * the first ones it finds. */
    int room = PE_MAX_CONTACTS - w->parkedCount, total = 0;
    for (int b = 0; b < w->bands; b++) {
        int keep = pe_clampi(room - total, 0, w->foundCount[b]);
        if (keep < w->foundCount[b]) {
            dropped += w->foundCount[b] - keep;
            w->foundCount[b] = keep;
            memset(w->foundGroups[b], 0, sizeof w->foundGroups[b]);
            const PeContact *c = w->found + w->foundStart[b];
            for (int i = 0; i < keep; i++) w->foundGroups[b][pe__group_of(w, c[i].a, c[i].b)]++;
        }
        total += w->foundCount[b];
    }

    int groups = 2 * w->bands;
    w->groupStart[0] = 0;
    for (int g = 0; g < groups; g++) {
        int n = 0;
        for (int b = 0; b < w->bands; b++) n += w->foundGroups[b][g];
        w->groupStart[g + 1] = w->groupStart[g] + n;
    }
    pe__parallel_parts(w, place_bands, NULL, w->bandPart);
    w->contactCount = total;
    w->stats.droppedContacts = dropped;
    w->bandsReady = true;
}
