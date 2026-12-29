// A small persistent thread pool for the short parallel loops inside one step.
#ifndef POOL_H
#define POOL_H

#define POOL_MAX 16                        // threads, the caller included

// FLUID_NO_THREADS builds the pool without pthreads: the same calls, with every
// loop run whole on the calling thread. WebAssembly without shared memory has no
// threads, so that build gets it automatically.
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__) && !defined(FLUID_NO_THREADS)
#define FLUID_NO_THREADS 1
#endif

typedef struct Pool Pool;
// Handles [begin, end). thread is 0..pool_threads-1, for per-thread results.
typedef void (*PoolFn)(void *ctx, int begin, int end, int thread);

Pool *pool_create(int threads);            // NULL if threads < 2, none could start,
                                           // or FLUID_NO_THREADS is set
void  pool_destroy(Pool *p);               // NULL is fine
int   pool_threads(const Pool *p);         // 1 for NULL

// Cuts [begin, end) into pieces of grain indices that threads take as they
// become free, so a slow core simply takes fewer. The caller takes part and
// the call returns when every piece is done. Call from one thread only.
void  parallel_for(Pool *p, int begin, int end, int grain, PoolFn fn, void *ctx);

#endif
