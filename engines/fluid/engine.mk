# The fluid engine for the root Makefile (see the repo's CLAUDE.md). Paths are
# relative to the repo root. Physics sources only: src/main.c and src/render.c are
# the engine's own raylib program and never part of a demo.
#
# No FLUID_LEVEL here: without it the engine builds at High (0.04 m). A demo picks
# a level with its variant flags, e.g. -DFLUID_LEVEL=0 for Low.

fluid_SRC := engines/fluid/src/pool.c \
             engines/fluid/src/fluid.c \
             engines/fluid/src/grid.c \
             engines/fluid/src/forces.c \
             engines/fluid/src/scenes.c \
             engines/fluid/src/interact.c \
             engines/fluid/src/bodies.c
fluid_INC := -Iengines/fluid/src

# Both builds. The same flags as engines/fluid/Makefile. Never -ffast-math: the
# NaN checks and the bit-identical results for any thread count rely on IEEE rules.
fluid_CFLAGS := -O3 -std=c11 -Wall -Wextra -Wshadow -fopenmp-simd -fno-math-errno -fno-trapping-math

# Native: AVX2 when the machine has it, and the thread pool (one thread is the
# default, so a demo uses no extra threads unless it asks).
fluid_CFLAGS_NATIVE := -march=native -pthread
fluid_LDLIBS_NATIVE := -lm -lpthread

# WebAssembly: the AVX2 code compiles to 128-bit wasm SIMD through Emscripten's
# AVX2 headers; FMA becomes a separate multiply and add. No threads, so the pool
# runs every loop on the caller (FLUID_NO_THREADS; also automatic without
# -pthread). Relaxed SIMD is left off: it would make results depend on the CPU.
fluid_CFLAGS_WEB := -msimd128 -mavx2 -mfma -DFLUID_NO_THREADS
fluid_LDLIBS_WEB :=
