#include "fluid.h"
#include <math.h>

static bool is_tank_wall(const Fluid *f, int i) {
    return f->x[i] < 0 || f->x[i] > TANK_W || f->y[i] < 0 || f->y[i] > TANK_H;
}

// True if any particle in [a,b) is closer than d to (x,y).
static bool occupied(const Fluid *f, int a, int b, float x, float y, float d) {
    int hit = 0;
    #pragma omp simd reduction(|:hit)
    for (int i = a; i < b; i++) {
        float dx = f->x[i] - x, dy = f->y[i] - y;
        hit |= dx * dx + dy * dy < d * d;
    }
    return hit;
}

// Fill free spots under the brush. New particles never overlap existing ones.
int pour(Fluid *f, float x, float y, float r) {
    int added = 0, n = (int)(r / DX);
    for (int j = -n; j <= n; j++)
        for (int i = -n; i <= n; i++) {
            float ox = i * DX, oy = j * DX, px = x + ox, py = y + oy;
            if (ox * ox + oy * oy > r * r) continue;
            if (px < DX / 2 || px > TANK_W - DX / 2 || py < DX / 2 || py > TANK_H - DX / 2) continue;
            if (occupied(f, 0, f->nf, px, py, 0.95f * DX)) continue;
            if (occupied(f, MAX_FLUID, MAX_FLUID + f->nw, px, py, 0.95f * DX)) continue;
            if (body_blocks(f, px, py, 0.5f * DX)) continue;
            if (!fluid_add(f, px, py, 0, -2.0f, 0)) return added;
            added++;
        }
    return added;
}

// Solid cells snap to the particle lattice so repeated strokes do not overlap.
int wall_paint(Fluid *f, float x, float y, float r) {
    int added = 0;
    int i0 = (int)floorf((x - r) / DX), i1 = (int)ceilf((x + r) / DX);
    int j0 = (int)floorf((y - r) / DX), j1 = (int)ceilf((y + r) / DX);
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            float px = (i + 0.5f) * DX, py = (j + 0.5f) * DX;
            float dx = px - x, dy = py - y;
            if (dx * dx + dy * dy > r * r) continue;
            if (px < 0 || px > TANK_W || py < 0 || py > TANK_H) continue;
            if (occupied(f, MAX_FLUID, MAX_FLUID + f->nw, px, py, 0.5f * DX)) continue;
            if (body_blocks(f, px, py, 0.5f * DX)) continue;
            if (!fluid_add_wall(f, px, py)) break;
            added++;
        }
    // Fluid caught inside the new solid is removed.
    if (added)
        for (int i = f->nf - 1; i >= 0; i--)
            if (occupied(f, MAX_FLUID, MAX_FLUID + f->nw, f->x[i], f->y[i], 0.7f * DX) &&
                f->x[i] > DX && f->x[i] < TANK_W - DX && f->y[i] > DX && f->y[i] < TANK_H - DX)
                fluid_remove(f, i);
    return added;
}

int wall_erase(Fluid *f, float x, float y, float r) {
    int removed = 0;
    for (int i = MAX_FLUID + f->nw - 1; i >= MAX_FLUID; i--) {
        float dx = f->x[i] - x, dy = f->y[i] - y;
        if (dx * dx + dy * dy < r * r && !is_tank_wall(f, i)) {
            fluid_remove_wall(f, i);
            removed++;
        }
    }
    return removed;
}

// Steer velocities towards a capped target instead of adding raw force, so the
// mouse cannot push the fluid past the speed the timestep was chosen for.
void tool_forces(Fluid *f) {
    const float rate = 40.0f, cap = 6.0f, r2max = f->tool_r * f->tool_r;
    float mvx = f->tool_vx, mvy = f->tool_vy;
    float sp = sqrtf(mvx * mvx + mvy * mvy);
    if (sp > cap) { mvx *= cap / sp; mvy *= cap / sp; }

    for (int i = 0; i < f->nf; i++) {
        float dx = f->x[i] - f->tool_x, dy = f->y[i] - f->tool_y;
        float r2 = dx * dx + dy * dy;
        if (r2 >= r2max) continue;
        float k = rate * (1.0f - r2 / r2max);
        if (f->tool == TOOL_STIR) {
            f->ax[i] += k * (mvx - f->vx[i]);
            f->ay[i] += k * (mvy - f->vy[i]);
        } else {
            float r = sqrtf(r2) + 1e-6f, nx = dx / r, ny = dy / r;
            float gap = cap - (f->vx[i] * nx + f->vy[i] * ny);
            if (gap > 0) { f->ax[i] += k * gap * nx; f->ay[i] += k * gap * ny; }
        }
    }
}
