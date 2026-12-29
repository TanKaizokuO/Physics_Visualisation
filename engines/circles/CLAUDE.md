# pe: 2D physics engine for circles

C11, no dependencies. raylib is used only by `demo/`; nothing in `src/` may include it.

- Build and run every test, normal and sanitized: `./check.sh`
- Benchmarks: `taskset -c 0 ./build/bench [-t THREADS] [scene...]`. Cpus 0-5 are the fast cores here: use
  `taskset -c 0-5` with threads, and check first that nothing else is running on them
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

Threads, as measured on 2026-12-30 with 10,000 settled circles on cpus 0-5: solving takes 0.90 ms with 1
thread, 1.30 with 2, 1.2 with 4; at 32,000, 3.7 ms with 1 and 2.9-3.8 with 6. The pool is fine (independent
work runs 4.5x faster on 5 threads). The loss is bodies on the borders between threads, which change cores
once per colour: about 4,300 cache lines per substep with 2 threads. Ideas not tried: cut the world into
upright bands (piles are wider than tall), run each thread's inner contacts without waiting for the others
and the border ones after, and thread pair finding in the same bands.
