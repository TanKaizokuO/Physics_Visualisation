/* A small pool of worker threads, shared by all worlds and started on demand.
 *
 * Work is a function over a range, cut into one part per thread. A thread always
 * gets the same part, so it keeps meeting the bodies already in its own cache;
 * letting threads take any part made them slower than one thread alone. If a
 * worker is late, as on a busy machine, the caller does that part itself. So who
 * runs which part can vary: only pass work whose parts don't affect each other,
 * or results will stop repeating. */
#define _POSIX_C_SOURCE 200809L
#include "internal.h"

#ifdef PE_NO_THREADS
/* Built without threads (the web build without pthreads; see internal.h). The same
 * functions run every part on the caller, so results are those of one thread. */

int pe_set_threads(PeWorld *w, int count)
{
    (void)count;
    w->threads = 1;
    return 1;
}

void pe__threads_begin(PeWorld *w)
{
    w->usingPool = false;
}

void pe__threads_end(PeWorld *w)
{
    w->usingPool = false;
}

void pe__parallel(PeWorld *w, PeRangeFn *fn, const void *arg, int first, int last, int least)
{
    (void)least;
    if (last > first) fn(w, arg, first, last);
}

void pe__parallel_parts(PeWorld *w, PeRangeFn *fn, const void *arg, const int *bound)
{
    fn(w, arg, bound[0], bound[w->threads > 1 ? w->threads : 1]);
}

#else

#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#ifdef __x86_64__
#include <immintrin.h>
#define relax() _mm_pause()
#else
#define relax() ((void)0)
#endif

#define LATE 60 /* pauses, about 2 us, before the caller does a missing part */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static int started;         /* workers that exist; guarded by lock */
static atomic_flag taken = ATOMIC_FLAG_INIT; /* a world is using the pool */
static atomic_int active;   /* workers that should be looking for work */

/* The current job. Written only when no part is unfinished, and read only by
 * threads that have claimed a part of it. */
static struct {
    PeWorld *w;
    PeRangeFn *fn;
    const void *arg;
    int bound[PE_MAX_THREADS + 1];
} job;
static _Atomic uint64_t current; /* job number * 256 + parts in the job */
/* Number of the last job in which each part was claimed. All parts of a job are
 * claimed before the next starts, so a late thread can't claim a finished one. */
static struct { _Alignas(64) _Atomic uint64_t claimed; } part[PE_MAX_THREADS];
static _Alignas(64) atomic_int finished; /* parts of this job that are done */

static bool run_part(int index)
{
    uint64_t c = atomic_load_explicit(&current, memory_order_acquire), number = c >> 8;
    if (index >= (int)(c & 255)) return false;
    uint64_t old = atomic_load_explicit(&part[index].claimed, memory_order_relaxed);
    if (old >= number || !atomic_compare_exchange_strong_explicit(&part[index].claimed, &old, number,
                                                                  memory_order_acquire, memory_order_relaxed))
        return false;
    if (job.bound[index] < job.bound[index + 1])
        job.fn(job.w, job.arg, job.bound[index], job.bound[index + 1]);
    atomic_fetch_add_explicit(&finished, 1, memory_order_release);
    return true;
}

static void pause_a_little(int *spins)
{
    if (++*spins < 2000) relax();
    else sched_yield();
}

static void *worker(void *arg)
{
    int index = (int)(intptr_t)arg;
    for (;;) {
        pthread_mutex_lock(&lock);
        while (atomic_load(&active) <= index) pthread_cond_wait(&wake, &lock);
        pthread_mutex_unlock(&lock);
        for (int spins = 0; atomic_load_explicit(&active, memory_order_relaxed) > index;) {
            if (run_part(index + 1)) spins = 0;
            else pause_a_little(&spins);
        }
    }
    return NULL;
}

int pe_set_threads(PeWorld *w, int count)
{
    count = pe_clampi(count, 1, PE_MAX_THREADS);
    pthread_mutex_lock(&lock);
    while (started < count - 1) {
        pthread_t id;
        if (pthread_create(&id, NULL, worker, (void *)(intptr_t)started) != 0) break;
        pthread_detach(id);
        started++;
    }
    w->threads = pe_clampi(count, 1, started + 1);
    pthread_mutex_unlock(&lock);
    return w->threads;
}

void pe__threads_begin(PeWorld *w)
{
    /* If another world has the pool, this one works alone: same result, slower. */
    w->usingPool = w->threads > 1 && !atomic_flag_test_and_set_explicit(&taken, memory_order_acquire);
    if (!w->usingPool) return;
    pthread_mutex_lock(&lock);
    atomic_store(&active, w->threads - 1);
    pthread_cond_broadcast(&wake);
    pthread_mutex_unlock(&lock);
}

void pe__threads_end(PeWorld *w)
{
    if (!w->usingPool) return;
    w->usingPool = false;
    atomic_store(&active, 0);
    atomic_flag_clear_explicit(&taken, memory_order_release);
}

static void run_job(PeWorld *w, PeRangeFn *fn, const void *arg, const int *bound, int parts)
{
    job.w = w;
    job.fn = fn;
    job.arg = arg;
    for (int i = 0; i <= parts; i++) job.bound[i] = bound[i];
    atomic_store_explicit(&finished, 0, memory_order_relaxed);
    uint64_t number = (atomic_load_explicit(&current, memory_order_relaxed) >> 8) + 1;
    atomic_store_explicit(&current, number << 8 | (uint64_t)parts, memory_order_release);
    run_part(0);
    for (int spins = 0; atomic_load_explicit(&finished, memory_order_acquire) < parts;) {
        pause_a_little(&spins);
        if (spins == LATE)
            for (int i = 1; i < parts; i++) run_part(i);
    }
}

void pe__parallel(PeWorld *w, PeRangeFn *fn, const void *arg, int first, int last, int least)
{
    int n = last - first, parts = w->usingPool ? pe_clampi(n / least, 1, w->threads) : 1;
    if (n <= 0) return;
    if (parts == 1) {
        fn(w, arg, first, last);
        return;
    }
    int bound[PE_MAX_THREADS + 1];
    for (int i = 0; i <= parts; i++) bound[i] = first + (int)((int64_t)n * i / parts);
    run_job(w, fn, arg, bound, parts);
}

void pe__parallel_parts(PeWorld *w, PeRangeFn *fn, const void *arg, const int *bound)
{
    /* threads is 0 straight after pe_init(), which means one */
    if (w->usingPool) run_job(w, fn, arg, bound, w->threads);
    else fn(w, arg, bound[0], bound[w->threads > 1 ? w->threads : 1]);
}

#endif /* PE_NO_THREADS */
