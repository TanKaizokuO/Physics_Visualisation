# 2D fluid simulation

Water-like particles that splash and settle in real time, in C11 on one CPU core
by default. Weakly compressible SPH, up to 8,192 particles (16,384 in the finer build), raylib for the window and input.
The particle size is chosen at compile time from three quality levels, so the same
engine also runs in a browser (see `demos/water/`).

## Run

```
make run            # fetches raylib 6.2 into third_party/ and builds it the first time
./fluid drop        # start with the falling drop (or: float) instead of the dam break
make -j6 test       # windowless checks, a few minutes
make bench CPU=0    # timing on one pinned core

./fluid --threads 4             # run the physics on 4 threads
make fluid-fine && ./fluid-fine # half the particle area, 4 threads by default
make test-fine                  # the spacing-dependent checks on the finer build
make test THREADS=4             # the checks with threads on
make bench THREADS=4            # unpinned, wall-clock time
make bench-fine                 # up to 16,000 particles on 1, 2 and 4 threads

make LEVEL=0 && ./fluid-l0      # a quality level (0 Low, 1 Medium, 2 High), see below
make bench LEVEL=1              # run, test, bench and scalar take LEVEL; builds go to build-l<LEVEL>/
make scalar                     # the build for CPUs without AVX2 (no -march, AVX2 off)
make test-scalar                # the checks on that build
make compile-all                # every windowless build at every level, nothing run
```

Needs gcc, make, git (for the raylib fetch), and the X11 and OpenGL development headers.
raylib is not stored in the repository: the Makefile clones release 6.2 into
`third_party/raylib`, which git ignores.

## Controls

| Input | Action |
|---|---|
| Left mouse | Use the selected tool |
| Right mouse | Stir |
| Wheel | Brush size |
| 1 2 3 4 5 | Pour, push, stir, draw wall, erase wall |
| 6 7 8 | Place a box, place a ball (Shift: heavy, so it sinks), grab and throw |
| X | Remove the body under the mouse |
| D / F / G | Dam break / falling drop / floating bodies |
| R / C | Restart / clear |
| Space, `.` | Pause, step while paused |
| S | Slow motion (1x, 1/2, 1/4) |
| Left / Right / Down | Tilt gravity / reset it |
| - / = | Viscosity |
| V | Switch between water surface and dots |
| P / H | Color dots by pressure / hide help |

## How it works

- Fixed timestep of 1/3840 s, 64 steps per frame, from the CFL limit
  `0.4 h / (c0 + v)` with a sound speed of 70 m/s.
- Density is evolved in time (delta-SPH), so each step needs one neighbor pass.
- A uniform grid builds neighbor lists with a 20% margin; they are reused until
  some particle has moved half the margin.
- Particles are sorted by cell, and the pair loop handles 8 neighbors at once
  with AVX2. A scalar version is used on CPUs without it.
- Floating boxes and balls are shells of moving boundary particles. The pair loop
  runs on them too and gives the reaction of the water, which pushes and turns each body.
- All state is one 2.8 MB block (5.5 MB in the finer build) allocated at startup.
  `fluid_init` sets up the same block in storage the caller owns instead, such as
  a static variable, so a program can run with no allocation at all.
- With `--threads N`, the force, integration and neighbor-list loops are shared
  out in small pieces that each thread takes when free, so fast and slow cores
  mix well. Results are bit-identical for any thread count. Sorting stays on one
  thread. Workers spin for 0.2 ms after a job and then sleep, so a paused or
  sleeping simulation uses no CPU. One thread uses no pool at all.
- Built with `-DFLUID_NO_THREADS` (automatic in WebAssembly without threads), the
  pool needs no pthreads and runs every loop on the calling thread: the same as
  one thread, with the same results.
- The finer build (`-DFINE`) has a 28 mm spacing instead of 40 mm and takes 92
  steps per frame.
- Walls are fixed particles, so drawn obstacles use the same code as the tank.

All tuning values are in `src/params.h`.

## Quality levels

