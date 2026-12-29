/* Headless benchmarks. The first columns are CPU time, which other programs on the
 * machine hardly affect; "wall" is real time and includes any interruptions. Pin to one fast core: taskset -c 0 ./build/bench
 * With no scene named runs them all. -t N uses N threads: CPU time then adds up all
 * of them, so compare wall50, the typical real time of a step. -b N turns on band mode
 * with N bands (pe_set_solver_bands); compare band runs only with each other, as band
 * mode does the work in another order and so reaches slightly different states. */
#include "pe.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static PeWorld w;
static float ms[20000], wall[20000];
static uint32_t rng_state;
static int threads = 1, bands = 0;

static float rnd(float lo, float hi)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return lo + (hi - lo) * (float)(rng_state >> 8) / 16777216.0f;
}
static int cmp(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}
static double worst_overlap_mm(void)
{
    float worst = 0;
    for (int i = 0; i < w.contactCount; i++) {
        const PeContact *c = &w.contact[i];
        const PeBody *A = &w.body[c->a], *B = &w.body[c->b];
        worst = fmaxf(worst, -((B->x - A->x) * c->nx + (B->y - A->y) * c->ny + c->k));
    }
    return (double)worst * 1e3;
}

/* How much a pile that should be still is buzzing. */
static double rms_speed_mm(void)
{
    double s = 0;
    for (int i = 0; i < w.slotCount; i++)
        s += (double)(w.body[i].vx * w.body[i].vx + w.body[i].vy * w.body[i].vy);
    return sqrt(s / w.bodyCount) * 1e3;
}
static void print_colors(void)
{
    if (w.bands > 0 && w.bandsReady) {
        int inner = w.groupStart[w.bands], far = w.groupStart[2 * w.bands - 1];
        int batches = 0;
        for (int g = 0; g < 2 * w.bands; g++)
            batches += w.groupColorStart[g][PE_COLORS + 1] - w.groupColorStart[g][0];
        printf("  %d bands: %d inner, %d border and %d far contacts in %d batches\n", w.bands, inner,
               far - inner, w.contactCount - far, batches);
        return;
    }
    printf("  batches per colour:");
    for (int c = 0; c < PE_COLORS; c++)
        if (w.colorCount[c]) printf(" %d", w.colorStart[c + 1] - w.colorStart[c]);
    printf("; %d contacts left over\n", w.colorCount[PE_COLORS]);
}

static float measure(const char *name, int steps)
{
    pe_set_threads(&w, threads);
    pe_set_solver_bands(&w, bands);
    double grid = 0, contact = 0, solve = 0, sleep = 0, total = 0;
    int most = 0, dropped = 0;
    for (int i = 0; i < steps; i++) {
        clock_t t = clock();
        pe_step(&w);
        ms[i] = (float)((double)(clock() - t) * 1e3 / CLOCKS_PER_SEC);
        wall[i] = w.stats.totalMs;
        total += (double)ms[i];
        grid += (double)w.stats.gridMs;
        contact += (double)w.stats.contactMs;
        solve += (double)w.stats.solveMs;
        sleep += (double)w.stats.sleepMs;
        if (w.stats.contacts > most) most = w.stats.contacts;
        dropped += w.stats.droppedContacts;
    }
    qsort(ms, (size_t)steps, sizeof *ms, cmp);
    qsort(wall, (size_t)steps, sizeof *wall, cmp);
    printf("%-16s %6d %8d | %6.2f %6.2f %6.2f %6.2f %6.2f | %5.2f %5.2f %5.2f %5.2f | %6.2f %7.1f %7d\n", name,
           w.bodyCount, most, total / steps, (double)ms[steps / 2], (double)ms[steps * 99 / 100],
           (double)wall[steps / 2], (double)wall[steps * 99 / 100], grid / steps, contact / steps, solve / steps, sleep / steps,
           worst_overlap_mm(), rms_speed_mm(), dropped);
    fflush(stdout);
    return (float)(total / steps);
}

