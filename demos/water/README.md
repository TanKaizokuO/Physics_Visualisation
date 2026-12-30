# Water

Thousands of particles that splash, slosh and settle like water in an 8 x 4.48 m tank. The physics
is the SPH engine in `engines/fluid`, unchanged; this folder adapts it to the demo interface in
`shared/demo.h` and checks it against an experiment.

| File | What |
|---|---|
| `demo.c` | The nine interface functions: scenes, tools, parameters, the frame |
| `water.h` | Ids shared by `demo.c` and `test.c`, and two engine hooks for the test |
| `test.c` | The physics checks (WAT-9), written to `results/` |
| `demo.mk` | Build settings: engine `fluid`, variants `low`, `medium`, `high`, `high-mt` |

## Method

Weakly compressible smoothed particle hydrodynamics in 2D (delta-SPH form). Each particle carries a
fixed volume of water `V = DX^2` (mass `rho0 V` per metre of depth, `rho0` = 1000 kg/m^3).

- **Kernel.** Wendland C2 with smoothing length `h = 1.3 DX` and support `2h`:
  `W(r) = 7 / (4 pi h^2) (1 - q/2)^4 (2q + 1)`, `q = r/h`.
- **Pressure.** Tait equation `p = B ((rho/rho0)^7 - 1)`, `B = rho0 c0^2 / 7`, clamped at zero, so
  particles push but never pull (no tensile instability, and no surface tension either).
- **Speed of sound.** `c0` = 70 m/s, ten times the fastest flow (a 2.4 m column falls to about
  `sqrt(2 g H)` = 6.9 m/s). The Mach number stays near 0.1, so density varies by about 1%.
- **Density.** The density error `s = rho/rho0 - 1` is integrated in time, not summed, so one
  neighbour pass per step is enough:
  `ds_i/dt = sum_j V (v_i - v_j) . grad W_ij + diffusion`. The diffusion term (delta = 0.1) acts only
  on the part of density that hydrostatics does not explain (Fourtakas et al. 2019); without that,
  still water swells.
- **Momentum.** `dv_i/dt = -sum_j m (p_i/rho_i^2 + p_j/rho_j^2 + Pi_ij) grad W_ij + g`, with
  Monaghan's artificial viscosity `Pi_ij = -alpha c0 h (v_ij . r_ij) / (rho0 (r_ij^2 + 0.01 h^2))`.
- **Time.** Leapfrog with a fixed step `DT` from the CFL limit `0.4 h / (c0 + v)`: velocity and density
  live at half steps and are extrapolated to the full step for the force pass. Speeds are clamped at
  14 m/s to protect that limit.
- **Walls.** Three layers of fixed particles around the tank; drawn walls are the same particles.
  Their density follows the fluid pressing on them, never below rest.
- **Floating objects.** Boxes and balls are shells of moving particles. The pair loop runs on them
  too, and the reaction of the water moves and turns each one; there is no separate buoyancy code.
- **Neighbours.** A uniform grid builds neighbour lists with a 20% margin, reused until a particle has
  moved half of it. The pair loop takes 8 neighbours at a time with AVX2 (natively) or the same code
  through Emscripten's AVX2 headers as 128-bit WebAssembly SIMD.

## Quality levels

One WebAssembly file per level (WAT-1): spacing is fixed at compile time by `-DFLUID_LEVEL`.

| Level | Variant | Spacing | Steps per 1/60 s | Time step | Dam break | Capacity | Static state |
|---|---|---|---|---|---|---|---|
| Low | `water-low` | 0.08 m | 32 | 1/1920 s | 1,500 particles | 2,048 | 1.2 MB |
| Medium | `water-medium` | 0.0533 m (8/150) | 48 | 1/2880 s | 3,375 particles | 4,608 | 2.3 MB |
| High | `water-high` | 0.04 m | 64 | 1/3840 s | 6,000 particles | 8,192 | 3.8 MB |
| High, threaded | `water-high-mt` | 0.04 m | 64 | 1/3840 s | 6,000 particles | 8,192 | 3.8 MB |

