# pe: 2D physics engine for circles

C11, no dependencies. raylib is used only by `demo/`; nothing in `src/` may include it.

- Build and run every test, normal and sanitized: `./check.sh`
- Benchmarks: `taskset -c 0 ./build/bench` (cpu 0 is a performance core here)
- Demo: `cmake -S . -B build-demo -G Ninja -DPE_DEMO=ON && cmake --build build-demo && ./build-demo/demo`
- Demo logic without a window: `./build-demo/demo --selftest`; a picture: `--shot SCENE FRAMES FILE [speed|pressure]`

Rules that are easy to break:

- No allocation anywhere in `src/`. All state is in `PeWorld`, which callers declare `static`.
- Runs must repeat bit for bit: no `-ffast-math`, and no order that depends on time or addresses.
- A sleeping body has `invMass == invInertia == 0`. Use `pe_mass()` when the real mass is needed.
- A sleeping body may rest only on static geometry or other sleeping bodies (see `src/sleep.c`).
- Overlap is fixed by moving positions, never through impulses (see `src/solver.c` for why).
- Changing `PE_MAX_RADIUS` or `PE_PAIR_REACH` changes the grid cell size.