`-DFLUID_LEVEL` (or `make LEVEL=`) sets the particle spacing and the steps per
frame at compile time. Without it the build is High, exactly as before: with
GCC 13 the physics files compile to the same machine code as the original engine
(checked by comparing object code; the only addition is `fluid_init`).

| Level | Spacing | Steps per frame | Time step | Dam break particles | Capacity | Simulation memory |
|---|---|---|---|---|---|---|
| 0 Low | 0.08 m | 32 | 1/1920 s | 1,500 | 2,048 | 0.87 MB |
| 1 Medium | 0.0533 m (8/150) | 48 | 1/2880 s | 3,375 | 4,608 | 1.68 MB |
| 2 High | 0.04 m | 64 | 1/3840 s | 6,000 | 8,192 | 2.75 MB |

- Each spacing divides both sides of the 8 x 4.48 m tank exactly (100 x 56,
  150 x 84 and 200 x 112 particles), so the walls line up.
- The time step stays in proportion to the spacing, so the stability margin is
  the same at every level.
- Scenes are described in metres and rounded to whole particles, so they keep
  their size at every level. The Martin & Moyce column keeps its exact 2:1 shape.
- Capacities scale with the particle area: every level holds the same volume of
  water. Sleep's speed threshold scales with the square root of the spacing.
- The checks in `make test` were tuned at High, and all 17 groups pass at every
  level (`make test LEVEL=0`, `LEVEL=1`). Particle-count thresholds scale with the
  particle area. Two checks needed a reason to differ below High, written next to
  them in `tests/test_fluid.c`:
  - *Free fall* scales its 0.1% with the time step (0.13% Medium, 0.2% Low). A new
    particle has no acceleration on its first step, so it falls exactly one step
    late, short of theory by `DT / t`: 0.052% at High, 0.104% at Low.
  - *Pour stays out of bodies* allows pour to refill, outside a body's margin, the
    row of water the body removed at exactly half a spacing from its side, which the
    brush's lattice lands on at Low. At High it still requires that nothing is poured.
  The water demo's own checks (`demos/water/test.c`) cover all three levels too.

**Low and Medium timings are not yet measured:** no timing number below applies
to them.

## Measured

At High (the default build). Core Ultra 9 285H, one core, CPU time, 64 steps per frame (budget 16.7 ms):

| Particles | Splashing | Settled |
|---|---|---|
| 1,000 | 1.8 ms | 1.6 ms |
| 3,000 | 4.8 ms | 4.4 ms |
| 6,000 | 9.7 ms | 8.5 ms |
| 8,000 | 13.0 ms | 11.3 ms |

Threads, median wall-clock time per frame (two runs for the normal build, one for
the finer one, with other programs running):

| Threads | 8,000 splashing | 8,000 settled | 16,000 finer, splashing | 16,000 finer, settled |
|---|---|---|---|---|
| 1 | 13.6-14.3 ms | 11.6-12.0 ms | 40.4 ms | 35.1 ms |
| 2 | 8.2-8.3 ms | 6.7-7.0 ms | 23.4 ms | 19.5 ms |
| 4 | 5.0-6.7 ms | 3.9-4.2 ms | 13.8 ms | 11.0 ms |

Threads shorten each frame but use more CPU in total. A few frames can take much
longer than the median when the CPU is hot or busy. Drawing adds about 1 ms.

Eight floating bodies (600 particles) in a settled 6,000-particle pool add about
0.8 ms per frame.

The dam front matches Martin & Moyce (1952) to 2.6% on average, with time aligned
at Z = 1.44 as in their Table 2. Without that alignment the difference is 9.6%.
At Low it matches to 2.7% (6.4% unaligned) and at Medium to 3.0% (8.4%); the
falling drop goes to sleep after 35 s at Low, 45 s at Medium and 44 s at High.

## Known limits

- Single particles can reach about 10% compression for a moment in hard impacts.
- If physics exceeds its budget, the fluid slows down instead of dropping frames.
- `-march=native` ties the binary to the CPU it was built on; `make scalar`
  builds one that runs on any x86-64 CPU. All 17 check groups pass on it
  (`make test-scalar`).
