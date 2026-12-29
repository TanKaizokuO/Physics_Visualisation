// Windowless timing. One thread: CPU time, pinned to one performance core
// (make bench). With threads: wall time (make bench THREADS=4, make bench-fine).
#define _POSIX_C_SOURCE 199309L
#include "../src/fluid.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// CPU time, so other programs sharing the core do not count against us. It adds
// up every thread's time, so threads need the wall clock instead; the median
// frame then keeps other programs' interruptions out.
#ifdef __EMSCRIPTEN__
static clockid_t clock_used = CLOCK_MONOTONIC;   // WebAssembly has no CPU-time clock (WAT-4)
#else
static clockid_t clock_used = CLOCK_PROCESS_CPUTIME_ID;
#endif
static double now(void) {
    struct timespec t;
    clock_gettime(clock_used, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6;
}
static int cmp(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void measure(Fluid *f, const char *label, int frames) {
    static double ms[2000];
    uint64_t rb = f->rebuilds, st = f->steps;
    double total = 0;
    for (int i = 0; i < frames; i++) {
        double t = now();
        for (int k = 0; k < STEPS_PER_FRAME; k++) fluid_step(f);
        ms[i] = now() - t;
        total += ms[i];
    }
    qsort(ms, (size_t)frames, sizeof *ms, cmp);
    printf("%6d  %-7s %10.4f %10.2f %10.2f %10.2f %9.1f %8.0f%%\n", f->nf, label,
           total / (frames * STEPS_PER_FRAME), total / frames, ms[frames / 2], ms[frames * 99 / 100],
           (double)(f->steps - st) / (double)(f->rebuilds - rb ? f->rebuilds - rb : 1),
           100 * total / frames / (1000.0 / 60));
}

int main(int argc, char **argv) {
    Fluid *f = fluid_create();
    if (!f) return 1;
    int threads = 1, only = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "scalar")) f->force_scalar = true;
        else if (!strcmp(argv[i], "--wall")) clock_used = CLOCK_MONOTONIC;
        else if (!strcmp(argv[i], "--threads") && i + 1 < argc) threads = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--n") && i + 1 < argc) only = atoi(argv[++i]);
        else { fprintf(stderr, "usage: %s [scalar] [--threads N] [--wall] [--n particles]\n", argv[0]); return 2; }
    }
    fluid_set_threads(f, threads);
    threads = pool_threads(f->pool);
    if (threads > 1) clock_used = CLOCK_MONOTONIC;
    printf("%s build (spacing %.4f m), %s loop, %d steps per frame, %d thread%s, %s time\n",
           FLUID_LEVEL_NAME, (double)DX, f->force_scalar ? "scalar" : "default",
           STEPS_PER_FRAME, threads, threads > 1 ? "s" : "", clock_used == CLOCK_MONOTONIC ? "wall" : "CPU");
    printf("%6s  %-7s %10s %10s %10s %10s %9s %9s\n", "n", "state", "ms/step", "ms/frame", "median", "p99 frame",
           "steps/rb", "of frame");
    // Sizes stay inside each build's MAX_FLUID; the third is that build's dam break.
#if defined(FINE)
    const int sizes[] = { 4000, 8000, 12000, 16000 };
    const int settle = 3;                        // simulated seconds
#elif FLUID_LEVEL == 0
    const int sizes[] = { 500, 1000, 1500, 2000 };
    const int settle = 10;
#elif FLUID_LEVEL == 1
    const int sizes[] = { 1000, 2000, 3375, 4500 };
    const int settle = 10;
#else
    const int sizes[] = { 1000, 3000, 6000, 8000 };
    const int settle = 10;
#endif
    if (only > MAX_FLUID) { fprintf(stderr, "--n is above this build's capacity of %d\n", MAX_FLUID); return 2; }
    for (int i = 0; i < (only ? 1 : 4); i++) {
        scene_fill(f, only ? only : sizes[i]);
        measure(f, "splash", 180);
        for (int k = 0; k < settle * 60 * STEPS_PER_FRAME; k++) fluid_step(f);
        measure(f, "settled", 180);
    }
    fluid_destroy(f);
    return 0;
}
