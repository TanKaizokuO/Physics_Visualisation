# Circles

The circle engine `pe` (`engines/circles`) behind the demo interface in `shared/demo.h`. Thousands of
circles pile up, roll, bounce, hang from ropes and ride belts, in the browser and in the native viewer.

## Method

`pe` is a C11 impulse solver. Each 1/60 s step has four substeps of sequential impulses, warm-started from
a contact cache. Contacts are coloured into groups that share no moving circle, so eight are solved at
once with SIMD (AVX2 natively, the same code as WebAssembly SIMD in the browser). Overlap is removed by
moving positions, never by adding speed, so deep piles rest without jitter. Restitution is applied once
at the end of a step, against the approach speed at its start. Groups at rest fall asleep and cost
nothing. Links (rods, ropes, springs, breakable), attractors, wind and water zones, motors and belts run
inside the same solver. The engine's own `CLAUDE.md` and `README.md` have the details.

The adapter (`demo.c`) reuses the native demo's own code from `engines/circles/demo`, so both run the
same scenes and tools:

| File | What it gives the web demo |
|---|---|
| `scenes.c` | The scenes, for any world size and circle count (`SceneConfig`), with a seeded PCG32 (`pcg32.h`) |
| `controls.c` | Hand, wall, rope and erase tools, gravity and material changes, and the touch pick |
| `track.c` | Last step's positions for blending (TIME-4), and each circle's pressure |

`demo.c` adds the parts a page needs: the two worlds, the parameter table, actions, and packing the world
into layers once per frame.

**Time.** Steps are 1/60 s (`PE_DT`), through `demo_kit_advance` (at most 1/30 s per call, stopping at the
budget). Each frame blends positions and angles between the state before the last step and the state
after it, by `demo_kit_alpha`, so circles move smoothly on a 120 Hz screen. Belt markers are drawn at the
blended time too.

**Repeatability.** The engine repeats bit for bit. The scenes use only a seeded integer generator, and no
call draws more than one random number among its arguments, because C leaves the order of arguments
unspecified and two compilers could otherwise build different circles from one seed. Tools act once per
`demo_advance` (IF-2), never per pointer event, so the same events give the same world.

**Idle frames.** A frame is marked unchanged once every circle sleeps, no pointer is down, no belt turns
and nothing was set, after four more frames so the last blended picture is the settled one.

## Controls

| Control | Does |
|---|---|
| Hand (default) | Drag a circle; let go to throw it. A capped spring pulls it to the pointer |
| Wall | Drag to draw a wall. Ends snap to the box and to other walls' ends within 0.5 m |
| Rope | Drag to lay a rope of 0.15 m circles, pinned where it starts. With the secondary button it hangs loose |
| Erase | Drag over circles and walls to remove them (0.5 m brush) |
| Secondary button | With any tool but Rope: sprays a few circles every frame while held |
| Explode | A blast at the last place the pointer was on the world; before any pointer, low in the middle. 6 m and 22 m/s in the large world, 2.5 m and 12 m/s in the small one |
| Drop circles | Two rows of circles along the top, wherever there is room |
| Gravity, Gravity direction | 0 to 30 m/s², and -180 to 180° from straight down (positive tips it towards +x). Each scene sets both when it loads: Attraction has no gravity |
| Bounce, Friction | The default material's restitution (0 to 1) and friction (0 to 2). Every other material moves by the same amount, as with the native demo's keys. These carry over between scenes |
| Colour | Material, speed (0 to 10 m/s), or pressure (contact force on each circle, square-root scale against a slowly following maximum) |
| World | Large 60 × 40 m, or Small 15 × 10 m for phones (`"touch": 1`). Applied by the next `demo_init` |
| Show contacts (Inside view) | Draws every contact of the last step, coloured by its solver group (below) |

Only the first pointer (id 0) drives the tools: the engine has one drag (TCH-4).

**Touch pick (CIR-4).** If no circle is under the pointer, the hand takes the circle whose edge is nearest
within a reach. The adapter knows metres, not pixels, so the reach is a fraction of the world's width:

