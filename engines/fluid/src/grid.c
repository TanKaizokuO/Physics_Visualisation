#include "fluid.h"
#include <math.h>
#include <string.h>
#ifdef __AVX2__
#include <immintrin.h>
#endif

static inline int cell_index(float x, float y) {
    int cx = (int)((x + GRID_PAD) / CELL) + 1;
    int cy = (int)((y + GRID_PAD) / CELL) + 1;
    cx = cx < 1 ? 1 : cx > GRID_NX - 2 ? GRID_NX - 2 : cx;
    cy = cy < 1 ? 1 : cy > GRID_NY - 2 ? GRID_NY - 2 : cy;
    return cy * GRID_NX + cx;
}

// Counting sort of slots [base, base+n) by cell. start[c]..start[c+1] is the
// absolute slot range of cell c afterwards.
static void sort_range(Fluid *f, int base, int n, int *start) {
    memset(start, 0, (size_t)(GRID_CELLS + 1) * sizeof *start);
    for (int i = 0; i < n; i++) {
        int c = cell_index(f->x[base + i], f->y[base + i]);
        f->cell_of[i] = (uint16_t)c;
        start[c + 1]++;
    }
    start[0] = base;
    for (int c = 0; c < GRID_CELLS; c++) start[c + 1] += start[c];
    for (int i = n - 1; i >= 0; i--) {           // place from each cell's end, stable
        int c = f->cell_of[i];
        f->order[--start[c + 1] - base] = (uint16_t)(base + i);
    }
    // start[c+1] now holds the beginning of cell c: shift back down.
    for (int c = 0; c < GRID_CELLS; c++) start[c] = start[c + 1];
    start[GRID_CELLS] = base + n;

    float *arr[] = { f->x, f->y, f->vx, f->vy, f->s, f->vxe, f->vye, f->se };
    for (size_t k = 0; k < sizeof arr / sizeof *arr; k++) {
        float *a = arr[k];
        for (int i = 0; i < n; i++) f->tmp[i] = a[f->order[i]];
        memcpy(a + base, f->tmp, (size_t)n * sizeof *a);
    }
}

void grid_sort_walls(Fluid *f) {
    sort_range(f, MAX_FLUID, f->nw, f->cell_w);
    f->walls_dirty = false;
}

#ifdef __AVX2__
// For each 8-bit mask: byte shuffle that packs the selected 16-bit lanes.
static _Alignas(16) uint8_t pack_lut[256][16];
static bool pack_ready;
static void pack_init(void) {
    for (int m = 0; m < 256; m++) {
        int k = 0;
        for (int b = 0; b < 8; b++)
            if (m >> b & 1) {
                pack_lut[m][k++] = (uint8_t)(2 * b);
                pack_lut[m][k++] = (uint8_t)(2 * b + 1);
            }
        while (k < 16) pack_lut[m][k++] = 0x80;
    }
    pack_ready = true;
}
#endif

// Everything that could be near the particles of one cell. Gathering this once
// per cell gives all its particles one straight, predictable loop.
#define CAND_MAX 1024
typedef struct {
    _Alignas(64) float x[CAND_MAX + 16], y[CAND_MAX + 16];
    _Alignas(64) uint16_t id[CAND_MAX + 16];
    int n;
} Candidates;

static void gather(const Fluid *f, Candidates *c, const int *cell, int middle, uint64_t *overflow) {
    for (int dy = -1; dy <= 1; dy++) {
        int lo = middle + dy * GRID_NX - 1;           // three cells are contiguous
        int a = cell[lo], m = cell[lo + 3] - a;
        if (c->n + m > CAND_MAX) { (*overflow)++; m = CAND_MAX - c->n; }
        for (int k = 0; k < m; k++) {
            c->x[c->n + k] = f->x[a + k];
            c->y[c->n + k] = f->y[a + k];
            c->id[c->n + k] = (uint16_t)(a + k);
        }
        c->n += m;
    }
}

