# Gravity

Thousands of stars pulling on each other in a plane: two spiral galaxies that collide, throw out
tidal tails and merge; a Plummer star cluster in equilibrium; a small solar system; and the
figure-eight orbit of three equal masses. Forces come from a Barnes-Hut quadtree, time steps from
the kick-drift-kick leapfrog. No engine: the physics is in this folder.

| File | What |
|---|---|
| `nbody.h`, `nbody.c` | Physics only: quadtree, forces (tree and direct), leapfrog, energy and momentum |
| `scenes.h`, `scenes.c` | Starting conditions of every scene, shared with the tests |
| `demo.c` | Adapter to `shared/demo.h`: scenes, tools, parameters, layers, charts |
| `test.c` | Physics checks, recorded with `shared/results.h` |
| `demo.mk` | Build settings (engine `none`, 32 MB of WebAssembly memory) |

The poster, `web/posters/gravity.svg`, is drawn from a real run: the galaxy collision at 10 time
units, 1,300 of its stars coloured by speed in the page's speed palette, and the quadtree of those
stars (leaves of up to 24) behind them.

## Units

N-body units: G = 1. Lengths and masses are those of the scene (a galaxy has mass 1 or 0.7, the
Plummer sphere and the Sun have mass 1, the figure-eight bodies have mass 1 each). One fixed step
of the demo is 1/60 s of real time; in that step the model advances by the scene's time scale times
the Speed parameter, split into the scene's substeps.

## Scenes and controls

| Scene | Bodies | Softening ε (heavy ε) | Time scale, substeps | Leapfrog step |
|---|---|---|---|---|
| Galaxy collision | Stars (default 6,144) plus two heavy cores | 0.05 (0.25) | 0.8 per s, 1 | 1/75 |
| Plummer sphere | Stars (default 6,144) | 0.05 (0.15 for dropped masses) | 1 per s, 1 | 1/60 |
| Solar system | Sun, six planets, a comet | 0.001 (0.001) | 1.5 per s, 8 | 1/320 |
| Figure eight | Three equal masses | 0 (0.02 for dropped masses) | 1 per s, 16 | 1/960 |

- **Galaxy collision.** Each galaxy is a heavy core with half its mass and a disc of equal-mass
  stars with an exponential surface density, on circular orbits computed from the disc's own
  forces plus a 10% random speed. The galaxies start on a bound orbit (pericentre 1.3,
  eccentricity 0.6) on the way in, both turning the same way as the orbit, which gives the longest
  tails. First passage after about 6 time units; the cores merge after about 30.
- **Plummer sphere.** The plane through a Plummer model: surface density ∝ (1 + R²/a²)⁻², a = 0.8,
  cut at 95% of the mass. Velocities are isotropic Gaussians with the dispersion from the planar
  Jeans equation d(Σσ²)/dR = −Σ g, with g the measured pull of the stars in 40 radial bins, then
  scaled so that 2K = −W exactly. The cluster stays put; the virial-ratio chart shows it.
- **Solar system.** A Sun of mass 1 and six planets with roughly the solar system's mass ratios,
  their orbits squeezed inwards to fit the screen (a = 0.5 to 4.0), and a comet with e = 0.85
  whose orbit crosses the outer planets'. Phases are random (seeded).
- **Figure eight.** Simó's initial conditions for the Chenciner–Montgomery orbit:
  x₁ = −x₂ = (0.97000436, −0.24308753), x₃ = 0, v₃ = −2v₁ = −2v₂ = (−0.93240737, −0.86473146),
  period 6.32591398.

**Tools** (the Tool parameter):

- **Attractor** (default): while held, a softened point mass (Tool mass) at the pointer pulls every
  body. It is an outside force, so energy is not tracked while it is held.
- **Fling**: press to grab the stars within 4% of the view's width (in the solar system and the
  figure eight, the nearest body within twice that), drag to carry them, let go to throw them
  with the pointer's speed (capped at three times the speed drawn white).
- **Drop mass**: tap to drop a heavy body (Tool mass) at rest. At most eight; the oldest goes when
  a ninth is dropped.

**Parameters**: Stars (256 to 16,384, applied at the next reset; 3,072 on touch screens), opening
angle θ (0.2 to 1.2), softening ε (0 to 0.2; each scene sets its own), Speed (0.1 to 3), Tool
mass (0.02 to 2), Trails (the paths of heavy bodies and planets, 12 s long), and Show quadtree,
an "Inside view" overlay that draws the tree's cells inside the view.