**Threaded High** (`water-high-mt`, plan v2 B4) is High with the engine's thread pool on four threads:
the caller and three pthreads, which Emscripten starts as Web Workers together with the module
(`-pthread -sPTHREAD_POOL_SIZE=3`, memory shared and still fixed in size). Threads need
SharedArrayBuffer, so the site sends the cross-origin isolation headers (COOP and COEP, in
`web/_headers`), and the page loads this variant only when `crossOriginIsolated` is true and the
browser reports at least 4 cores; otherwise High is `water-high`. The engine's results do not depend
on the thread count, so the same checks and tolerances apply: every value in
`results/water-high-mt-<build>.json` equals the one in `water-high-<build>.json`.

Every level keeps the time step in proportion to the spacing, so the stability margin is the same.
Scenes are described in metres and keep their size; each is rounded to whole particles. The page
chooses the level (SPEC 8.2: Medium with a mouse, Low on a touch screen).

**Speed** (WAT-4; the `make bench` and `make bench-web` programs, 30 December 2026). Median time of
one 60 Hz frame (`demo_advance(1/60)` plus `demo_frame`) over 600 frames after 120 warm-up frames,
one pinned 5.4 GHz core of a Core Ultra 9 285H, WebAssembly in Node 22:

| Level | Dam break, native | Dam break, WebAssembly | Falling drop, native | Falling drop, WebAssembly |
|---|---|---|---|---|
| Low | 1.27 ms | 2.31 ms | 1.37 ms | 2.55 ms |
| Medium | 4.06 ms | 7.49 ms | 4.63 ms | 8.45 ms |
| High | 9.68 ms | 17.3 ms | 10.6 ms | 19.0 ms |

WebAssembly takes 1.8 times as long as native at every level (128-bit SIMD instead of AVX2, no FMA).
Packing the frame, mirrored blobs included, costs at most 0.02 ms; water at rest costs no physics.
The page allows the physics 10 ms per frame (`web/js/loop.js`), so on this laptop Low and Medium
keep real time and High runs at about 0.55 times real time; on a busy machine Medium slows down too,
and WAT-3 then drops a level. Holding Pour fills the tank to its capacity, and a frame then costs
what that many particles cost (26 ms in WebAssembly at High, 8,192 particles); the pour itself, and
drawing or erasing walls, add at most a few milliseconds while the stroke lasts.

## Controls

**Scenes:** Dam break (default), Falling drop, Empty tank, Floating objects, Martin & Moyce test. The
empty tank has no water, so loading it selects Pour; the page reads parameters back after a scene loads.
The Martin & Moyce test is the engine's column scene, the one the headline check measures (a column
1.2 m wide and twice as tall, rounded to whole particles), with its live chart against the paper.

**Tools** (parameter 0, the `tool_param`). Pointer 0 only (TCH-4); pouring and drawing run once per
`demo_advance`, never once per event (IF-2).

| Tool | Does |
|---|---|
| Push (default, WAT-7) | Pushes water out of the brush, up to 6 m/s |
| Pour | Fills free spots under the brush with new water |
| Stir | Drags water along with the pointer's speed (IF-1); a pointer held still stops stirring |
| Draw wall | Paints solid particles on the particle lattice; fast strokes are filled in (up to 4 stamps per frame) |
| Erase wall | Removes drawn walls (never the tank) and any object the brush touches |
| Grab | Holds an object on a critically damped spring; letting go throws it |
| Box, Ball | A tap drops a box or ball sized by the brush that floats (density 0.5); with the secondary button it sinks (2.0) |

With any of the first five tools, the secondary (right) button stirs, as in the native program.

**Parameters**

| Id | Name | Range | Default | Notes |
|---|---|---|---|---|
| 1 | Brush size | 0.12 to 1.0 m | 0.3 (touch 0.4) | |
| 2 | Gravity tilt | -60 to 60 degrees | 0 | Gravity turned from straight down; positive pulls right |
| 3 | Viscosity | 0.01 to 0.5 | 0.03 | See below |
| 4 | Slow motion | toggle | off | A quarter of real time |
| 5 | Look | Water, Dots | Water | Read by the page to choose its renderer |
| 6 | Neighbour grid | toggle, `"overlay": true` | off | Inside view, below |

