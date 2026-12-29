/* bonds.c: bonded circles on the circle engine; see bonds.h. */
#include "bonds.h"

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
