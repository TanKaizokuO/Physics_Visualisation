# pe: 2D physics engine for circles

C11, no dependencies. raylib is used only by `demo/`; nothing in `src/` may include it.

- Build and run every test, normal and sanitized: `./check.sh`
- Benchmarks: `taskset -c 0 ./build/bench [-t THREADS] [-b BANDS] [scene...]`. Cpus 0-5 are the fast cores
  here: use `taskset -c 0-5` with threads, and check first that nothing else is running on them
- Single-thread build, as on the web: `cmake -S . -B build-nt -G Ninja -DPE_NO_THREADS=ON`
- Inside Physics_Visualisation the root Makefile builds the engine from `engine.mk`; keep its source list
  and flags in step with `CMakeLists.txt`
- Demo: `cmake -S . -B build-demo -G Ninja -DPE_DEMO=ON && cmake --build build-demo && ./build-demo/demo`
- Demo logic without a window: `./build-demo/demo --selftest`; a picture: `--shot SCENE FRAMES FILE [speed|pressure]`

Rules that are easy to break:

- No allocation anywhere in `src/`. All state is in `PeWorld`, which callers declare `static`.
- Runs must repeat bit for bit: no `-ffast-math`, and no order that depends on time or addresses.
- A sleeping body has `invMass == invInertia == 0`. Use `pe_mass()` when the real mass is needed.
- A sleeping body may rest only on static geometry or other sleeping bodies (see `src/sleep.c`).
- Overlap is fixed by moving positions, never through impulses (see `src/solver.c` for why).
- The grid has one level per size range (`level_radius` in `src/grid.c`); its last entry must be
  `PE_MAX_RADIUS`. Anything that walks cells must visit every level with a `count`.
- `PE_PAIR_REACH` sets the cell sizes. Faster pairs are found by `path_pairs` in `src/contact.c`.
- Results must not depend on the thread count. Work given to `pe__parallel` may not touch what another
  part writes; within a colour, contacts share no moving body (see `src/solver.c`, `src/threads.c`).
- Native and web must give the same bits: no FMA (`-ffp-contract=off`, no `_mm256_fmadd_ps`), no
  approximate intrinsics (`_mm256_rsqrt_ps`, `_mm256_rcp_ps`), and no libm function other than `sqrtf`,
  `fabsf` and `ceilf` in the physics. `hypotf` and `acosf` were replaced for this (see `src/forces.c`).
- Band mode (`pe_set_solver_bands`, `src/bands.c`) must give the same bits for every thread count. Cuts
  depend only on the band count and the bodies. Inner groups of different bands, and borders two apart,
  share no moving body; each group is solved by one thread, start to end, in a fixed order. Band mode
  off must stay exactly the plain path.

Threads, as measured on 2026-12-30 with 10,000 settled circles on cpus 0-5: solving takes 0.90 ms with 1
thread, 1.30 with 2, 1.2 with 4; at 32,000, 3.7 ms with 1 and 2.9-3.8 with 6. The pool is fine (independent
work runs 4.5x faster on 5 threads). The loss is bodies on the borders between threads, which change cores
once per colour: about 4,300 cache lines per substep with 2 threads.

Band mode, written on 2026-12-30 to remove that loss. Its tests pass (`check.sh`, TSan included, first run
2026-12-30), but its speed is **not yet measured**. The world is cut
into upright bands of about equal awake bodies, at level-0 grid columns. Each thread finds the pairs of
its bands into its own part of `found` (scratch memory shared with `batch`), then the contacts are sorted
by group: inner per band, border k between bands k and k + 1, and far. Each thread colours and solves its
bands' inner groups with no barrier between colours; then even borders, odd borders and the far group
follow, so a pass has three barriers. `accelerate` and `move` use the same bands. Still on one thread:
the grid build, cutting the bands, and colouring the border groups. If a band runs out of scratch room or
meets more than `PE_BAND_WAKES` sleepers to wake, pair finding is redone on one thread for that step.
Expected speedup: unknown until measured (the earlier guess was about 1.5x at 10,000 circles). To measure:
`taskset -c 0-5 ./build/bench -t N -b 12 settled scaling` for N = 1, 2, 3, 6, and compare wall50 within
band runs only, as band mode reaches slightly different states.
