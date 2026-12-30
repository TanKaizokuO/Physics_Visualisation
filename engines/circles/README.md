# pe: a 2D physics engine for circles

`pe` simulates thousands of circles in a box: piles that settle and sleep, friction and spin,
bouncing, links, and a few extra forces. It is plain C11 with no dependencies, allocates no memory
(the whole state is one `PeWorld` that you declare `static`), and repeats bit for bit: the same
start and the same calls give the same `pe_hash()`, with any number of threads, and natively and
in WebAssembly alike.

- Circles from 0.05 m to 2 m across, up to 32,768 of them, plus walls and up to 256 static line segments
- Rods, ropes, springs and breakable links; dragging; queries, raycasts and explosions
- Attractors, wind and water zones (buoyancy and drag), motors, conveyor belts
- Impact reports (`PeHit`) for sounds and effects
- An AVX2 solver for 8 contacts at a time, with a scalar twin that gives the same bits
- Optional worker threads, and an opt-in band mode meant to make them pay off (not yet measured)

The raylib demo in `demo/` shows eight scenes; it is the only part that uses raylib.

## Using it

```c
#include "pe.h"

static PeWorld world; /* about 16 MB: keep it out of the stack */

int main(void)
{
    if (!pe_init(&world, 60, 40)) return 1; /* a 60 m x 40 m box, y up */
    for (int i = 0; i < 1000; i++) {
        PeBodyDef d = pe_body_def(1 + (float)(i % 50) * 1.1f, 5 + (float)(i / 50) * 1.1f, 0.2f);
        pe_spawn(&world, &d);
    }
    int floor = pe_add_segment(&world, 0, 2, 60, 4, 0); /* a slope, material 0 */
    pe_set_belt(&world, floor, 1.5f);                   /* ... that moves */

    for (int frame = 0; frame < 600; frame++) {
        pe_step(&world); /* always 1/60 s */
        for (int i = 0; i < world.hitCount; i++) { /* world.hit[i]: who hit what, how fast */ }
    }
    PeId first = pe_id_at(&world, 0);
    const PeBody *b = pe_get(&world, first); /* NULL once the body is gone */
    return b && b->y > 0 ? 0 : 1;
}
```

Handles (`PeId`) carry a generation, so a handle to a destroyed body or link is detected and
ignored. A sleeping body has zero inverse mass; use `pe_mass()` for the real one. Settings such as
`gravityX`, `gravityY`, `substeps` and `sleeping` are plain fields that may change between steps.
Everything else goes through the functions in `include/pe.h`, which documents each one.

Threads are optional:

```c
pe_set_threads(&world, 6);       /* the caller plus 5 workers, shared by all worlds */
pe_set_solver_bands(&world, 12); /* opt in to band mode; 0 turns it off */
```

## Building and testing

```sh
cmake -S . -B build -G Ninja && cmake --build build   # library, 11 test programs, bench
./check.sh                                           # every test, normal and sanitized, plus TSan
taskset -c 0 ./build/bench [scene...]                # rain settled asleep gas scaling
taskset -c 0-5 ./build/bench -t 6 -b 12 settled      # 6 threads, 12 bands
```

CMake options: `PE_NATIVE` (default on: `-march=native`), `PE_SANITIZE`, `PE_TSAN`, `PE_DEMO`
(fetches raylib 6.2), and `PE_NO_THREADS`, which builds the single-thread version the web uses.
Inside this repo the root Makefile builds the engine from `engine.mk`, natively and with
Emscripten.

## Design notes

**Contacts are predicted.** A pair that will meet during the step gets a contact now, with the
normal it will have at the moment of impact, so fast circles never pass through each other and
near misses stay misses. Pairs come from a layered uniform grid, one level per size range; pairs
that close faster than a cell allows are found by sweeping their path (`src/contact.c`).

**The solver** (`src/solver.c`) runs sequential impulses with warm starting over 4 substeps. Overlap
is removed by moving positions, never through impulses, so deep piles don't buzz; resting contacts
are pushed a little further than their own error asks for, which spreads load through piles faster.
Restitution is applied once at the end of the step against the speeds at impact, which conserves
energy at e = 1.

**Coloured batches.** Contacts are coloured so that no two of one colour share a moving body. Those
can be solved in any order with the same result, so they go 8 at a time through AVX2. The scalar
path does the same sums in the same order and gives the same bits; tests check both.

**Sleeping.** Islands of touching bodies that stay still for 30 steps freeze. A sleeping body may
rest only on static geometry or other sleeping bodies, and waking spreads through every loaded
contact, so nothing is left hanging in the air.

