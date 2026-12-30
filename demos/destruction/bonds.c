/* bonds.c: bonded circles on the circle engine; see bonds.h. */
#include "bonds.h"

#include <math.h>
#include <string.h>

void dx_bonds_reset(DxBonds *b)
{
    memset(b, 0, sizeof *b);
}

int dx_lattice(PeWorld *w, float x0, float y0, int cols, int rows, float r, int material, DxCellFn cell,
               void *ctx, PeId *out, int max)
{
    const float row = r * 1.7320508f; /* 2 r sin 60 deg */
    int n = 0;
    for (int j = 0; j < rows; j++) {
        const int odd = j & 1, count = odd ? cols - 1 : cols;
        for (int i = 0; i < count; i++) {
            const int m = cell ? cell(i, j, ctx) : material;
            if (m < 0) continue;
            if (n >= max) return n;
            PeBodyDef d = pe_body_def(x0 + 2.0f * r * (float)i + (odd ? r : 0.0f), y0 + row * (float)j, r);
            d.material = (uint8_t)m;
            PeId id = pe_spawn(w, &d);
            if (id == 0) return n;
            out[n++] = id;
        }
    }
    return n;
}

int dx_bond_all(PeWorld *w, DxBonds *b, const PeId *ids, int n, float breakForce)
{
    int made = 0;
    for (int p = 0; p < n; p++) {
        const PeBody *A = pe_get(w, ids[p]);
        if (!A) continue;
        for (int q = p + 1; q < n; q++) {
            const PeBody *B = pe_get(w, ids[q]);
            if (!B) continue;
            const float dx = B->x - A->x, dy = B->y - A->y, reach = A->radius + B->radius + DX_BOND_REACH;
            if (dx * dx + dy * dy > reach * reach) continue;
            if (b->count >= DX_MAX_BONDS) return made;
            /* length 0 = the current distance; breakForce 0 in the engine: this
             * file does the breaking (see bonds.h). */
            PeLinkDef def = {.a = ids[p], .b = ids[q], .length = 0.0f, .kind = PE_LINK_SPRING,
                             .hertz = DX_BOND_HERTZ, .damping = DX_BOND_DAMPING, .breakForce = 0.0f};
            PeId link = pe_add_link(w, &def);
            if (link == 0) return made;
            const int k = b->count++;
            b->link[k] = link;
            b->a[k] = ids[p];
            b->b[k] = ids[q];
            b->breakForce[k] = breakForce > 0.0f ? breakForce : 0.0f;
            b->load[k] = 0.0f;
            b->live[k] = 1;
            b->alive++;
            made++;
        }
    }
    return made;
}

float dx_substep(const PeWorld *w)
{
    int s = w->substeps < 1 ? 1 : w->substeps > 16 ? 16 : w->substeps; /* as pe__solve clamps it */
    return PE_DT / (float)s;
}

void dx_measure(const PeWorld *w, DxBonds *b)
{
    const float invH = 1.0f / dx_substep(w);
    for (int k = 0; k < b->count; k++) {
        if (!b->live[k]) continue;
        const PeLink *l = pe_get_link(w, b->link[k]);
        if (!l) { /* gone with one of its circles */
            b->live[k] = 0;
            b->alive--;
            continue;
        }
        if (pe_is_asleep(w, b->a[k]) && pe_is_asleep(w, b->b[k])) continue;
        b->load[k] = l->peak * invH;
    }
}

int dx_break(PeWorld *w, DxBonds *b)
{
    int n = 0;
    for (int k = 0; k < b->count; k++) {
        if (!b->live[k] || b->breakForce[k] <= 0.0f || !(b->load[k] > b->breakForce[k])) continue;
        pe_remove_link(w, b->link[k]);
        b->live[k] = 0;
        b->alive--;
        b->broken++;
        n++;
    }
    return n;
}

void dx_set_strength(DxBonds *b, float breakForce)
{
    if (!(breakForce > 0.0f)) return;
    for (int k = 0; k < b->count; k++)
        if (b->breakForce[k] > 0.0f) b->breakForce[k] = breakForce;
}

/* ---- The strip test ---------------------------------------------------------------- */

static int slot_of(PeId id) { return (int)(id & 0xFFFFu); }

typedef struct StripMats { int light, heavy; } StripMats;

static int strip_cell(int i, int j, void *ctx)
{
    (void)i;
    const StripMats *m = ctx;
    return j < DX_STRIP_GRIP ? m->heavy : m->light;
}

static int strip_row(float y, float y0)
{
    return (int)floorf((y - y0) / DX_ROW + 0.5f);
}

/* Turns bond k into a rod of its current length that never breaks. It stays in
 * the bond table, so dx_strip_attached() still follows it. */
static void hold_length(PeWorld *w, DxBonds *b, int k)
{
    pe_remove_link(w, b->link[k]);
    PeLinkDef rod = {.a = b->a[k], .b = b->b[k], .length = 0.0f, .kind = PE_LINK_ROD, .breakForce = 0.0f};
    b->link[k] = pe_add_link(w, &rod);
    b->breakForce[k] = 0.0f;
}