**Viscosity** maps one to one onto the engine's artificial viscosity coefficient `alpha` (the native
`-` / `=` keys change the same number within the same range). It is a numerical damping term, not
water's real viscosity: in 2D it acts like a kinematic viscosity of about `alpha c0 h / 8`, which at
the default and High is 0.014 m^2/s, far above water's 1e-6. Because it is proportional to `h`, the
same setting makes coarser levels slightly more viscous.

**Action:** Clear (removes water, drawn walls and objects; the tank stays).

**Metrics** (index, name, unit): 0 Particles; 1 Physics (ms), the wall time of the physics for one 60 Hz
frame's worth of steps (smoothed), comparable with the engine's benchmarks; 2 Compression (%), the largest
density error of any particle; 3 Front error (%), the Martin & Moyce test's mean error over the paper's
points passed so far (0 in other scenes); 4 Energy (%), kinetic plus potential energy as a share of its
value at the last touch (0 while it is not tracked); 5 Mean compression (%), over all particles.

## Live proof on the page

The frame carries charts (shared/demo.h, version 2). Points are taken per engine step, never from the
wall clock, so the same scene always gives the same charts.

| Chart (`info`) | Scenes | Series 0 (measured) | Series 1 (reference) |
|---|---|---|---|
| 0 Dam front vs Martin & Moyce (1952): Z = front ÷ a against T = t·√(2g/a) | Martin & Moyce test | The front, every quarter of a 1/60 s frame for 1.5625 s | The paper's 15 measured points (Table 2) |
| 1 Energy since the last touch, % of start | Every scene without objects | Kinetic + potential energy | 100%, the start |
| 2 Mean compression, % | Every scene with water | Mean density error | 1%, the limit in the tests |

**Why these prove something.**

- *Dam front.* It is the headline check, live. The front is recorded after every engine step exactly as
  `test.c` records it (largest x plus half a spacing, over the column width a), and the clock is shifted
  by the same rule: the first step at which Z reaches 1.44 is put at T = 1.19, as Martin & Moyce did for
  their own runs, because the release could not be timed. Until the front gets there the curve is shown
  unshifted. Each of the paper's points is compared at the same step index the test uses, so once all 15
  are passed the Front error metric is the headline's mean error; `test.c` runs the scene at 60 Hz, as
  the page does, and checks that it shows the headline's own number.
- *Energy.* Pressure, viscosity and the walls can only turn kinetic energy into heat, never back, so the
  line must stay at or below 100% while nothing is touched (the dam break test allows 1% above the start
  for rounding; `results/` holds what each level measures). A touch, a tilt or Clear adds or removes energy, so the chart starts
  again from 100% once the pointer is let go. With floating objects it is not drawn: objects trade energy
  with the water and the sum counts the water alone.
- *Mean compression.* Weakly compressible SPH is honest only while the water barely compresses: the
  tests require the mean density error to stay under 1% (and single particles under 15%).

**Equations** (with the metrics shown live): p = ρ₀c₀²/7 · ((ρ/ρ₀)⁷ − 1), c₀ = 70 m/s (Compression, Mean
compression); Z = x_front ÷ a, T = t·√(2g/a) (Front error); E = Σ ½mv² + mgy, never above its start
(Energy).

**Inside view: Neighbour grid.** The engine sorts particles into square cells of 2h plus a skin (`CELL`,
about 3.1 spacings), so every neighbour of a particle lies in the 3 × 3 block of cells around its own,
and only those within the kernel radius 2h push on it. The overlay draws the grid over the tank (faint),
that block and the kernel circle around the pointer (around a spot in the dam before any pointer), and
marks the particles the search visits: bright inside the kernel, dim outside it.

**Autoplay** (Dam break, Push): sweeps through the collapsing column, then back, in a 7 s loop.

## Time

