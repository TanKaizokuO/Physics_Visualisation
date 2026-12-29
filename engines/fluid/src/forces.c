#include "fluid.h"
#include <math.h>
#ifdef __AVX2__
#include <immintrin.h>
#endif

#define PI_F 3.14159265f
#define KW   (7.0f / (4.0f * PI_F * SM_H * SM_H))   // Wendland C2, 2D
#define KF   (5.0f * KW / (SM_H * SM_H))            // grad W = -KF (1-q/2)^3 r
#define ETA2 (0.01f * SM_H * SM_H)
#define B_TAIT (C0 * C0 / 7.0f)                     // divided by RHO0

float kernel_w(float r) {
    float q = r / SM_H, t = 1.0f - 0.5f * q;
    return t <= 0 ? 0 : KW * t * t * t * t * (2.0f * q + 1.0f);
}

float hydrostatic_s(float depth) {
    return powf(1.0f + GRAVITY * depth / B_TAIT, 1.0f / 7.0f) - 1.0f;
}

// p * RHO0 / rho^2 from the Tait equation, clamped at zero.
static inline float pressure_term(float s) {
    float r = 1.0f + s, r2 = r * r, r4 = r2 * r2;
    float p = B_TAIT * (r4 * r2 * r - 1.0f) / r2;
    return p > 0 ? p : 0;
}

// Diffusing s itself would flatten the natural rise of density with depth and make
// still water swell. Only the part gravity does not explain is diffused
// (Fourtakas et al. 2019).
static void fill_hot(Fluid *f, int a, int b) {
    const float hx = f->gx / (C0 * C0), hy = f->gy / (C0 * C0);
    #pragma omp simd
    for (int i = a; i < b; i++) {
        f->hot[i].x = f->x[i];    f->hot[i].y = f->y[i];
        f->hot[i].vx = f->vxe[i]; f->hot[i].vy = f->vye[i];
        f->hot[i].d = f->se[i] - hx * f->x[i] - hy * f->y[i];
        f->hot[i].p = pressure_term(f->se[i]);
    }
}

// Per pair, with r = xi - xj, v = vi - vj and w3 = max(0, 1 - q/2)^3:
//   density rate   ds_i += VOL * (v . grad W)  +  diffusion towards d_j
//   acceleration   a_i  -= VOL * (P_i + P_j - alpha c0 h (v.r)/(r^2+eta^2)) grad W
static void pair_loop_scalar(Fluid *f, int i, float visc, float diff) {
    const Hot *h = f->hot;
    const uint16_t *list = f->list + f->list_start[i];
    const Hot me = h[i];
    float fx = 0, fy = 0, dv = 0, dd = 0;
    for (int k = 0; k < f->list_len[i]; k++) {
        int j = list[k];
        float rx = me.x - h[j].x, ry = me.y - h[j].y;
        float ux = me.vx - h[j].vx, uy = me.vy - h[j].vy;
        float r2 = rx * rx + ry * ry;
        float t = 1.0f - sqrtf(r2) * (0.5f / SM_H);
        t = t > 0 ? t : 0;
        float w3 = t * t * t, vr = ux * rx + uy * ry;
        float term = (me.p + h[j].p - visc * vr / (r2 + ETA2)) * w3;
        fx += term * rx;
        fy += term * ry;
        dv += vr * w3;
        if (j < MAX_FLUID) dd += (h[j].d - me.d) * w3;
    }
    f->ax[i] = VOL * KF * fx + f->gx;
    f->ay[i] = VOL * KF * fy + f->gy;
    f->ds[i] = VOL * KF * (diff * dd - dv);
}

#ifdef __AVX2__
// Horizontal sums of four vectors at once: { sum a, sum b, sum c, sum d }.
static inline __m128 hsum4(__m256 a, __m256 b, __m256 c, __m256 d) {
    __m256 t = _mm256_hadd_ps(_mm256_hadd_ps(a, b), _mm256_hadd_ps(c, d));
    return _mm_add_ps(_mm256_castps256_ps128(t), _mm256_extractf128_ps(t, 1));
}