| World | Reach | Why |
|---|---|---|
| Small, 15 m | 15 × 22 / 390 = 0.85 m | 22 CSS px when the world fills a 390 px wide phone |
| Large, 60 m | 60 × 8 / 1200 = 0.40 m | 8 px of a 1,200 px wide canvas, for a mouse |

A page that knows its canvas width could pass a better number; the interface has no way to do that yet.

## Scenes and sizes

The scenes are the native demo's, drawn for 60 × 40 m. In the small world positions scale by a quarter,
but circles keep their size (radius 0.1 to 0.2 m), so there are fewer and they look bigger. Openings that
circles must pass through (the funnel's neck, gaps between pegs, ring spacing) shrink to half at most, or
they would jam.

| Scene | Large world (laptop) | Small world (phone) |
|---|---|---|
| Funnel and pegs (default) | 3,000 circles, 168 pegs (the native demo) | 120 circles, 84 pegs, a 1.6 m neck |
| Ropes and bridge | 6 ropes of 24, a 60-plank bridge that breaks at 900 N, 4 spring blobs: 300 circles | 3 ropes of 6, 15 planks, 2 blobs of 12: 57 circles |
| Attraction | 2,500 circles orbiting a point, and a moon | 156 circles; lengths ×¼, pull ×1/64, so orbits keep their periods |
| Belts and motors | 1,200 circles, 4 belts, an air lift, 8 motor carts | 66 circles, belts at half speed, 4 carts |
| Big pile (laptop only) | 10,000 circles | 700 circles, about as many as fit |
| Momentum test | `test.c`'s momentum check: 2 × 400 circles of four materials (seed 11) meet at 7 m/s, gravity and sleeping off | 2 × 100 circles in the same pattern |

**These counts are estimates, not measurements** (CIR-6: physics at most 8 ms per frame). They start from
the one figure measured so far: about 1.86 ms per step for 10,000 awake circles, natively on one core of
the development laptop (engine handoff, 30 December 2026). The cost grows about linearly with awake
circles, so 3,000 circles cost about 0.6 ms natively. WebAssembly is assumed to be 1.5 to 2.5 times
slower than native on a laptop, and a phone 4 to 6 times slower than the laptop natively. On those
assumptions the Big pile takes about 3 to 5 ms per frame on a laptop and every small-world scene stays
under 1 ms on a phone. The Physics metric shows the real figure.

**Measured since on the laptop** (`make bench` and `make bench-web`, 30 December 2026, large world,
default settings; run under heavy load, so upper bounds): the median frame took 1.39 ms natively and
1.60 ms in WebAssembly (Node) for Funnel and pegs, and 5.37 and 5.66 ms for Big pile. Every scene stayed
under CIR-6's 8 ms in both builds. Phones and the small world have not been measured.

Big pile is marked `"laptop_only": true` in `demo_info`; the page may hide it on phones.

In the large world the Funnel and Belts start some circles above the ceiling, as the native demo always
has: the block is taller than the room above the funnel. The ceiling contact moves them in over the first
seconds, without adding speed. The small-world counts were chosen so this does not happen there.

## Layers

Every frame has the same eight layers, some possibly empty, so a renderer can keep one buffer for each.
Line widths are in metres.

| # | Kind | Palette | Contents |
|---|---|---|---|
| 0 | Lines | Mono | Walls (0.1 m; belts brighter), wind and water zones as dashed outlines |
| 1 | Lines | Heat | Ropes and rods; springs dashed |
| 2 | Lines | Stress | Breakable links (the bridge), coloured by their last load over the breaking load |
| 3 | Points, ring | Material, Speed or Stress | The live circles only (IF-3). The ring's spoke shows spin. Sleeping circles are drawn as static, the dragged one as selected |
| 4 | Points | Heat | Belt markers moving with the belt; attractors and motors as ghosts |
| 5 | Lines | Mono, ghost | Tool previews: the wall being drawn, the rope's line, the hand's spring |
| 6 | Points | Mono, ghost | Tool previews: the rope's circles, the wall's snapped end, the eraser |
| 7 | Lines | Material | Inside view (Show contacts), empty when off: one line per contact along its normal, centre to centre (or centre to the touching point on a wall), coloured by solver group; leftovers dashed |

## Live proof on the page

The frame carries charts (shared/demo.h, version 2) that show the physics working while it runs. Every
point is sampled once per engine step, never from the wall clock.

| Chart (`info`) | Scenes | Series | Why it proves something |
|---|---|---|---|
| 0 Energy, kJ against time | Funnel and pegs, Big pile | Kinetic (with spin) + potential, `pe_energy()` | Only friction and bounces act there, and both take energy away, so the line only falls. A jump up is the visitor's hand, Explode or Drop circles adding energy. Not drawn in Ropes (spring energy is not counted), Attraction (the attractor's pull is not counted: angular momentum about it falls 15% in 60 s, so no chart claims it) or Belts (motors feed energy in) |
| 1 Momentum, % of start | Momentum test | \|Σ m·v\| over its starting value; reference: 100% | Contacts push in equal and opposite pairs, so with gravity off the total cannot change. Recorded until the first circle touches the box, an outside push. The axis is fixed at 0 to 120%, since a fitted axis would stretch float rounding into a wiggle |
| 2 Kinetic energy, J | Momentum test | Σ ½mv² + ½Iω² | Falls at every collision while momentum stays flat: collisions keep momentum and lose energy |