**Threads.** The plain threaded solver cuts every colour among the threads. It gives the same bits
as one thread but no speedup, because bodies on the cuts change cores once per colour. Band mode
(`src/bands.c`) cuts the world instead, into upright strips holding about the same number of awake
bodies, at positions that depend on the band count and the bodies, never on the thread count. Each
thread then finds the pairs of its bands and colours and solves all their contacts without waiting
for the others. Contacts that join two bands are solved after them, the even borders together, then
the odd ones, then any that span more than two bands, so a pass has three barriers instead of one
per colour. The same bands split the integration loops. Band mode gives the same bits for every
thread count, but not the same bits as band mode off, since the work is done in another order.

**Repeating bit for bit, natively and on the web.** No `-ffast-math`, fused multiply-add off
(`-ffp-contract=off`), and no order that depends on time or addresses. The physics uses only
`+ - * /`, `sqrtf` and comparisons, which IEEE 754 defines exactly. The AVX2 code uses no FMA and no
approximate reciprocals; Emscripten turns each 8-wide operation into two exact 4-wide ones, and its
`_mm_min_ps`/`_mm_max_ps` keep x86's choice of operand. `hypotf` was replaced by a plain square root,
and the water zones' `acosf` by a copy of musl's, because C libraries round those differently. The
native-against-web hash check (SPEC 12.3, `make parity` at the repo root) was first run on
2026-12-30: the Circles demo's default scene (Funnel and pegs, 3,000 circles, seed 1) gave the same
`pe_hash()` after 3,600 steps natively (gcc, `-march=native`, AVX2) and in WebAssembly (Emscripten,
SIMD128), recorded in `results/circles-parity.json`.

## Measured so far

All measured on 2026-12-30 in the engine's original repository (commit `4c2e5aa` or just before), on
an Intel Core Ultra 9 285H, before the band mode and the `hypotf`/`acosf` changes. The plain path's
work is unchanged since, but nothing below has been measured again.

| What | Conditions | Result |
|---|---|---|
| Typical step, 10,000 circles | one thread on cpu 0, quiet machine | rain 1.86 ms (p99 2.11), settled 1.83 ms, gas 0.60 ms, asleep about 0 |
| Energy drift, gas scene | 10,000 circles, e = 1, 10 s | -0.43% |
| Worst overlap | settled pile of 10,000 | 2.6 mm |
| Pair finding / colouring, batching, storing impulses and bounce set-up | 10,000 circles, one thread | 0.75 ms / about 0.3 ms together |
| Solve, plain threads | 10,000 settled circles, cpus 0-5 | 0.90 ms with 1 thread, 1.30 with 2, 1.2 with 4 |
| Solve, plain threads | 32,000 circles | 3.7 ms with 1 thread, 2.9-3.8 with 6 |
| Pool overhead | independent work on 5 threads | 4.5 times faster than one |
| Band mode | any | **not measured yet** |

`PeWorld` was 15.24 MiB then; band mode's tables make it 16,350,848 bytes (15.59 MiB), as the
compiler reports. A first guess at band mode was about 1.5 times faster at 10,000 circles on several
threads. It is a guess, not a measurement.

## Limits

- Very deep piles settle slowly: 32,000 circles still had 33 mm of overlap at step 6,000 (measured
  with an earlier solver).
- A 2 m circle hitting a bed of small ones at 30 m/s overlapped them by up to 210 mm for a moment
  (measured with an earlier solver, not repeated).
- 200 circles hitting one light circle in the same step gain energy.
- 10,000 circles of 0.05 m took about 11 ms a step (one run, under load, earlier solver).
- Buoyancy is exact only when gravity points straight down.
- A circle dropped on a belt starts at a third of the belt's speed, as a real rolling disc would,
  and catches up only through `angularDamping`.
- Band mode needs up to 16 bands (`PE_MAX_BANDS`). It pays off only if the bands hold similar work,
  so pick a band count that your thread counts divide. When too many sleepers are hit at once, or a
  band's share of scratch memory runs out, pair finding is repeated on one thread for that step:
  the same result, slower.
- Native against web has been compared on one scene, which sets up no body with `sinf`/`cosf` (see
  above). Scenes that do must compute those the same way on both, since C libraries round them
  differently.

## License

MIT, as the rest of this repository (see `LICENSE` at its root). `src/forces.c` contains musl's
`acosf`, from FreeBSD and originally Sun Microsystems, under its own permissive notice, which is
kept in the file.