static inline __m256 two(const float *lo, const float *hi) {
    return _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_load_ps(lo)), _mm_load_ps(hi), 1);
}

static void pair_loop_avx2(Fluid *f, int i, float visc, float diff) {
    const Hot *h = f->hot;
    const uint16_t *list = f->list + f->list_start[i];
    const int len = f->list_len[i];
    const __m256 X = _mm256_set1_ps(h[i].x), Y = _mm256_set1_ps(h[i].y);
    const __m256 U = _mm256_set1_ps(h[i].vx), V = _mm256_set1_ps(h[i].vy);
    const __m256 S = _mm256_set1_ps(h[i].d), P = _mm256_set1_ps(h[i].p);
    const __m256 one = _mm256_set1_ps(1.0f), zero = _mm256_setzero_ps();
    const __m256 inv2h = _mm256_set1_ps(0.5f / SM_H), eta2 = _mm256_set1_ps(ETA2);
    const __m256 vis = _mm256_set1_ps(visc);
    const __m128i fluid_max = _mm_set1_epi16(MAX_FLUID);
    __m256 fx = zero, fy = zero, dv = zero, dd = zero;

    for (int k = 0; k < len; k += 8) {
        const uint16_t *l = list + k;
        // Load eight 32-byte records and transpose the six fields we need.
        // Loading whole records is cheaper than six separate gathers.
        const float *p0 = &h[l[0]].x, *p1 = &h[l[1]].x, *p2 = &h[l[2]].x, *p3 = &h[l[3]].x;
        const float *p4 = &h[l[4]].x, *p5 = &h[l[5]].x, *p6 = &h[l[6]].x, *p7 = &h[l[7]].x;
        __m256 a0 = two(p0, p4), a1 = two(p1, p5), a2 = two(p2, p6), a3 = two(p3, p7);
        __m256 t0 = _mm256_unpacklo_ps(a0, a1), t1 = _mm256_unpacklo_ps(a2, a3);
        __m256 t2 = _mm256_unpackhi_ps(a0, a1), t3 = _mm256_unpackhi_ps(a2, a3);
        __m256 xj = _mm256_shuffle_ps(t0, t1, 0x44), yj = _mm256_shuffle_ps(t0, t1, 0xEE);
        __m256 uj = _mm256_shuffle_ps(t2, t3, 0x44), vj = _mm256_shuffle_ps(t2, t3, 0xEE);
        __m256 b0 = two(p0 + 4, p4 + 4), b1 = two(p1 + 4, p5 + 4);
        __m256 b2 = two(p2 + 4, p6 + 4), b3 = two(p3 + 4, p7 + 4);
        __m256 s0 = _mm256_unpacklo_ps(b0, b1), s1 = _mm256_unpacklo_ps(b2, b3);
        __m256 sj = _mm256_shuffle_ps(s0, s1, 0x44), pj = _mm256_shuffle_ps(s0, s1, 0xEE);

        __m256 rx = _mm256_sub_ps(X, xj), ry = _mm256_sub_ps(Y, yj);
        __m256 ux = _mm256_sub_ps(U, uj), uy = _mm256_sub_ps(V, vj);
        __m256 r2 = _mm256_fmadd_ps(rx, rx, _mm256_mul_ps(ry, ry));
        __m256 t = _mm256_max_ps(zero, _mm256_fnmadd_ps(_mm256_sqrt_ps(r2), inv2h, one));
        __m256 w3 = _mm256_mul_ps(t, _mm256_mul_ps(t, t));
        __m256 vr = _mm256_fmadd_ps(ux, rx, _mm256_mul_ps(uy, ry));
        // 12-bit reciprocal: ample for a viscosity term, and saves a division.
        __m256 mu = _mm256_mul_ps(_mm256_mul_ps(vis, vr), _mm256_rcp_ps(_mm256_add_ps(r2, eta2)));
        __m256 term = _mm256_mul_ps(_mm256_sub_ps(_mm256_add_ps(P, pj), mu), w3);
        fx = _mm256_fmadd_ps(term, rx, fx);
        fy = _mm256_fmadd_ps(term, ry, fy);
        dv = _mm256_fmadd_ps(vr, w3, dv);

        // Density diffusion only acts between fluid particles.
        __m128i idx = _mm_loadu_si128((const __m128i *)l);
        __m256 isf = _mm256_castsi256_ps(_mm256_cvtepi16_epi32(_mm_cmplt_epi16(idx, fluid_max)));
        dd = _mm256_fmadd_ps(_mm256_and_ps(isf, _mm256_sub_ps(sj, S)), w3, dd);
    }
    _Alignas(16) float sum[4];
    _mm_store_ps(sum, hsum4(fx, fy, dv, dd));
    f->ax[i] = VOL * KF * sum[0] + f->gx;
    f->ay[i] = VOL * KF * sum[1] + f->gy;
    f->ds[i] = VOL * KF * (diff * sum[3] - sum[2]);
}
_Static_assert(MAX_N < 32768, "signed 16-bit compare in pair_loop_avx2");
#endif

