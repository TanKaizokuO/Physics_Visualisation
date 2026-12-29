// Workers spin briefly for the next job, because the gaps inside a step are far
// shorter than a wake-up, and then sleep so an idle simulation costs nothing.
#define _POSIX_C_SOURCE 200809L
#include "pool.h"

#ifdef FLUID_NO_THREADS
#include <stddef.h>
// No threads at all: no pool is ever made, and each loop runs as one piece on the
// caller. That is exactly what the threaded build does with a NULL pool (one
// thread, the default), so results are the same bit for bit.
Pool *pool_create(int threads) { (void)threads; return NULL; }
void  pool_destroy(Pool *p) { (void)p; }
int   pool_threads(const Pool *p) { (void)p; return 1; }

void parallel_for(Pool *p, int begin, int end, int grain, PoolFn fn, void *ctx) {
    (void)p; (void)grain;
    if (end > begin) fn(ctx, begin, end, 0);
}

#else
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#ifdef __SSE2__
#include <immintrin.h>
#define cpu_relax() _mm_pause()
#else
#define cpu_relax() ((void)0)
#endif

#define SPIN_NS 200000                     // longer than a grid sort, far shorter than a frame
#define WAIT_SPINS 4000                    // the caller's patience for the last pieces

struct Pool {
    // Job number, piece count and next free piece in one word, so that a late
    // worker can never claim a piece of a job that has already finished.
    _Alignas(64) _Atomic uint64_t ticket;
    _Alignas(64) _Atomic int done;         // pieces finished
    _Alignas(64) _Atomic int sleepers;
    atomic_bool quit;
    atomic_bool waiting;                   // the caller is asleep until the job ends
    // The job. Written only between jobs, read only while holding a piece.
    _Alignas(64) PoolFn fn;
    void *ctx;
    int begin, end, grain;
    pthread_mutex_t lock;
    pthread_cond_t wake, finished;
    int threads;
    struct Worker { Pool *pool; int id; pthread_t thread; } worker[POOL_MAX];
};

static inline uint32_t job_of(uint64_t t) { return (uint32_t)(t >> 32); }

// Takes pieces until none are left. Returns the job number last seen.
static uint32_t work(Pool *p, int id) {
    uint64_t t = atomic_load_explicit(&p->ticket, memory_order_acquire);
    for (;;) {
        unsigned pieces = (unsigned)(t >> 16) & 0xffff, next = (unsigned)t & 0xffff;
        if (next >= pieces) return job_of(t);
        if (!atomic_compare_exchange_weak_explicit(&p->ticket, &t, t + 1,
                memory_order_acquire, memory_order_acquire)) continue;
        int a = p->begin + (int)next * p->grain;
        int b = p->end - a > p->grain ? a + p->grain : p->end;
        p->fn(p->ctx, a, b, id);
        // Sequentially consistent with the caller's flag, as in wait_for_job.
        if (atomic_fetch_add(&p->done, 1) + 1 == (int)pieces && atomic_load(&p->waiting)) {
            pthread_mutex_lock(&p->lock);
            pthread_cond_signal(&p->finished);
            pthread_mutex_unlock(&p->lock);
        }
        t = atomic_load_explicit(&p->ticket, memory_order_acquire);
    }
}

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static bool news(Pool *p, uint32_t seen) {
    return job_of(atomic_load(&p->ticket)) != seen || atomic_load(&p->quit);
}

static void wait_for_job(Pool *p, uint32_t seen) {
    int64_t until = now_ns() + SPIN_NS;
    do {
        for (int k = 0; k < 32; k++) {
            if (news(p, seen)) return;
            cpu_relax();
        }
    } while (now_ns() < until);

    // The counter and the ticket are both sequentially consistent: either the
    // caller sees us counted and signals, or we see its new job and do not wait.
    pthread_mutex_lock(&p->lock);
    atomic_fetch_add(&p->sleepers, 1);
    while (!news(p, seen)) pthread_cond_wait(&p->wake, &p->lock);
    atomic_fetch_sub(&p->sleepers, 1);
    pthread_mutex_unlock(&p->lock);
}

static void *worker_main(void *arg) {
    struct Worker *w = arg;
    Pool *p = w->pool;
    uint32_t seen = 0;
    while (!atomic_load(&p->quit)) {
        wait_for_job(p, seen);
        seen = work(p, w->id);
    }
    return NULL;
}

// Only pieces already being run are left. If one takes long, its thread has been
// interrupted, perhaps by this very spin, so give up the core until it is done.
static void wait_for_pieces(Pool *p, int pieces) {
    for (int k = 0; k < WAIT_SPINS; k++) {
        if (atomic_load_explicit(&p->done, memory_order_acquire) == pieces) return;
        cpu_relax();
    }
    pthread_mutex_lock(&p->lock);
    atomic_store(&p->waiting, true);
    while (atomic_load(&p->done) != pieces) pthread_cond_wait(&p->finished, &p->lock);
    atomic_store(&p->waiting, false);
    pthread_mutex_unlock(&p->lock);
}

static void wake_all(Pool *p) {
    pthread_mutex_lock(&p->lock);
    pthread_cond_broadcast(&p->wake);
    pthread_mutex_unlock(&p->lock);
}

Pool *pool_create(int threads) {
    if (threads > POOL_MAX) threads = POOL_MAX;
    if (threads < 2) return NULL;
    Pool *p = aligned_alloc(64, (sizeof *p + 63) & ~(size_t)63);
    if (!p) return NULL;
    atomic_init(&p->ticket, 0);
    atomic_init(&p->done, 0);
    atomic_init(&p->sleepers, 0);
    atomic_init(&p->quit, false);
    atomic_init(&p->waiting, false);
    pthread_mutex_init(&p->lock, NULL);
    pthread_cond_init(&p->wake, NULL);
    pthread_cond_init(&p->finished, NULL);
    p->threads = 1;
    for (int i = 1; i < threads; i++) {
        p->worker[i] = (struct Worker){ .pool = p, .id = i };
        if (pthread_create(&p->worker[i].thread, NULL, worker_main, &p->worker[i])) break;
        p->threads++;
    }
    if (p->threads < 2) { pool_destroy(p); return NULL; }
    return p;
}

void pool_destroy(Pool *p) {
    if (!p) return;
    atomic_store(&p->quit, true);
    wake_all(p);
    for (int i = 1; i < p->threads; i++) pthread_join(p->worker[i].thread, NULL);
    pthread_mutex_destroy(&p->lock);
    pthread_cond_destroy(&p->wake);
    pthread_cond_destroy(&p->finished);
    free(p);
}

int pool_threads(const Pool *p) { return p ? p->threads : 1; }

void parallel_for(Pool *p, int begin, int end, int grain, PoolFn fn, void *ctx) {
    int n = end - begin;
    if (n <= 0) return;
    if (!p || n <= grain) { fn(ctx, begin, end, 0); return; }
    if (n / grain >= 0xffff) grain = n / 0x8000;
    int pieces = (n + grain - 1) / grain;

    p->fn = fn; p->ctx = ctx;
    p->begin = begin; p->end = end; p->grain = grain;
    atomic_store_explicit(&p->done, 0, memory_order_relaxed);
    uint32_t job = job_of(atomic_load_explicit(&p->ticket, memory_order_relaxed)) + 1;
    atomic_store(&p->ticket, (uint64_t)job << 32 | (uint64_t)pieces << 16);
    if (atomic_load(&p->sleepers)) wake_all(p);

    work(p, 0);
    wait_for_pieces(p, pieces);
}

#endif /* FLUID_NO_THREADS */