/* Loose columns filling the box, so the pile is as deep as it can be. */
static void fill(int n, float width, float height)
{
    if (!pe_init(&w, width, height)) {
        printf("%g x %g m needs too many grid cells\n", (double)width, (double)height);
        exit(1);
    }
    w.sleeping = false;
    rng_state = 42;
    int cols = (int)(width / 0.42f);
    for (int i = 0; i < n; i++) {
        PeBodyDef d = pe_body_def(0.21f + (float)(i % cols) * 0.42f + rnd(-0.01f, 0.01f),
                                  0.21f + (float)(i / cols) * 0.42f, rnd(0.1f, 0.2f));
        pe_spawn(&w, &d);
    }
}

static void rain(void)
{
    fill(10000, 60, 40);
    for (int i = 0; i < w.slotCount; i++) w.body[i].vx = rnd(-3, 3), w.body[i].vy = rnd(-3, 3);
    measure("rain", 600);
}
static void settled(void)
{
    fill(10000, 60, 40);
    for (int i = 0; i < 900; i++) pe_step(&w);
    measure("settled", 600);
    print_colors();
}
static void sleeping(void)
{
    fill(10000, 60, 40);
    w.sleeping = true;
    int steps = 0;
    while (w.awakeCount > 0 && steps < 6000) pe_step(&w), steps++;
    measure("asleep", 600);
    printf("  fell asleep after %d steps, %d still awake\n", steps, w.awakeCount);
}
static void gas(void)
{
    pe_init(&w, 60, 40);
    w.sleeping = false;
    w.gravityY = w.angularDamping = 0;
    w.materials[0] = (PeMaterial){0, 1, 1};
    rng_state = 42;
    for (int i = 0; i < 10000; i++) {
        PeBodyDef d = pe_body_def(0.3f + (float)(i % 125) * 0.475f, 0.3f + (float)(i / 125) * 0.49f, rnd(0.1f, 0.2f));
        d.vx = rnd(-4, 4);
        d.vy = rnd(-4, 4);
        pe_spawn(&w, &d);
    }
    double e = pe_energy(&w);
    measure("gas", 600);
    printf("  energy drift %+.2f%% over 10 s\n", 100 * (pe_energy(&w) / e - 1));
}
static void scaling(void)
{
    static const struct { int n; float width, height; } size[] = {
        {1000, 60, 60}, {2000, 60, 60}, {5000, 60, 60}, {10000, 60, 60}, {16000, 60, 60}, {32000, 75, 78}};
    for (int i = 0; i < 6; i++) {
        char name[32];
        fill(size[i].n, size[i].width, size[i].height);
        for (int s = 0; s < 600; s++) pe_step(&w);
        snprintf(name, sizeof name, "scale %d", size[i].n);
        float mean = measure(name, 200);
        printf("  %.0f ns per circle per step\n", (double)mean * 1e6 / size[i].n);
    }
    print_colors();
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } scene[] = {
        {"rain", rain}, {"settled", settled}, {"asleep", sleeping}, {"gas", gas}, {"scaling", scaling}};
    int named = 1;
    while (named + 1 < argc && argv[named][0] == '-') {
        if (strcmp(argv[named], "-t") == 0) threads = atoi(argv[named + 1]);
        else if (strcmp(argv[named], "-b") == 0) bands = atoi(argv[named + 1]);
        else {
            printf("usage: bench [-t THREADS] [-b BANDS] [scene...]\n");
            return 1;
        }
        named += 2;
    }
    printf("%d threads, ", threads);
    if (bands > 0) printf("%d bands, ", bands);
    printf("world size %.2f MiB, step budget 16.67 ms\n", (double)sizeof(PeWorld) / 1048576);
    printf("%-16s %6s %8s | %6s %6s %6s %6s %6s | %5s %5s %5s %5s | %6s %7s %7s\n", "scene", "bodies", "contacts",
           "mean", "p50", "p99", "wall50", "wall99", "grid", "pairs", "solve", "sleep", "lap mm", "rms mm", "dropped");
    for (int i = 0; i < 5; i++) {
        bool wanted = argc <= named;
        for (int a = named; a < argc; a++) wanted |= strcmp(argv[a], scene[i].name) == 0;
        if (wanted) scene[i].run();
    }
    return 0;
}
