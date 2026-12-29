# The circle engine `pe`, for the root Makefile. Paths are relative to the repo root.
# Physics only: never demo/, tests/ or bench/.
circles_SRC := engines/circles/src/bands.c engines/circles/src/contact.c \
  engines/circles/src/forces.c engines/circles/src/grid.c engines/circles/src/interact.c \
  engines/circles/src/sleep.c engines/circles/src/solver.c engines/circles/src/threads.c \
  engines/circles/src/world.c
# Demos include only pe.h; the engine finds its own internal.h next to its sources.
circles_INC := -Iengines/circles/include
# Both builds. Runs must repeat bit for bit, and native must match web (SPEC 12.3):
# no fused multiply-add, never -ffast-math, never relaxed SIMD (BLD-3, BLD-4).
# -fno-math-errno lets sqrtf compile to one instruction; it does not change any result.
circles_CFLAGS := -ffp-contract=off -fno-math-errno
# The same as engines/circles/CMakeLists.txt with PE_NATIVE on (its default).
circles_CFLAGS_NATIVE := -march=native
# Emscripten runs the AVX2 solver as pairs of 128-bit WebAssembly SIMD operations. The
# solver uses no FMA intrinsics, so there is no -mfma. No pthreads on the web: the
# engine runs on the caller (PE_NO_THREADS, see src/threads.c).
circles_CFLAGS_WEB := -msimd128 -mavx2 -DPE_NO_THREADS
circles_LDLIBS_NATIVE := -lm -lpthread