typedef struct {
    Fluid *f;
    void (*loop)(Fluid *, int, float, float);
    float visc, diff;
} Pass;

// Every particle writes only its own slot, so threads need no locks.
static void hot_piece(void *ctx, int a, int b, int thread) {
    (void)thread;
    fill_hot(((Pass *)ctx)->f, a, b);
}

static void fluid_piece(void *ctx, int a, int b, int thread) {
    (void)thread;
    const Pass *p = ctx;
    Fluid *f = p->f;
    void (*loop)(Fluid *, int, float, float) = p->loop;
    const float visc = p->visc, diff = p->diff;
    for (int i = a; i < b; i++) loop(f, i, visc, diff);
}

// Walls only track density: they get pressure from fluid pressing on them.
static void wall_piece(void *ctx, int a, int b, int thread) {
    (void)thread;
    const Pass *p = ctx;
    Fluid *f = p->f;
    void (*loop)(Fluid *, int, float, float) = p->loop;
    for (int i = a; i < b; i++) {
        if (f->list_len[i] == 0) { f->ds[i] = 0; f->s[i] = 0; continue; }
        loop(f, i, 0, 0);
        f->ax[i] = f->ay[i] = 0;
    }
}

// Body particles run the same loop with the same viscosity, so what they get is
// exactly the reaction to what they give the fluid. bodies.c sums it, on one thread.
static void body_piece(void *ctx, int a, int b, int thread) {
    (void)thread;
    const Pass *p = ctx;
    Fluid *f = p->f;
    for (int i = a; i < b; i++) {
        if (f->list_len[i] == 0) { f->ds[i] = 0; f->s[i] = 0; f->ax[i] = f->gx; f->ay[i] = f->gy; continue; }
        p->loop(f, i, p->visc, 0);
    }
}

void forces_compute(Fluid *f) {
    Pass p = { .f = f, .visc = f->alpha * C0 * SM_H, .diff = 2.0f * DELTA * SM_H * C0 };
#ifdef __AVX2__
    p.loop = f->force_scalar ? pair_loop_scalar : pair_loop_avx2;
#else
    p.loop = pair_loop_scalar;
#endif
    const int w0 = MAX_FLUID, w1 = MAX_FLUID + f->nw, b1 = BODY0 + f->nbp;
    // With no pool these are plain calls over the whole range. The pieces are
    // small because splashing makes the work per particle uneven.
    parallel_for(f->pool, 0, f->nf, 2048, hot_piece, &p);
    parallel_for(f->pool, w0, w1, 2048, hot_piece, &p);
    if (f->nbp) parallel_for(f->pool, BODY0, b1, 2048, hot_piece, &p);
    parallel_for(f->pool, 0, f->nf, 256, fluid_piece, &p);
    parallel_for(f->pool, w0, w1, 256, wall_piece, &p);
    if (f->nbp) parallel_for(f->pool, BODY0, b1, 256, body_piece, &p);
}