**Actions**: Reverse time (every velocity turns round; the leapfrog is time-reversible, so the
system retraces its path until rounding and chaos part it from the old one); Stop all motion
(a cold collapse follows); Remove dropped masses.

**Metrics**: bodies; energy error since the last reference, in % of |E₀|; virial ratio 2K/|W|;
force terms per body (cells plus bodies summed, which shows what θ costs); tree cells; model time;
physics time per frame.

Stars that fly more than 100 view widths from the centre are dropped, so the tree stays shallow;
the energy reference restarts when that happens.

## Proof charts and equations

Chart samples are taken once per fixed step, so they depend on simulated time only.

| Scene | Chart | Measured | Reference |
|---|---|---|---|
| All | Energy error | (E − E₀)/\|E₀\| × 100 against model time, E from the tree's potential; the whole run, thinned when full. Paused while a tool adds energy; restarts at every new reference (after a tool lets go, a mass is dropped or removed, ε or θ changes, motion stops) | Exact: constant (0) |
| Plummer sphere | Virial ratio | 2K/\|W\| against model time | 1, equilibrium |
| Solar system | Kepler's third law | For each planet that has gone round once: (a, T), with T the time its angle around the Sun takes to sweep 2π (crossing found by linear interpolation inside the step) and a the mean over that turn of the osculating 1/(2/r − v²/μ); in order of a | T = 2π √(a³/GM), M the Sun's mass |
| Figure eight | Return to start | Distance of body 1 from where it started, the last 24 s | None: the dips to zero every 6.33 time units are the period |
| Galaxy collision | Core separation | Distance between the two cores | None: passages and the merger |

Equations shown with live metrics: the softened force F = G m₁m₂ r / √(r² + ε²)³ (bodies); the
opening rule d > s/θ + δ (force terms per body, tree cells); the leapfrog (energy error); the
energy E = Σ ½mv² − Σ G mᵢmⱼ / √(r² + ε²) (energy error); virial equilibrium 2K + W = 0 (virial
ratio); Kepler's third law T² = 4π² a³ / G(M + m) (model time).

**Autoplay** (first scene, 10 s loop): the attractor is pressed at the upper left, dragged to just
outside the first galaxy's edge over 2.5 s and let go, pulling a plume of stars out of the disc.

## Method

**Forces.** Body j pulls body i with G mᵢ mⱼ r / (r² + ε²)^(3/2), r = xⱼ − xᵢ: Newton's law with
Plummer softening, minus the gradient of the pair potential −G mᵢ mⱼ / √(r² + ε²). Bodies keep to a
plane but the force is the three-dimensional inverse-square law, as in the classic galaxy-collision
models.

**The quadtree** is rebuilt for every force evaluation, top down into a static pool of nodes in
depth-first order (each internal node's first child is the next node; `skip` jumps over a
subtree), so walking it needs no stack. Leaves hold up to 8 bodies; cells deeper than 48 levels,
or cells the pool has no room to split, stay leaves and are summed exactly. A cell of side s whose
centre of mass is d from a point and δ from the cell's centre is used whole when
d > s/θ + δ (the "bmax" rule; it can never accept a cell that holds the point for θ < √2). An
accepted cell acts through its mass and its quadrupole, the softened potential expanded to second
order about its centre of mass:

```
φ = −m D^−½ − 3/2 (d·I·d) D^−5/2 + ½ tr(I) D^−3/2,      D = d² + ε², I = Σ m s sᵀ
a = [m D^−3/2 − 3/2 tr(I) D^−5/2 + 15/2 (d·I·d) D^−7/2] d − 3 D^−5/2 I·d
```

so the force error falls as θ³, not θ². θ = 0 opens every cell: the sum is then exact.

**Groups.** Bodies are taken in groups, the largest cells with at most 32 bodies. The tree is
walked once per group against the group's bounding box (a cell is accepted only if it is far
enough from the nearest point of the box, which is stricter for every member than its own walk),
filling a list of cells and a list of bodies; each member then sums both lists in tight loops,
two interactions at a time (SSE2 natively, simd128 in WebAssembly, plain C elsewhere, with the
same operations in the same order, so all three give the same sums).

