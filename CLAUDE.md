# pe: 2D physics engine for circles

C11, no dependencies. raylib is used only by `demo/`; nothing in `src/` may include it.

- Build and run every test, normal and sanitized: `./check.sh`
- Benchmarks: `taskset -c 0 ./build/bench` (cpu 0 is a performance core here)
- Demo: `cmake -S . -B build-demo -G Ninja -DPE_DEMO=ON && cmake --build build-demo && ./build-demo/demo`

Rules that are easy to break:

- No allocation anywhere in `src/`. All state is in `PeWorld`, which callers declare `static`.
- Runs must repeat bit for bit: no `-ffast-math`, and no order that depends on time or addresses.
- A sleeping body has `invMass == invInertia == 0`. Use `pe_mass()` when the real mass is needed.
- A sleeping body may rest only on static geometry or other sleeping bodies (see `src/sleep.c`).
- Overlap is fixed by moving positions, never through impulses (see `src/solver.c` for why).
- The grid has one level per size range (`level_radius` in `src/grid.c`); its last entry must be
  `PE_MAX_RADIUS`. Anything that walks cells must visit every level with a `count`.
- `PE_PAIR_REACH` sets the cell sizes. Faster pairs are found by `path_pairs` in `src/contact.c`.