int dx_strip_build(PeWorld *w, DxBonds *b, DxStrip *s, float x0, float y0, int light, int heavy,
                   float breakForce)
{
    s->n = 0;
    s->topCount = 0;
    s->hung = 0.0;
    memset(s->reached, 0, sizeof s->reached);
    dx_bonds_reset(b);
    StripMats m = {light, heavy};
    const int n = dx_lattice(w, x0, y0, DX_STRIP_COLS, DX_STRIP_ROWS, DX_RADIUS, 0, strip_cell, &m, s->ids,
                             DX_STRIP_MAX);
    s->n = n;
    for (int k = 0; k < n; k++) s->row[k] = (uint8_t)strip_row(pe_get(w, s->ids[k])->y, y0);
    dx_bond_all(w, b, s->ids, n, breakForce);

    /* Grip bonds never break; even rows keep their length; note the bonds
     * across the interface under the top row, which carries the most weight. */
    for (int k = 0; k < b->count; k++) {
        const PeBody *A = pe_get(w, b->a[k]), *B = pe_get(w, b->b[k]);
        const int ra = strip_row(A->y, y0), rb = strip_row(B->y, y0);
        if (ra < DX_STRIP_GRIP && rb < DX_STRIP_GRIP) b->breakForce[k] = 0.0f;
        if (ra == rb && ra % 2 == 0) hold_length(w, b, k);
        const int lo = ra < rb ? ra : rb, hi = ra < rb ? rb : ra;
        if (lo == DX_STRIP_ROWS - 2 && hi == DX_STRIP_ROWS - 1 && s->topCount < DX_STRIP_TOP_MAX) {
            const double dx = B->x - A->x, dy = B->y - A->y;
            s->top[s->topCount] = k;
            s->topDy[s->topCount] = fabs(dy);
            s->topLen[s->topCount] = sqrt(dx * dx + dy * dy);
            s->topCount++;
        }
    }

    /* Hang the top row from fixed points: two rods per circle, in a V, so it
     * cannot swing. These are ordinary engine links, not bonds. */
    for (int k = 0; k < n; k++) {
        const PeBody *p = pe_get(w, s->ids[k]);
        if (s->row[k] < DX_STRIP_ROWS - 1) {
            s->hung += pe_mass(w, s->ids[k]);
            continue;
        }
        for (int side = -1; side <= 1; side += 2) {
            PeLinkDef rod = {.a = 0, .b = s->ids[k], .anchorX = p->x + 0.2f * (float)side, .anchorY = p->y + 0.3f,
                             .length = 0.0f, .kind = PE_LINK_ROD, .breakForce = 0.0f};
            pe_add_link(w, &rod);
        }
    }
    return n;
}

double dx_strip_reference(const DxBonds *b, const DxStrip *s)
{
    double reference = 0.0;
    for (int i = 0; i < s->topCount; i++)
        if (s->topLen[i] > 0.0) reference += b->breakForce[s->top[i]] * s->topDy[i] / s->topLen[i];
    return reference;
}

double dx_strip_top_force(const PeWorld *w, const DxBonds *b, const DxStrip *s)
{
    double f = 0.0;
    for (int i = 0; i < s->topCount; i++) {
        const int k = s->top[i];
        if (!b->live[k]) continue;
        const PeBody *A = pe_get(w, b->a[k]), *B = pe_get(w, b->b[k]);
        if (!A || !B) continue;
        const double dx = B->x - A->x, dy = B->y - A->y, len = sqrt(dx * dx + dy * dy);
        if (len > 0.0) f += b->load[k] * fabs(dy) / len;
    }
    return f;
}

int dx_strip_attached(const DxBonds *b, DxStrip *s)
{
    memset(s->reached, 0, sizeof s->reached);
    for (int k = 0; k < s->n; k++)
        if (s->row[k] >= DX_STRIP_ROWS - 1) s->reached[slot_of(s->ids[k])] = 1;
    for (int changed = 1; changed;) {
        changed = 0;
        for (int k = 0; k < b->count; k++) {
            if (!b->live[k]) continue;
            const int sa = slot_of(b->a[k]), sb = slot_of(b->b[k]);
            if (s->reached[sa] != s->reached[sb]) {
                s->reached[sa] = s->reached[sb] = 1;
                changed = 1;
            }
        }
    }
    for (int k = 0; k < s->n; k++)
        if (!s->reached[slot_of(s->ids[k])] && s->row[k] < DX_STRIP_GRIP) return 0;
    return 1;
}

double dx_strip_mass(const PeWorld *w, const DxStrip *s, int reached)
{
    double m = 0.0;
    for (int k = 0; k < s->n; k++)
        if (s->row[k] < DX_STRIP_ROWS - 1 && (s->reached[slot_of(s->ids[k])] != 0) == (reached != 0))
            m += pe_mass(w, s->ids[k]);
    return m;
}