// Writes the neighbors of particle i at begin, which needs room for c->n + 8
// entries, and returns how many slots the list takes.
static inline int fill_list(const Fluid *f, int i, const Candidates *c, uint16_t *begin) {
    uint16_t *out = begin;
    const float xi = f->x[i], yi = f->y[i], r2 = CELL * CELL;
#ifdef __AVX2__
    const __m256 X = _mm256_set1_ps(xi), Y = _mm256_set1_ps(yi);
    const __m256 R2 = _mm256_set1_ps(r2), zero = _mm256_setzero_ps();
    for (int k = 0; k < c->n; k += 8) {
        __m256 dx = _mm256_sub_ps(X, _mm256_load_ps(c->x + k));
        __m256 dy = _mm256_sub_ps(Y, _mm256_load_ps(c->y + k));
        __m256 d2 = _mm256_fmadd_ps(dx, dx, _mm256_mul_ps(dy, dy));
        // d2 > 0 drops the particle itself.
        __m256 in = _mm256_and_ps(_mm256_cmp_ps(d2, R2, _CMP_LT_OQ), _mm256_cmp_ps(d2, zero, _CMP_GT_OQ));
        unsigned m = (unsigned)_mm256_movemask_ps(in);
        __m128i id = _mm_load_si128((const __m128i *)(c->id + k));
        id = _mm_shuffle_epi8(id, _mm_load_si128((const __m128i *)pack_lut[m]));
        _mm_storeu_si128((__m128i *)out, id);
        out += __builtin_popcount(m);
    }
#else
    for (int k = 0; k < c->n; k++) {
        float dx = xi - c->x[k], dy = yi - c->y[k], d2 = dx * dx + dy * dy;
        *out = c->id[k];
        out += (d2 < r2) & (d2 > 0);
    }
#endif
    // A particle contributes nothing to itself, so its own index is safe padding.
    int n = (int)(out - begin), padded = (n + 7) & ~7;
    for (int k = 0; k < 8; k++) out[k] = (uint16_t)i;
    return padded;
}

// Unused lanes of the last block are pushed out of range.
static void seal(Candidates *c) {
    for (int k = 0; k < 8; k++) c->x[c->n + k] = 1e6f;
}

// Where one run of cells appends its lists: a region of the shared pool.
typedef struct {
    uint32_t used, end;
    uint64_t overflow;
    bool     full;                                // a list did not fit
} Cursor;

static inline void build_list(Fluid *f, int i, const Candidates *c, Cursor *to, bool bounded) {
    f->list_start[i] = to->used;
    f->list_len[i] = 0;
    // A region also keeps the 8 padding slots inside, so it cannot touch the next.
    if (to->used + (uint32_t)c->n + (bounded ? 8u : 0u) > to->end) {
        to->overflow++;
        to->full = true;
        return;
    }
    int n = fill_list(f, i, c, f->list + to->used);
    f->list_len[i] = (uint16_t)n;
    to->used += (uint32_t)n;
}

static void build_cells(Fluid *f, int first, int last, Cursor *to, bool bounded) {
    Candidates c;
    for (int cell = first; cell < last; cell++) {
        int fa = f->cell_f[cell], fb = f->cell_f[cell + 1];
        int wa = f->cell_w[cell], wb = f->cell_w[cell + 1];
        int ba = 0, bb = 0;
        if (f->nbp) { ba = f->cell_b[cell]; bb = f->cell_b[cell + 1]; }
        if (fa == fb && wa == wb && ba == bb) continue;
        c.n = 0;
        gather(f, &c, f->cell_f, cell, &to->overflow);
        if (wa != wb || ba != bb) {                   // walls and bodies only see fluid
            seal(&c);
            for (int i = wa; i < wb; i++) build_list(f, i, &c, to, bounded);
            for (int i = ba; i < bb; i++) build_list(f, i, &c, to, bounded);
        }
        if (fa != fb) {
            gather(f, &c, f->cell_w, cell, &to->overflow);
            if (f->nbp) gather(f, &c, f->cell_b, cell, &to->overflow);
            seal(&c);
            for (int i = fa; i < fb; i++) build_list(f, i, &c, to, bounded);
        }
    }
}