The demo steps the engine at its own fixed step with `demo_kit_advance` (TIME-1..3). Steps are far
shorter than a frame, so there is no blending (TIME-4). With slow motion on, `demo_advance` simulates
a quarter of the time asked for but **returns the real seconds covered** (simulated time divided by
0.25), so the page's speed reading still means "keeping up" and slow motion is never mistaken for a
device that is too slow (WAT-3).

Sleep is on (WAT-8): once nothing has moved faster than the engine's threshold for a second, the
physics stops until something disturbs it (a tool, a new particle or object, a gravity change). While
the fluid sleeps and no pointer is down, `frame.changed` is 0; the frame on which it falls asleep is
still drawn, because falling asleep zeroes every speed and so every colour. Every scene falls asleep
at every level (simulated time, native, untouched): the dam break after 42 s at Low, 51 s at Medium
and 69 s at High, the falling drop after 35, 45 and 44 s, the floating objects after 15, 18 and 19 s.

## Frame

The view is the tank, `(0, 0)` to `(8, 4.48)`. Layers, in drawing order:

| Layer | Kind | Flags | Palette | Contents |
|---|---|---|---|---|
| Water | points | `WATER` | speed | One point per fluid particle; `value` = speed / 6 m/s, clamped to 0..1 |
| Solids | points | `SOLID` | mono | Water look only: wall and object particles, for the surface shader |
| Walls | points | none | mono | Wall particles as dots (value 0.56, grey) |
| Object fills | triangles | none | heat | Two triangles per box, a 20-triangle fan per ball; orange if it floats, dark red if it sinks; the grabbed one has the selected style |
| Object particles | points | none | heat | The shells' particles as dots |
| Brush | lines | none | mono | The brush outline, ghost style, while the pointer is down or a mouse hovers |
| Grid | lines | none | mono | Inside view, empty when off: grid lines (ghost), the 3 × 3 block and the kernel circle |
| Block | points | none | heat | Inside view, empty when off: particles in the block, bright inside the kernel radius |

- In the **Water** look, water and solid points have the native blob radius, `2 DX`, and fluid
  particles within `2 DX` of a tank side are mirrored across it, as `engines/fluid/src/render.c` does,
  so the surface meets the glass with no gap (DRW-3). The renderer splats both layers (water into
  one channel, solids into another), then draws the surface, then the plain layers on top.
- In the **Dots** look, the water layer holds each particle exactly once with the native dot radius,
  `0.62 DX`, and there is no solids layer.
- Only live particles are packed (IF-3); the engine's fixed slot ranges never reach the page.

## Known limits

- 2D only, and no surface tension: thin sheets break into separate particles.
- Single particles can reach about 10% compression for a moment in hard impacts (measured at High).
- On a device that is too slow the water runs in slow motion instead of skipping (TIME-3).
- Pouring with a large brush and drawing walls test every particle for every spot they fill, so a
  1 m brush can cost several milliseconds per frame at High.
- Results are not bit-identical between native and WebAssembly builds, or between CPUs with and
  without AVX2 (fused multiply-add, reciprocal precision). Water makes no exact-repeat promise.

## How results are produced

`test.c` runs the checks below at the level it was built for and writes
`results/water-<level>-<native|wasm>.json` through `shared/results.h`; the page shows the headline
for the level on screen (WAT-10). Nothing is typed by hand. It drives the demo interface: scenes load
with `demo_init`, time passes with `demo_advance`, and the dam front is read from `demo_frame`. The
Martin & Moyce column and the still pool are engine scenes the page does not offer, so they load
through `water_load_engine_scene`; density is read from `water_fluid()`.

1. **Dam front (headline).** A water column 1.2 m wide and twice as tall collapses; the front position
   is compared with Table 2 of Martin & Moyce (1952) at 15 times. As in the paper, which could not time
   the release, **time is aligned at one point** (T = 1.19 at Z = 1.44). The mean error is the headline;
   the worst error and the mean without alignment are recorded for information.
2. **Still tank** (40 s): bottom pressure against `rho g h`, largest compression, fastest particle over
   the last second, surface height.
