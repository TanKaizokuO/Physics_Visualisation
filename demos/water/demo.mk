# The water demo: the SPH engine in engines/fluid, at three quality levels.
# Comments stay on their own lines (a comment after a value leaves spaces in it).
DEMOS += water
water_ENGINE := fluid
water_EXTRA_SRC :=
water_CFLAGS :=
# One build of everything per level (SPEC 8.2, WAT-1). The flag reaches the
# engine, the demo and test.c alike, so all three agree on the spacing.
# high-mt is High on 4 threads (the caller and 3 pthreads; plan v2, B4).
water_VARIANTS := low medium high high-mt
water_VARIANT_FLAGS_low := -DFLUID_LEVEL=0
water_VARIANT_FLAGS_medium := -DFLUID_LEVEL=1
water_VARIANT_FLAGS_high := -DFLUID_LEVEL=2
# High with the engine's thread pool. -UFLUID_NO_THREADS undoes engine.mk's
# WebAssembly default; FLUID_THREADS makes fluid_init start a pool of 4.
# Every object of a threaded wasm build needs -pthread (atomics, shared memory).
# Results are bit-identical for any thread count (engines/fluid/CLAUDE.md), so
# the same checks and tolerances apply. The native build of it is threaded too.
water_VARIANT_FLAGS_high-mt := -DFLUID_LEVEL=2 -UFLUID_NO_THREADS -DFLUID_THREADS=4 -pthread
# Its WebAssembly links (module, Node tests, benchmark): shared memory, still
# fixed in size (the test build's growth is turned off again: growth with
# threads makes every JS view of memory slow), and 3 Workers started with the
# module, so pthread_create never has to wait for the browser's event loop.
# Each thread's stack is STACK_SIZE (Emscripten's default for pthreads).
water_VARIANT_LDFLAGS_WEB_high-mt := -pthread -sPTHREAD_POOL_SIZE=3 -sALLOW_MEMORY_GROWTH=0
# Static state: 3.8 MB at High (2.75 MB simulation, 1.1 MB frame buffers), 2.3 MB
# at Medium, 1.2 MB at Low. 32 MB leaves ample room for the stack and the runtime.
water_MEMORY_MB := 32
