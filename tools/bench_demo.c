/* bench_demo.c: times one demo, linked with any demo (SPEC 12.4).
 *
 * For each scene: demo_init, a warm-up, then N frames of
 * demo_advance(1/60, 0) followed by demo_frame(), each timed with a monotonic
 * clock. Prints the median, 95th percentile and worst frame, how the time
 * splits between stepping and packing the frame, and how many times faster
 * than real time that is (1/60 s of simulation per frame).
 *
 * Usage: bench-<build> [--warmup N] [--frames N] [--scene ID] [--seed S]
 *                      [--commit SHA] [--json PATH]
 * Built natively by `make bench` and for Node by `make bench-web`. */
#define _POSIX_C_SOURCE 199309L

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "demo.h"
#include "info_reader.h"
#include "json_mini.h"

#ifndef DEMO_RESULT_NAME
#define DEMO_RESULT_NAME "demo"
#endif
#ifndef DEMO_BUILD_KIND
#define DEMO_BUILD_KIND "native"
#endif

#define MAX_FRAMES 20000

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
}

static float g_total[MAX_FRAMES];   /* advance + frame, ms */
static float g_advance[MAX_FRAMES]; /* advance only, ms    */
static float g_pack[MAX_FRAMES];    /* frame only, ms      */
static float g_sorted[MAX_FRAMES];

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

typedef struct Stats {
    double median, p95, max, mean;
} Stats;

static Stats stats(const float *v, int n)
{
    Stats s = { 0, 0, 0, 0 };
    if (n <= 0) return s;
    memcpy(g_sorted, v, (size_t)n * sizeof *v);
    qsort(g_sorted, (size_t)n, sizeof *g_sorted, cmp_float);
    double sum = 0.0;
    for (int i = 0; i < n; i++) sum += g_sorted[i];
    s.median = n % 2 ? g_sorted[n / 2] : 0.5 * ((double)g_sorted[n / 2 - 1] + (double)g_sorted[n / 2]);
    int k = (int)ceil(0.95 * n) - 1;
    s.p95 = g_sorted[k < 0 ? 0 : k];
    s.max = g_sorted[n - 1];
    s.mean = sum / n;
    return s;
}

static void json_string(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        if ((unsigned char)*s >= 0x20) fputc(*s, f);
    }
    fputc('"', f);
}

static void report_problem(const char *msg, void *ctx)
{
    (void)ctx;
    fprintf(stderr, "bench: demo_info: %s\n", msg);
}

static DemoInfo g_info;

int main(int argc, char **argv)
{
    int warmup = 120, frames = 600, only_scene = -1;
    uint32_t seed = 1;
    const char *commit = "unknown", *json_path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--warmup") == 0 && i + 1 < argc) warmup = atoi(argv[++i]);
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--scene") == 0 && i + 1 < argc) only_scene = atoi(argv[++i]);
        else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) seed = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--commit") == 0 && i + 1 < argc) commit = argv[++i];
        else if (strcmp(argv[i], "--json") == 0 && i + 1 < argc) json_path = argv[++i];
        else {
            fprintf(stderr,
                    "usage: %s [--warmup N] [--frames N] [--scene ID] [--seed S] [--commit SHA] [--json PATH]\n",
                    argv[0]);
            return 2;
        }
    }
    if (warmup < 0) warmup = 0;
    if (frames < 1) frames = 1;
    if (frames > MAX_FRAMES) frames = MAX_FRAMES;

    if (info_read(demo_info(), &g_info, report_problem, NULL) < 0 || g_info.scene_count == 0) {
        fprintf(stderr, "bench %s: demo_info() has no usable scenes\n", DEMO_RESULT_NAME);
        return 1;
    }

    FILE *jf = NULL;
    if (json_path) {
        jf = fopen(json_path, "w");
        if (!jf) fprintf(stderr, "bench: cannot write %s\n", json_path);
    }
    if (jf) {
        fputs("{\n  \"build\": ", jf);
        json_string(jf, DEMO_RESULT_NAME);
        fputs(",\n  \"kind\": ", jf);
        json_string(jf, DEMO_BUILD_KIND);
        fputs(",\n  \"commit\": ", jf);
        json_string(jf, commit);
        fprintf(jf, ",\n  \"warmup_frames\": %d,\n  \"frames\": %d,\n  \"frame_seconds\": %.9g,\n  \"scenes\": [", warmup,
                frames, 1.0 / 60.0);
    }

    printf("bench %s (%s): %d warm-up frames, then %d frames of demo_advance(1/60, 0) + demo_frame()\n",
           DEMO_RESULT_NAME, DEMO_BUILD_KIND, warmup, frames);
    int failed = 0, written = 0;
    for (int si = 0; si < g_info.scene_count; si++) {
        const InfoNamed *sc = &g_info.scenes[si];
        if (only_scene >= 0 && sc->id != only_scene) continue;
        if (demo_init(seed, sc->id) != 1) {
            fprintf(stderr, "bench %s: demo_init(%u, %d) failed\n", DEMO_RESULT_NAME, (unsigned)seed, sc->id);
            failed = 1;
            continue;
        }
        for (int i = 0; i < warmup; i++) {
            demo_advance(1.0f / 60.0f, 0.0f);
            demo_frame();
        }
        double simulated = 0.0;
        for (int i = 0; i < frames; i++) {
            double t0 = now_ms();
            simulated += demo_advance(1.0f / 60.0f, 0.0f);
            double t1 = now_ms();
            const DemoFrame *f = demo_frame();
            double t2 = now_ms();
            (void)f;
            g_advance[i] = (float)(t1 - t0);
            g_pack[i] = (float)(t2 - t1);
            g_total[i] = (float)(t2 - t0);
        }
        Stats st = stats(g_total, frames);
        Stats sa = stats(g_advance, frames);
        Stats sp = stats(g_pack, frames);
        double realtime = st.median > 0.0 ? (1000.0 / 60.0) / st.median : 0.0;
        printf("  scene %2d %-24.24s median %8.3f ms  p95 %8.3f ms  max %8.3f ms  (advance %.3f, frame %.3f)  "
               "%.2fx real time\n",
               sc->id, sc->name, st.median, st.p95, st.max, sa.median, sp.median, realtime);
        fflush(stdout);
        if (jf) {
            fprintf(jf, "%s\n    {\"id\": %d, \"name\": ", written ? "," : "", sc->id);
            json_string(jf, sc->name);
            fprintf(jf,
                    ", \"median_ms\": %.6g, \"p95_ms\": %.6g, \"max_ms\": %.6g, \"mean_ms\": %.6g, "
                    "\"advance_median_ms\": %.6g, \"frame_median_ms\": %.6g, \"simulated_s\": %.6g, "
                    "\"realtime_factor\": %.6g}",
                    st.median, st.p95, st.max, st.mean, sa.median, sp.median, simulated, realtime);
            written++;
        }
    }
    if (jf) {
        fputs("\n  ]\n}\n", jf);
        fclose(jf);
    }
    return failed;
}