3. **Dam break** (60 s, the scene the page opens with): peak and mean compression, energy, settled
   volume, particles kept, no invalid numbers, no neighbour-list overflow.
4. **Sleep:** the falling drop comes to rest within 120 s, frames are then marked unchanged, and a
   touch wakes it.
5. **Live charts:** the Martin & Moyce test scene, run at 60 Hz as the page runs it, shows check 1's
   mean error (within 0.01 percentage points, the float the metric travels in); every chart of it and of
   the dam break is filled and finite; the energy chart starts again at 100% after a touch; the inside
   view draws its lines and particles.

### Accuracy at each level

Coarser water scores differently (SPEC 8.7). The tolerances are the engine's
(`engines/fluid/tests/test_fluid.c`) at every level unless the table says otherwise, and none was
chosen to make a level pass. **All 20 checks pass at every level, natively and in WebAssembly**
(first run 30 December 2026; threaded High gives High's values exactly); the measured values are below and, in full, in
`results/water-<level>-<native|wasm>.json`.

| Check | Low | Medium | High | Why |
|---|---|---|---|---|
| Dam front, mean error, time aligned | 10% | 10% | 10% | The engine's. Measuring the front to half a particle costs at most 0.04 / 1.2 = 3.3% of the column width at Low, 2.3% of the first reference point, well inside 10% |
| Still: bottom pressure vs `rho g h` | 5% | 5% | 5% | The engine's. Hydrostatic pressure does not depend on the spacing |
| Still: largest compression | 1% | 1% | 1% | The engine's. Hydrostatic compression is `g H / c0^2` = 0.24% at any spacing |
| Still: fastest particle | 0.099 m/s | 0.081 m/s | 0.07 m/s | The engine's 0.07 at High, scaled by `sqrt(DX / 0.04)`: settled SPH water keeps moving only by discretisation noise, whose natural speed is that of a gravity wave one particle long, `sqrt(g DX)` |
| Still: surface within 2 spacings of 1.2 m | 0.16 m | 0.107 m | 0.08 m | The engine's, counted in particles; also covers rounding the pool to whole particles (1.227 m at Medium) |
| Dam break: peak compression | 15% | 15% | 15% | New here (the engine only prints it). 1.5 times the 10% documented at High; at 15% the Tait pressure is 23 times its value at 1%, and the flow is no longer nearly incompressible |
| Dam break: mean compression | 1% | 1% | 1% | New here: the engine's design goal of about 1% compression |
| Dam break: energy, volume, particles, numbers, lists | as engine | as engine | as engine | Soundness checks with no spacing in them |
| Sleep within 120 s | 120 s | 120 s | 120 s | The engine's limit. The sleep threshold itself scales with `sqrt(DX)` for the reason above (0.042, 0.035, 0.03 m/s) |

**Measured** (30 December 2026, from `results/`; native first, WebAssembly in brackets where it differs.
Splashes are chaotic and the two builds round differently, so values after the first impact drift apart):

| Check | Low | Medium | High |
|---|---|---|---|
| Dam front, mean error, time aligned (headline) | 2.7% | 3.0% | 2.6% |
| Dam front, worst error / mean without alignment | 5.0% / 6.4% | 5.0% / 8.4% | 4.4% / 9.6% |
| Still: bottom pressure vs `rho g h` | +1.4% | +1.3% (+1.2%) | +1.5% (+1.4%) |
| Still: largest compression | 0.24% | 0.24% | 0.25% |
| Still: fastest particle | 0.003 m/s | 0.004 (0.005) m/s | 0.020 (0.013) m/s |
| Still: surface | 1.201 m | 1.230 (1.231) m | 1.201 m |
| Dam break: peak compression | 9.6% | 11.0% (7.6%) | 10.0% (12.2%) |
| Dam break: mean compression, highest | 0.23% | 0.24% | 0.24% |
| Dam break: settled volume | +3.9% | +2.4% (+2.3%) | +1.5% (+1.6%) |
| Sleep: the drop comes to rest after | 35 s | 45 (46) s | 44 (50) s |