#define FIRST_CELL (GRID_NX + 1)
#define LAST_CELL  (GRID_CELLS - GRID_NX - 1)

static void build_serial(Fluid *f) {
    Cursor to = { .end = LIST_POOL };
    build_cells(f, FIRST_CELL, LAST_CELL, &to, false);
    f->list_used = to.used;
    f->list_overflow += to.overflow;
}

// For threads the cells are cut into runs holding about equally many particles,
// and each run gets a share of the pool in proportion to its particle count.
#define RUNS 64
typedef struct {
    Fluid *f;
    int cell[RUNS + 1];
    Cursor to[RUNS];
} Build;

static int particles_before(const Fluid *f, int cell) {
    int n = f->cell_f[cell] + f->cell_w[cell] - MAX_FLUID;
    return f->nbp ? n + f->cell_b[cell] - BODY0 : n;
}

static void build_piece(void *ctx, int a, int b, int thread) {
    (void)thread;
    Build *g = ctx;
    for (int r = a; r < b; r++) {
        Cursor to = g->to[r];                     // local copy: no shared cache line
        build_cells(g->f, g->cell[r], g->cell[r + 1], &to, true);
        g->to[r] = to;
    }
}

static void build_parallel(Fluid *f) {
    Build g = { .f = f };
    const int total = f->nf + f->nw + f->nbp;
    int cell = FIRST_CELL;
    uint32_t start = 0;
    for (int r = 0; r < RUNS; r++) {
        g.cell[r] = cell;
        int want = (int)((int64_t)total * (r + 1) / RUNS);
        while (cell < LAST_CELL && particles_before(f, cell) < want) cell++;
        if (r == RUNS - 1) cell = LAST_CELL;
        int here = particles_before(f, cell) - particles_before(f, g.cell[r]);
        g.to[r].used = start;
        start += total ? (uint32_t)((uint64_t)LIST_POOL * (unsigned)here / (unsigned)total) : 0;
        g.to[r].end = start;
    }
    g.cell[RUNS] = LAST_CELL;
    parallel_for(f->pool, 0, RUNS, 1, build_piece, &g);

    uint64_t overflow = 0;
    uint32_t used = 0, first = 0;
    for (int r = 0; r < RUNS; r++) {
        // A share that was too small, though the pool as a whole may not be.
        // Start again serially, which fills and counts exactly as one thread does.
        if (g.to[r].full) { build_serial(f); return; }
        overflow += g.to[r].overflow;
        used += g.to[r].used - first;
        first = g.to[r].end;
    }
    f->list_used = used;                          // slots taken; the lists have gaps between runs
    f->list_overflow += overflow;
}

void grid_rebuild(Fluid *f) {
    // Lists hold 16-bit indices, and the AVX2 pair loop compares them as signed
    // numbers, so the real limit is 32768, not 65536.
    _Static_assert(MAX_N < 32768, "16-bit neighbor indices, compared as signed");
    _Static_assert(GRID_CELLS <= GRID_CELLS_CAP, "cell tables too small");
#ifdef __AVX2__
    if (!pack_ready) pack_init();
#endif
    if (f->walls_dirty) grid_sort_walls(f);
    sort_range(f, 0, f->nf, f->cell_f);
    memcpy(f->xref, f->x, (size_t)f->nf * sizeof(float));
    memcpy(f->yref, f->y, (size_t)f->nf * sizeof(float));
    if (f->nbp) {
        sort_range(f, BODY0, f->nbp, f->cell_b);
        bodies_sorted(f);
    }
    if (f->pool) build_parallel(f);
    else build_serial(f);
    f->dirty = false;
    f->rebuilds++;
}
