#include "fluid.h"
#include <math.h>

const char *const scene_names[SCENE_COUNT] = { "dam", "drop", "still", "column", "float" };

// Scenes are described in metres, never in particle counts, so they keep their
// size at every particle spacing (FLUID_LEVEL). Each size is rounded to whole
// particles: at Medium (8/150 m) a 1.2 m pool is 22.5 spacings deep and becomes 23.

// nx by ny particles of water at rest in the corner, in hydrostatic balance.
static void block_n(Fluid *f, int nx, int ny) {
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++)
            fluid_add(f, (i + 0.5f) * DX, (j + 0.5f) * DX, 0, 0,
                      hydrostatic_s((ny - j - 0.5f) * DX));
}

static void block(Fluid *f, float w, float h) {
    block_n(f, (int)lroundf(w / DX), (int)lroundf(h / DX));
}

void scene_load(Fluid *f, Scene s) {
    fluid_clear(f);
    switch (s) {
    case SCENE_DAM: block(f, 4.0f, 2.4f); break;
    case SCENE_DROP: {
        block(f, 8.0f, 1.2f);
        const float cx = TANK_W / 2, cy = 3.6f, r = 0.6f;
        int n = (int)(r / DX) + 1;
        for (int j = -n; j <= n; j++)
            for (int i = -n; i <= n; i++) {
                float x = i * DX, y = j * DX;
                if (x * x + y * y < r * r) fluid_add(f, cx + x, cy + y, 0, 0, 0);
            }
        break;
    }
    case SCENE_STILL: block(f, 8.0f, 1.2f); break;
    case SCENE_COLUMN: {                            // Martin & Moyce, height = 2 x width
        // The reference needs the exact 2:1 shape, so the height is counted from
        // the rounded width: 15 x 30 particles at Low, 23 x 46 at Medium (rounding
        // 2.4 m on its own would give 45), 30 x 60 at High.
        int nx = (int)lroundf(1.2f / DX);
#ifdef FINE
        int ny = (int)lroundf(2.4f / DX);   // 42 x 85, as measured for the README
#else
        int ny = 2 * nx;
#endif
        block_n(f, nx, ny);
        break;
    }
    case SCENE_FLOAT:                               // a pool with things dropped in
        block(f, 8.0f, 1.2f);
        body_add_box(f, 1.6f, 2.0f, 0.60f, 0.40f, 0.3f, 0.5f);
        body_add_ball(f, 3.0f, 2.4f, 0.26f, 0.4f);
        body_add_box(f, 4.3f, 1.9f, 0.44f, 0.44f, -0.5f, 0.8f);
        body_add_ball(f, 5.5f, 2.2f, 0.20f, 2.0f);
        body_add_box(f, 6.6f, 2.6f, 0.52f, 0.32f, 0.9f, 0.6f);
        break;
    default: break;
    }
}

// The one scene counted in particles: benchmarks time a given particle count.
void scene_fill(Fluid *f, int n) {
    fluid_clear(f);
    int ny = (int)ceilf(sqrtf(0.6f * (float)n));     // same shape as the dam break
    for (int k = 0; k < n; k++) {
        int j = k % ny, i = k / ny;
        fluid_add(f, (i + 0.5f) * DX, (j + 0.5f) * DX, 0, 0, hydrostatic_s((ny - j - 0.5f) * DX));
    }
}
