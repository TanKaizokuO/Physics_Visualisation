/* Band mode: the world is cut into upright strips ("bands") so that threads can work
 * on whole bands without waiting for each other.
 *
 * Why: with the plain threaded solver every colour is cut among the threads, so the
 * bodies on the cuts change cores once per colour, 16 times per pass; measured, that
 * made threads slower than one (see CLAUDE.md). Here each thread keeps its bands for
 * the whole step: it finds their pairs, colours their contacts and solves every colour
 * of them alone. Only contacts that join two bands wait for a barrier.
 *
 * What may depend on what, so that results never depend on the thread count:
 * - The cuts depend on the band count and on where the awake bodies are, never on the
 *   thread count. Each cut is a column of the finest grid level, placed so the bands
 *   hold about the same number of awake bodies.
 * - Every awake body belongs to the band of its column. A contact belongs to the band
 *   of the bodies it moves (inner), to border k if it moves bodies of bands k and k + 1,
 *   or to the far group otherwise. Inner groups of different bands share no moving body,
 *   nor do borders k and k + 2, so those may run at the same time in any order.
 * - Threads only decide who runs a band; each band always runs the same way. */
#include "internal.h"

#include <string.h>

int pe_set_solver_bands(PeWorld *w, int bands)
{
    w->bands = pe_clampi(bands, 0, PE_MAX_BANDS);
    w->bandsReady = false;
    /* The search sizes each band's scratch room from these; stale ones only cost time. */
    memset(w->foundCount, 0, sizeof w->foundCount);
    return w->bands;
}

/* Band b starts at the first column after which at least b / bands of the awake bodies
 * lie to the left. Bands may be empty, for instance when everything is in one column. */
static void place_cuts(PeWorld *w)
{
    const PeGridLevel *g0 = &w->level[0];
    int bands = w->bands, cols = g0->cols, awake = w->awakeCount;
    int *cut = w->bandColumn[0];

    memset(w->columnBodies, 0, (size_t)cols * sizeof w->columnBodies[0]);
    for (int n = 0; n < awake; n++) w->columnBodies[pe__col(g0, w->body[w->awake[n]].x)]++;

    int b = 1, sum = 0;
    cut[0] = 0;
    for (int c = 0; c < cols && b < bands; c++) {
        sum += w->columnBodies[c];
        while (b < bands && (int64_t)sum * bands >= (int64_t)awake * b) cut[b++] = c + 1;
    }
    while (b <= bands) cut[b++] = cols;

    for (b = 0; b < bands; b++)
        for (int c = cut[b]; c < cut[b + 1]; c++) w->columnBand[c] = (uint8_t)b;
}

/* Coarser levels follow the same cuts: a column belongs to the band of its middle. */
static void level_columns(PeWorld *w, int l)
{
    const PeGridLevel *g0 = &w->level[0], *g = &w->level[l];
    int *first = w->bandColumn[l], next = 0;
    for (int c = 0; c < g->cols; c++) {
        int band = w->columnBand[pe__col(g0, ((float)c + 0.5f) * g->cell)];
        while (next <= band) first[next++] = c;
    }
    while (next <= w->bands) first[next++] = g->cols;
}

/* Awake bodies by band, each band in slot order, as the plain search visits them. */
static void sort_bodies(PeWorld *w)
{
    const PeGridLevel *g0 = &w->level[0];
    int bands = w->bands, count[PE_MAX_BANDS + 1] = {0};
    for (int n = 0; n < w->awakeCount; n++) {
        int i = w->awake[n], band = w->columnBand[pe__col(g0, w->body[i].x)];
        w->bandOf[i] = (uint8_t)band;
        count[band + 1]++;
    }
    w->bandBodyStart[0] = 0;
    for (int b = 0; b < bands; b++) w->bandBodyStart[b + 1] = w->bandBodyStart[b] + count[b + 1];
    for (int b = 0; b < bands; b++) count[b] = w->bandBodyStart[b];
    for (int n = 0; n < w->awakeCount; n++) {
        int i = w->awake[n];
        w->bandBody[count[w->bandOf[i]]++] = (uint16_t)i;
    }
}

/* Thread t gets bands bandPart[t] to bandPart[t + 1]. This only decides who does the
 * work, never what is done, so it may follow the thread count. */
static void share_bands(PeWorld *w)
{
    int bands = w->bands, threads = w->threads > 1 ? w->threads : 1;
    for (int t = 0; t <= threads; t++) {
        w->bandPart[t] = bands * t / threads;
        w->bodyPart[t] = w->bandBodyStart[w->bandPart[t]];
        w->groupPart[t] = w->bandPart[t];
    }
    /* Border and far groups are small: the last thread takes them on top of its bands. */
    w->groupPart[threads] = 2 * bands;
}

void pe__bands_build(PeWorld *w)
{
    place_cuts(w);
    for (int l = 1; l < PE_GRID_LEVELS; l++) level_columns(w, l);
    sort_bodies(w);
    share_bands(w);
}
