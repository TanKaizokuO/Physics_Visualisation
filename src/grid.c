/* Uniform grid. Every body is stored in the one cell holding its centre. Cells
 * are wide enough that anything a body can touch this step is in a neighbour. */
#include "internal.h"

#include <math.h>
#include <string.h>

int pe__col(const PeWorld *w, float x)
{
    return pe_clampi((int)floorf(x * (1.0f / PE_CELL)), 0, w->cols - 1);
}

int pe__row(const PeWorld *w, float y)
{
    return pe_clampi((int)floorf(y * (1.0f / PE_CELL)), 0, w->rows - 1);
}

void pe__grid_build(PeWorld *w)
{
    int cells = w->cols * w->rows;
    memset(w->cellStart, 0, (size_t)(cells + 1) * sizeof w->cellStart[0]);
    memset(w->cellAwake, 0, (size_t)cells);

    for (int i = 0; i < w->slotCount; i++) {
        if (!(w->flags[i] & PE_ALIVE)) continue;
        int c = pe__row(w, w->body[i].y) * w->cols + pe__col(w, w->body[i].x);
        w->cellOf[i] = (uint16_t)c;
        w->cellStart[c]++;
        if (!(w->flags[i] & PE_ASLEEP)) w->cellAwake[c] = 1;
    }
    uint16_t sum = 0;
    for (int c = 0; c <= cells; c++) {
        sum = (uint16_t)(sum + w->cellStart[c]);
        w->cellStart[c] = sum; /* end of the cell; the fill below walks it back */
    }
    for (int i = w->slotCount - 1; i >= 0; i--) {
        if (!(w->flags[i] & PE_ALIVE)) continue;
        const PeBody *b = &w->body[i];
        int at = --w->cellStart[w->cellOf[i]];
        w->gridId[at] = (uint16_t)i;
        w->gridItem[at] = (PeGridItem){b->x, b->y, b->radius,
                                       sqrtf(b->vx * b->vx + b->vy * b->vy) * PE_DT};
    }
    w->gridStale = false;
}

void pe__grid_refresh(PeWorld *w)
{
    if (w->gridStale) pe__grid_build(w);
}

/* Which rows of grid column `col` lie within `e` of segment a-b? Visiting the
 * columns in turn covers a fattened segment without visiting a cell twice. */
bool pe__column_rows(const PeWorld *w, float ax, float ay, float bx, float by, float e,
                     int col, int *r0, int *r1)
{
    float x0 = (float)col * PE_CELL - e, x1 = (float)(col + 1) * PE_CELL + e;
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
    *r0 = pe__row(w, pe_minf(ya, yb) - e);
    *r1 = pe__row(w, pe_maxf(ya, yb) + e);
    return true;
}