**Heavy bodies** (galaxy cores, the Sun, dropped masses, at most 64) stay out of the tree. Every
pair that involves one is summed directly with the scene's heavy softening, so a core acts like
a small Plummer sphere (a bulge) and stars that plunge through it do not need tiny steps. Pairs
stay symmetric, so momentum and energy are conserved as before.

**Time stepping** is kick-drift-kick: v += ½h a, x += h v, new forces, v += ½h a. Second order,
symplectic, time-reversible, one force evaluation per step; energy errors oscillate instead of
growing. Positions and velocities are doubles. The demo's fixed step is 1/60 s, so star positions
are blended between the last two steps (TIME-4).

**Energy** in the demo uses the tree's potential (½ Σ m φ, computed with the forces), so it
carries the tree's small error; the test measures energy with exact direct sums.

**Layers**: the quadtree's cells (overlay), trails, stars (points, additive, speed palette from
deep blue to white at the scene's colour speed), halos of heavy bodies (additive, heat palette),
heavy bodies and planets (material palette), and the tool's cursor. Only stars inside the view are
packed. All state is static (MEM-2): bodies, the node pool and every layer buffer are sized for
16,640 bodies.

**Speed.** The default of 6,144 stars and θ = 0.7 was chosen by measurement so that one frame of
physics stays well inside 8 ms natively on the development laptop, with room for slower machines
and WebAssembly; `make bench-gravity` measures it. Cost grows roughly as N log N and as 1/θ².

## Tests

`test.c` drives `nbody.c` and `scenes.c` directly, the code the demo steps, with the scenes' own
softening, opening angle and step.

| Check | Reference | Tolerance | How it is measured |
|---|---|---|---|
| **Energy, Plummer sphere (headline)** | Constant | under 0.1% of \|E₀\| | Default star count, θ = 0.7, ε = 0.05, step 1/60, for 30 time units = 42 dynamical times (t_dyn = √(a³/GM) for the half-mass radius a = 0.8). Exact energy (direct sums) every 90 steps; the worst \|E − E₀\|/\|E₀\|. Why 0.1%: the leapfrog's own error is a bounded oscillation of about (hω)²/8 ≈ 7 × 10⁻⁵ here, and the tree's non-conservative error is set by its force error, both far below; real defects are far above (a wrong sign or a missing half kick costs 1–10% within a few dynamical times, and mass-only cells without the quadrupole drifted 0.18% over this run at θ = 0.6) |
| Momentum | Constant | 10⁻⁶ of Σ m\|v\| | Galaxy collision with 512 stars at θ = 0 (every pair exact and antisymmetric, including the cores' pairs), 600 steps |
| Angular momentum | Constant | 10⁻⁶ of Σ m\|r × v\| | Same run |
| Kepler's third law | T = 2π √(a³/G(m₁+m₂)) | 0.1% | Masses 0.8 and 0.2, a = 1, e = 0.5, no softening, the solar system's step. Ten turns of the separation's angle, each crossing of 2πk placed by linear interpolation |
| Force error, θ = 0.5 | Direct sums | median under 1% | \|a_tree − a_direct\| / \|a_direct\| for every star of the Plummer sphere at the default count |
| Force error, θ = 0.5 | Direct sums | median under 1% | The same for the galaxy collision's first state (cores included) |
| Tree at θ = 0 | Direct sums | worst under 10⁻¹² | 1,024-star Plummer sphere: the tree must reproduce direct summation to rounding |
| Figure eight | Its start | worst body under 10⁻³ (0.05% of the orbit's width) | One period, the scene's step, the last step shortened to land on T exactly |

Results are written by `make test` and `make test-web` to `results/gravity-native.json` and
`results/gravity-wasm.json`; the page reads the headline from there. No measured number is typed
into this file.

## Known limits

- Motion is in a plane with the three-dimensional force law: a disc galaxy cannot thicken, and the
  "Plummer sphere" is a plane through one, not a sphere seen from outside.
- The heavy cores are softened spheres of radius about 0.25, not black holes, and the two cores of
  a merger can stay a wide binary for a long time.
- A fixed step for every body: stars on very tight orbits (inside the softening of a dropped mass,
  or with ε set to 0) can gain or lose energy, which the energy chart then shows.
- Cells use mass and quadrupole only; forces are not exactly the gradient of one potential, so
  energy wanders slightly. Momentum is exact only at θ = 0.
- Stars more than 100 view widths away are dropped, which changes the total energy (the reference
  restarts).
