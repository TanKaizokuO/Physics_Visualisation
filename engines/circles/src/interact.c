/* Everything a user does to the world between steps: links, queries, dragging. */
#include "internal.h"

#include <math.h>

/* ---- links ---- */

static int link_slot(const PeWorld *w, PeId id)
{
    uint32_t i = id & 0xFFFF;
    if (id == 0 || i >= (uint32_t)w->linkSlots) return -1;
    return w->link[i].active && w->link[i].gen == id >> 16 ? (int)i : -1;
}

PeId pe_add_link(PeWorld *w, const PeLinkDef *def)
{
    int a = pe__slot(w, def->a), b = pe__slot(w, def->b);
    if (b < 0 || a == b || (def->a != 0 && a < 0)) return 0;
    int i = 0;
    while (i < w->linkSlots && w->link[i].active) i++;
    if (i == PE_MAX_LINKS) return 0;
    if (i == w->linkSlots) w->linkSlots++;

    PeLink *l = &w->link[i];
    uint16_t gen = (uint16_t)(l->gen == 0xFFFF ? 1 : l->gen + 1);
    *l = (PeLink){.b = (uint16_t)b, .gen = gen, .kind = (uint8_t)def->kind, .active = true,
                  .length = def->length, .hertz = def->hertz, .damping = def->damping,
                  .breakForce = def->breakForce};
    if (a < 0) { /* a wall slot sits still at the origin, so it can carry an anchor */
        l->a = PE_WALL_LEFT;
        l->ox = def->anchorX;
        l->oy = def->anchorY;
    } else {
        l->a = (uint16_t)a;
        pe__flag_wake(w, a);
    }
    pe__flag_wake(w, b);
    pe__wake_flagged(w);
    if (l->length <= 0) {
        /* UP-5: sqrtf rather than hypotf, whose rounding differs between C libraries
         * (native against web). This changed the state hashes once. */
        const PeBody *A = &w->body[l->a], *B = &w->body[b];
        float dx = B->x - A->x - l->ox, dy = B->y - A->y - l->oy;
        l->length = sqrtf(dx * dx + dy * dy);
    }
    return ((uint32_t)gen << 16) | (uint32_t)i;
}

bool pe_remove_link(PeWorld *w, PeId id)
{
    int i = link_slot(w, id);
    if (i < 0) return false;
    PeLink *l = &w->link[i];
    if (l->a < PE_MAX_BODIES) pe__flag_wake(w, l->a);
    pe__flag_wake(w, l->b);
    pe__wake_flagged(w);
    l->active = false;
    return true;
}

const PeLink *pe_get_link(const PeWorld *w, PeId id)
{
    int i = link_slot(w, id);
    return i < 0 ? NULL : &w->link[i];
}

/* ---- queries ---- */

#define ROUNDING 0.001f /* widens searches so that rounding can't lose a circle */

int pe_query_circle(PeWorld *w, float x, float y, float r, PeId *out, int max)
{
    pe__grid_refresh(w);
    int n = 0;
    for (int l = 0; l < PE_GRID_LEVELS; l++) {
        const PeGridLevel *g = &w->level[l];
        if (g->count == 0) continue;
        float e = r + g->maxRadius + ROUNDING;
        int c0 = pe__col(g, x - e), c1 = pe__col(g, x + e);
        int r0 = pe__row(g, y - e), r1 = pe__row(g, y + e);
        for (int row = r0; row <= r1; row++) {
            const uint16_t *start = &w->cellStart[g->first + row * g->cols];
            for (int at = start[c0]; at < start[c1 + 1]; at++) {
                const PeGridItem *q = &w->gridItem[at];
                float dx = q->x - x, dy = q->y - y, s = r + q->r;
                if (dx * dx + dy * dy > s * s) continue;
                if (n == max) return n;
                out[n++] = pe_id_at(w, w->gridId[at]);
            }
        }
    }
    return n;
}

PeId pe_pick(PeWorld *w, float x, float y)
{
    PeId found[16];
    int n = pe_query_circle(w, x, y, 0, found, 16);
    PeId best = 0;
    float bestD = INFINITY;
    for (int i = 0; i < n; i++) {
        const PeBody *b = pe_get(w, found[i]);
        float dx = b->x - x, dy = b->y - y, d = sqrtf(dx * dx + dy * dy); /* UP-5, as above */
        if (d < bestD) {
            bestD = d;
            best = found[i];
        }
    }
    return best;
}

