# engines/fluid

2D weakly compressible SPH (delta-SPH) in C11: AVX2 pair loop with a scalar fallback, an optional
thread pool, all state in one `Fluid` struct. `README.md` explains the method and holds the measured
numbers; this file is for working on the code.

The engine knows nothing about the demos: nothing here includes `shared/`, `demos/` or `web/`. The
repo's root Makefile builds it through `engine.mk`; the water demo is `demos/water/`.

## Commands

Run from this folder. Builds go to `build*/` and the window programs to `fluid*`, all gitignored.

| Command | Does |
|---|---|
| `make` / `make run` | Window program `./fluid` (High). Fetches raylib 6.2 into `third_party/raylib` the first time |
| `make LEVEL=0` (or 1, 2) | Everything at that quality level, in `build-l<LEVEL>/`; program `fluid-l<LEVEL>` |
| `make -j6 test` | 17 check groups, a few minutes. Add `LEVEL=n` for a level (all pass; free fall and pour-into-body are level-aware, see `README.md`) |
| `make -j3 test-fine` | The spacing-dependent checks on the finer build (`-DFINE`) |
| `make scalar` / `make test-scalar` | Build / test for CPUs without AVX2: no `-march`, `-mno-avx2`, `FLUID_REQUIRE_SCALAR` |
| `make bench CPU=3` | Timing on one pinned core; `THREADS=4` for wall-clock timing with threads |
| `make compile-all` | Every windowless build at every level: what CI should compile |

The root Makefile passes `-DFLUID_LEVEL=0/1/2` as the water demo's variant flags; `engine.mk` itself
never sets a level, so without one the engine is High.

## Levels (`src/params.h`)

| Build | Spacing | Steps per 60 Hz frame | Tank in particles | MAX_FLUID | MAX_N |
|---|---|---|---|---|---|
| `FLUID_LEVEL=0` Low | 0.08 m | 32 | 100 x 56 | 2,048 | 4,352 |
| `FLUID_LEVEL=1` Medium | 8/150 m | 48 | 150 x 84 | 4,608 | 8,448 |
| no flag, or `FLUID_LEVEL=2`, High | 0.04 m | 64 | 200 x 112 | 8,192 | 13,824 |
| `FINE` (not a level) | 0.0283 m | 92 | 283 x 158 | 16,384 | 27,648 |

- Every derived value follows `DX`: `SM_H`, `CELL`, `VOL`, grid size, wall layers (counted in particles),
  body skins and minimum sizes, pour and wall-paint lattices. `DT` stays proportional to `DX`, so the
  CFL margin is the same at every level.
- Scenes are written in metres (`src/scenes.c`) and rounded to whole particles. The Martin & Moyce
  column keeps an exact 2:1 shape by counting its height from its rounded width.
- **High must stay bit-identical to the original engine.** Check it without running anything: compile
  the physics files here and in the original folder with the same flags and compare `objdump -d`
  function by function. After UP-1/UP-2 the only difference is the added `fluid_init`.
- `FINE` and `FLUID_LEVEL` together are an error.

## Things that break easily

- **Slots are fixed ranges:** fluid from 0, walls from `MAX_FLUID`, body particles from `BODY0`. An index
  alone says what a particle is. Pack only live slots when drawing (the demo does).
- **`MAX_N` must stay below 32,768**, not 65,536: the AVX2 loop compares indices as signed 16-bit
  numbers. `params.h`, `grid.c` and `forces.c` all assert it.
- In `forces_compute`, every `hot_piece` pass, including the one for bodies, must finish before any
  pair loop starts. Otherwise momentum drifts.
- Sums into a body's force and torque stay on one thread. Changing the order of float sums breaks
  bit-identical results across thread counts.
- Density diffusion acts on density minus its hydrostatic part. Without that, still water swelled and
  its pressure drifted 18% in 40 s. A density floor was tried and removed because it caused swelling.
- In the water shader (`src/render.c`), `min(4.0 * s.r, s.b)` closes the dark gap between water and solids.
- The `#pragma omp simd` max reductions in `integrate_fluid` are written differently for clang (integer
  bit patterns) and GCC (the original comparison). Both give the same values; clang warns
  (`-Wpass-failed`) and runs scalar if they are merged back into one float form.
- `GRID_CELLS` uses float arithmetic, so its static assert in `grid.c` warns under `-Wpedantic` (it is
  a GNU extension, accepted by GCC and clang). The engine builds without `-Wpedantic`.

## Determinism

- Results are bit-identical for 1, 2, 3 and 4 threads, with or without floating bodies (`check-threads`).
- `FLUID_NO_THREADS` (automatic under Emscripten without pthreads) runs every `parallel_for` whole on
  the caller, which is exactly the one-thread path, so it gives the same results as one thread.
- `-DFLUID_THREADS=n` makes `fluid_init` (and so `fluid_create`) start with a pool of n threads. The
  water demo's `high-mt` variant uses it with `-pthread` under Emscripten (wasm threads); its Node
  test results match single-threaded High exactly. Without the flag the code is unchanged.
- There is **no** exact-repeat promise across machines or builds: AVX2 against scalar, and native
  against WebAssembly, differ in fused multiply-add and the 12-bit reciprocal, so trajectories drift
  apart. Never build with `-ffast-math`.

## Running checks

- Thread sanitizer: run with `setarch -R` (it crashed without). Address sanitizer needs `-static-libasan`.
- Benchmarks are noisy: compare versions by alternating runs on one pinned core and use the median.
- The shell is zsh: variables are not split into words, and unmatched globs are errors.