`test.c` runs the Momentum test scene through the interface and requires the same 0.1% after 150 steps as
the momentum check (it gives the identical number, being the identical setup), and checks that every chart
is filled and finite.

**Equations** (with the metric shown live): v ← v + g·h, x ← x + v·h with h = 1/240 s (Steps);
p = Σ mᵢvᵢ stays put while nothing outside pushes (Momentum change); E = Σ ½mv² + ½Iω² + mgy (Energy).

**Metrics** (index, name, unit): 0 Circles, 1 Awake, 2 Contacts, 3 Physics (ms), 4 Steps (engine steps
since `demo_init`), 5 to 8 Hash bits 0-15, 16-31, 32-47, 48-63 (unit `hash`), 9 Energy (kJ), 10 Momentum
change (%, the Momentum test only, else 0), 11 Impacts.

**Impacts** drives the page's optional click sound (`web/js/sound.js`): a running count, since
`demo_init`, of contacts that took load in a step while their circles closed at 2 m/s or faster. It is
read after each step from the engine's own list of that step's impacts (`PeWorld.hit`, filled from
1 m/s, at most 4,096 a step), so the step and the state hash are exactly as without it. The count
depends only on the state, so the same seed and scene give the same count. A float holds it exactly up
to 2^24; then it starts again from 0, which the page reads as a new count. The big scenes reach about
2,000 impacts a second in the large world, Ropes and bridge about 20.

**The bit-for-bit badge.** Metrics 5 to 8 are `pe_hash()` in four 16-bit pieces, least significant first,
each exact in a float. They follow the live state until Steps reaches 3,600, then hold the value taken
right after step 3,600 (inside `demo_advance`, so a call that covers several steps cannot miss it). In the
first scene with default parameters (large world, seed 1, untouched), that is exactly the state hash
`test.c` records in `results/circles-<build>.json`: high 32 bits = piece 3 × 65536 + piece 2, low 32 bits
= piece 1 × 65536 + piece 0. `test.c` checks this through `demo_advance` with 1.5 steps per call. Any
touch, setting change or the small world gives another hash, so the page shows the badge only when they
match.

**Inside view: solver groups.** The solver colours contacts so that no two in a group share a moving
circle; then eight contacts of a group are solved at once with SIMD, and groups run one after another.
Show contacts draws each contact in its group's colour (MATERIAL palette, groups 0 to 15); contacts that
fit no group, solved one at a time, are dashed. On a step where circles fall asleep the engine compacts
its contact list after colouring, so for that frame a few lines may show another group's colour.

**Autoplay** (Funnel and pegs, Hand): grabs a circle from the falling block and throws it, then one from
the floor, in a 6 s loop.

## Results

`make test` and `make test-web` run `test.c`, which writes `results/circles-native.json` and
`results/circles-wasm.json`. The numbers below are references and limits, never results: the measured
values live only in those files.