/* Where does p + t*d first enter the circle? Rays that start inside miss it. */
static float ray_circle(float px, float py, float dx, float dy, float r)
{
    float a = dx * dx + dy * dy, b = px * dx + py * dy, c = px * px + py * py - r * r;
    if (c < 0 || b >= 0) return INFINITY;
    float disc = b * b - a * c;
    return disc < 0 ? INFINITY : (-b - sqrtf(disc)) / a;
}

bool pe_raycast(PeWorld *w, float x0, float y0, float x1, float y1, PeRayHit *hit)
{
    float dx = x1 - x0, dy = y1 - y0, best = 1;
    bool found = false;
    if (dx == 0 && dy == 0) return false;
    pe__grid_refresh(w);

    for (int l = 0; l < PE_GRID_LEVELS; l++) {
        const PeGridLevel *g = &w->level[l];
        if (g->count == 0) continue;
        float e = g->maxRadius + ROUNDING;
        int c0 = pe__col(g, pe_minf(x0, x1) - e), c1 = pe__col(g, pe_maxf(x0, x1) + e);
        for (int c = c0; c <= c1; c++) {
            int r0, r1;
            if (!pe__column_rows(g, x0, y0, x1, y1, e, c, &r0, &r1)) continue;
            for (int r = r0; r <= r1; r++) {
                int cell = g->first + r * g->cols + c;
                for (int at = w->cellStart[cell]; at < w->cellStart[cell + 1]; at++) {
                    const PeGridItem *q = &w->gridItem[at];
                    float t = ray_circle(x0 - q->x, y0 - q->y, dx, dy, q->r);
                    if (t > best || (found && t == best)) continue;
                    best = t;
                    found = true;
                    *hit = (PeRayHit){.body = pe_id_at(w, w->gridId[at]), .segment = -1,
                                      .nx = (x0 + dx * t - q->x) / q->r,
                                      .ny = (y0 + dy * t - q->y) / q->r};
                }
            }
        }
    }
    for (int i = 0; i < w->segmentCount; i++) {
        const PeSegment *s = &w->segment[i];
        if (!s->active) continue;
        float ex = s->bx - s->ax, ey = s->by - s->ay;
        float den = dx * ey - dy * ex;
        if (den == 0) continue;
        float qx = s->ax - x0, qy = s->ay - y0;
        float t = (qx * ey - qy * ex) / den, u = (qx * dy - qy * dx) / den;
        if (t < 0 || t > best || u < 0 || u > 1) continue;
        float len = sqrtf(ex * ex + ey * ey), side = den > 0 ? -1.0f : 1.0f;
        best = t;
        found = true;
        *hit = (PeRayHit){.body = 0, .segment = i, .nx = side * ey / len, .ny = -side * ex / len};
    }
    if (found) {
        hit->fraction = best;
        hit->x = x0 + dx * best;
        hit->y = y0 + dy * best;
    }
    return found;
}

void pe_explode(PeWorld *w, float x, float y, float r, float speed)
{
    if (!(r > 0)) return;
    /* Wake everything first: a sleeper's velocity must not be touched. */
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < w->slotCount; i++) {
            if (!(w->flags[i] & PE_ALIVE)) continue;
            PeBody *b = &w->body[i];
            float dx = b->x - x, dy = b->y - y, d = sqrtf(dx * dx + dy * dy);
            if (d >= r) continue;
            if (pass == 0) {
                pe__flag_wake(w, i);
            } else if (d > 1e-6f) {
                float kick = speed * (1 - d / r) / d;
                b->vx += dx * kick;
                b->vy += dy * kick;
            }
        }
        pe__wake_flagged(w);
    }
    w->gridStale = true;
}

/* ---- dragging ---- */

bool pe_drag_begin(PeWorld *w, PeId id, float tx, float ty)
{
    int slot = pe__slot(w, id);
    if (slot < 0) return false;
    pe__flag_wake(w, slot);
    pe__wake_flagged(w);
    w->drag.active = true;
    w->drag.slot = (uint16_t)slot;
    w->drag.jx = w->drag.jy = 0;
    pe_drag_move(w, tx, ty);
    return true;
}

void pe_drag_move(PeWorld *w, float tx, float ty)
{
    w->drag.tx = pe_maxf(0, pe_minf(tx, w->width));
    w->drag.ty = pe_maxf(0, pe_minf(ty, w->height));
}

void pe_drag_end(PeWorld *w)
{
    w->drag.active = false;
}
