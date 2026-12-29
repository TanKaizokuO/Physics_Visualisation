/* Layered uniform grid. Each level holds the circles of one size range, stored in
 * the one cell with their centre. Cells are wide enough that two circles of the
 * same level that meet this step are in neighbouring cells, unless they close by
 * more than PE_PAIR_REACH. A world of similar circles only ever touches one level. */
#include "internal.h"

#include <math.h>
#include <string.h>

static const float level_radius[PE_GRID_LEVELS] = {PE_SMALL_RADIUS, 0.45f, 1.0f, PE_MAX_RADIUS};

bool pe__grid_init(PeWorld *w)
{
    int first = 0;
    for (int l = 0; l < PE_GRID_LEVELS; l++) {
        PeGridLevel *g = &w->level[l];
        float cell = PE_CELL_FOR(level_radius[l]);
        float cols = ceilf(w->width / cell), rows = ceilf(w->height / cell);
        if (cols * rows > (float)(l == 0 ? PE_MAX_CELLS : PE_GRID_CELLS - first)) return false;
        *g = (PeGridLevel){.cell = cell, .invCell = 1.0f / cell, .maxRadius = level_radius[l],
                           .cols = (int)cols, .rows = (int)rows, .first = first};
        first += g->cols * g->rows;
    }
    return true;
}

void pe__grid_build(PeWorld *w)
{
    const PeGridLevel *last = &w->level[PE_GRID_LEVELS - 1];
    int cells = last->first + last->cols * last->rows;
    memset(w->cellStart, 0, (size_t)(cells + 1) * sizeof w->cellStart[0]);
    memset(w->cellAwake, 0, (size_t)cells);
    for (int l = 0; l < PE_GRID_LEVELS; l++) w->level[l].count = 0;

    for (int i = 0; i < w->slotCount; i++) {
        if (!(w->flags[i] & PE_ALIVE)) continue;
        PeGridLevel *g = w->level;
        while (w->body[i].radius > g->maxRadius) g++;
        g->count++;
        int c = g->first + pe__row(g, w->body[i].y) * g->cols + pe__col(g, w->body[i].x);
        w->cellOf[i] = (uint16_t)c;
        w->cellStart[c]++;
        if (!(w->flags[i] & PE_ASLEEP)) w->cellAwake[c] = 1;
    }
    uint16_t sum = 0;
    for (int c = 0; c <= cells; c++) {
        sum = (uint16_t)(sum + w->cellStart[c]);
        w->cellStart[c] = sum; /* end of the cell; the fill below walks it back */
    }
    float top = 0;
    for (int i = w->slotCount - 1; i >= 0; i--) {
        if (!(w->flags[i] & PE_ALIVE)) continue;
        const PeBody *b = &w->body[i];
        int at = --w->cellStart[w->cellOf[i]];
        w->gridId[at] = (uint16_t)i;
        w->gridItem[at] = (PeGridItem){b->x, b->y, b->radius, b->vx, b->vy};
        top = pe_maxf(top, b->vx * b->vx + b->vy * b->vy);
    }
    w->topSpeed2 = top;
    w->gridStale = false;
}

void pe__grid_refresh(PeWorld *w)
{
    if (w->gridStale) pe__grid_build(w);
}

/* Which rows of grid column `col` lie within `e` of segment a-b? Visiting the
 * columns in turn covers a fattened segment without visiting a cell twice. */
bool pe__column_rows(const PeGridLevel *g, float ax, float ay, float bx, float by, float e,
                     int col, int *r0, int *r1)
{
    float x0 = (float)col * g->cell - e, x1 = (float)(col + 1) * g->cell + e;
    float dx = bx - ax, dy = by - ay, t0 = 0, t1 = 1;
    if (fabsf(dx) < 1e-6f) {
        if (ax < x0 || ax > x1) return false;
    } else {
        float ta = (x0 - ax) / dx, tb = (x1 - ax) / dx;
        t0 = pe_maxf(t0, pe_minf(ta, tb));
        t1 = pe_minf(t1, pe_maxf(ta, tb));
        if (t0 > t1) return false;
    }
    float ya = ay + dy * t0, yb = ay + dy * t1;
    *r0 = pe__row(g, pe_minf(ya, yb) - e);
    *r1 = pe__row(g, pe_maxf(ya, yb) + e);
    return true;
}