| Check | Reference | Limit | Why this limit |
|---|---|---|---|
| **Worst overlap in a settled pile of 10,000 circles** (headline) | 0 | 5 mm | See below |
| Momentum through collisions of 800 circles, gravity off | No change | 0.1% of the starting momentum | SPEC's tolerance for momentum (10.5). Contacts push in equal and opposite pairs, and overlap moves positions, not speeds |
| Free fall for 1 s: height, and speed | Semi-implicit Euler, the engine's integrator: v = k g h, y = y0 + g h² k (k + 1) / 2 after k substeps of h | 1 mm, 1 mm/s | Above the worst rounding over 240 float substeps (0.6 mm, 0.12 mm/s), and 20 times smaller than the 20 mm gap to the exact parabola, so a change of integrator would fail |
| Head-on bounce of equal circles | Speed apart / approach speed = restitution, 0.5 | 0.1% | Float rounding is far below; the engine's bounce pass sets exactly this |
| Same seed and scene repeat bit for bit | 0 differing runs | 0 | All six scenes for 600 steps, plus one run that uses every tool, setting and action, each twice |
| A different seed builds a different scene | Different hashes | | Proves the seed reaches the scenes |
| Frame holds exactly the live circles after erasing | Layer count = live circles | 0 | IF-3, after erasing has left holes in the engine's slots |
| State hash after 3,600 steps (high 32 bits), (low 32 bits) | The same run again | 0 | SPEC 12.3, below |
| Hash metrics through the interface equal the recorded state hash | The hash above | 0 | What the page's badge compares (Live proof, above) |
| Momentum test scene, through the interface: momentum change after 150 steps | No change | 0.1% | The momentum check's setup and limit, run as the page runs it |
| Live charts and the inside view are filled and finite | 0 problems | 0 | Every chart point finite, the expected charts present, contact lines only when the toggle is on |
| Replays of recorded input (`tests/replays/*.replay`) | The hash recorded in each log | 0 | Below |

**Replays.** Three input logs, played back through the interface one engine step per `demo_advance`:
the hand throwing two circles in the first scene (`circles-drag`); the small world, a switch to Belts and
motors, then spraying, Drop circles and Explode (`circles-scene-spawn`, seed 7); and gravity, bounce and
friction changes (`circles-gravity`). After the last step `pe_hash()` must equal
the hash written in the log. The native and the WebAssembly tests compare with the same recorded hash,
so both passing means they agree bit for bit on input as well. `make replays-update` replays every log
natively and rewrites its hash line; the format is described in `test.c` ("replays of recorded input").

**The headline.** The worst overlap is measured from positions alone (every pair of circles and every
circle against the box), so it also counts pairs the solver might have missed. The pile is the engine's
own benchmark pile (`settled` in `engines/circles/bench/bench.c`): 10,000 circles in columns across the
60 m box, 71 rows deep, sleeping off, 1,500 steps. The engine handoff measured 2.6 mm on that pile. The
limit of 5 mm is 5% of the smallest circle's radius and under 0.15 px at either world's screen scale, so
no overlap can be seen, and it leaves about twice the measured value for other random sizes. It is the
headline because it is the one number that shows how well the solver works: momentum and free fall hold
by construction.

**Native against web (SPEC 12.3).** The default scene as the page starts it (Funnel and pegs, large world,
seed 1) is set up without sine or cosine. After 3,600 steps its `pe_hash()` is recorded as two 32-bit
halves, since a double holds 32 bits exactly. `make parity` compares the native and WebAssembly files.
Claim "bit for bit the same as native" on the page only if that comparison passes.

## Known limits

- The scene sizes were chosen from estimates; only the laptop figures are measured (above), under load.
- Very deep piles settle slowly; a 2 m circle landing hard on small ones overlaps them for a moment; many
  circles striking one light circle in the same step can gain energy (from the engine handoff).
- Pressure is computed from the last step's contacts. A sleeping circle keeps its last value, and the
  bridge's load colours keep theirs while it sleeps.
- Gravity and its direction reset with every scene, because scenes set them on purpose.
- Explode has no position of its own: it uses the last pointer position on the world.
- The small funnel holds 120 circles: that is what fits below the ceiling at a quarter scale.
