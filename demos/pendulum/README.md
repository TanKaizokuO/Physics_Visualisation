# Pendulums

A double pendulum drawing a glowing trail, then hundreds of double pendulums started a tiny angle
apart that swing as one for a few seconds and then scatter (SPEC 10.1). This is the first
end-to-end demo (SKL-3), so its adapter (`demo.c`) is written as the pattern for the others.

| File | What |
|---|---|
| `pendulum.h`, `pendulum.c` | Physics only: equations of motion, RK4 step, energy, bob velocities and accelerations, exact period |
| `demo.c` | Adapter to `shared/demo.h`: scenes, dragging, parameters, layers, charts, equations, overlays, autoplay |
| `test.c` | Physics checks, recorded with `shared/results.h` |
| `demo.mk` | Build settings (engine `none`, 16 MB of WebAssembly memory) |

## Scenes and controls

| Scene | Start | Step |
|---|---|---|
| Single pendulum | 90 degrees, at rest | 1/960 s |
| Double pendulum | 120 degrees on both arms, at rest | 1/960 s |
| Many double pendulums | 120 degrees, upper angles spread evenly over the starting difference | 1/480 s |

- **Drag** (any button, or a finger) to set the start. A press anywhere grabs the nearest bob (of
  any copy), so a finger never has to land on a small bob. The physics waits while a bob is held;
  letting go releases the pendulum from rest at exactly the angles shown. Dragging the upper bob
  turns the upper rod and keeps the lower rod's absolute angle; dragging the lower bob turns only
  the lower rod. In the many-copies scene the grabbed copy gathers all copies back to one start.
- **Parameters**: upper and lower length (0.3 to 1.5 m), upper and lower mass (0.1 to 5 kg),
  gravity (1 to 25 m/s²), damping (0 to 2 per second, starts at 0) apply at once. Starting
  difference (total spread of the copies' upper angle, 0.0001 to 1 degree, default 0.001) and
  copies (2 to 2,000, default 500) apply at the next reset.
- **Actions**: clear trail; stop (all angular speeds to zero where the pendulums are).
- **Metrics**: energy change since the last release, in % of the fixed scale below; copies;
  physics time per frame; total energy (J); the period, measured and exact (single pendulum only,
  0 elsewhere); the spread of the copies (many-copies scene only, 0 elsewhere).
- **Inside view** (overlay toggles): velocity arrows (v × 0.12 s) and net force arrows on copy 0's
  bobs. The net force m**a** is drawn in units of the bob's own weight, 0.35 m per m g, so it is
  the acceleration over g: nothing for a bob hanging at rest, one weight straight down for a bob
  released sideways. Hidden while a bob is held.

## Proof charts and equations

Chart samples are taken inside the fixed step, every so many steps, so they depend only on the
simulated time, never on the wall clock (shared/demo.h). Charts restart at every release, stop,
and change of length, mass or gravity (the energy reference moves then).

| Scene | Chart | Measured | Reference |
|---|---|---|---|
| All | Energy drift | (E − E₀) / scale × 100, the energy metric, against time since release; 30 samples per second, the whole run kept (thinned when full) | Exact: constant (0). Left out while damping is on |
| Single pendulum | Phase portrait | (θ wrapped to ±π, ω), 60 samples per second, the last 8.5 s; restarts if the pendulum goes over the top | The exact energy contour at the release energy, ω = ±√(2(E₀ + m g L cos θ)/(m L²)): a closed loop between the turning angles, or one branch if the pendulum goes round. With no damping the measured loop lies on it. Left out while damping is on |
| Double pendulum | Angles | Upper arm θ₁ (series 0) and lower arm θ₂ (series 1), wrapped to ±π, the last 10 s | None: both series are measured |
| Many double pendulums | Copies drift apart | log₁₀ of the RMS distance in (θ₁, θ₂) of every copy from the middle copy, differences wrapped; 30 samples per second, the whole run | None. The straight rising part is the exponential divergence of chaos; it levels off near 1 rad |

Equations shown with live metrics:

| Equation | Metrics |
|---|---|
| E = Σ ½ m v² + Σ m g y (constant when b = 0) | Energy, energy change |
| T = 4 √(L/g) · K(sin(θ₀/2)) (one arm, any swing) | Period measured (from downward zero crossings inside the step, with the cubic Hermite interpolant of the period check), period exact (K by the AGM, θ₀ from the current energy: cos θ₀ = −E / (m g L)) |
| δ(t) ≈ δ₀ · e^(λt) (copies drift apart) | Spread of the copies |

**Autoplay** (first scene, 8 s loop): the pointer presses below the pivot, grabs the bob, swings it
up to about −105°, lets go, and the pendulum swings for 6 s while the phase portrait closes on its
exact contour.

## Equations

Point bobs on rigid, massless rods from a fixed pivot. Angles θ₁, θ₂ are measured from straight
down, counter-clockwise, so with y up a bob hangs at (L sin θ, −L cos θ) from its pivot point.

**Single pendulum:** θ̈ = −(g/L) sin θ − b θ̇.

**Double pendulum**, from L = T − V with Δ = θ₁ − θ₂:

```
T = ½ (m₁+m₂) L₁² ω₁² + ½ m₂ L₂² ω₂² + m₂ L₁ L₂ ω₁ ω₂ cos Δ
V = −(m₁+m₂) g L₁ cos θ₁ − m₂ g L₂ cos θ₂

| (m₁+m₂) L₁²      m₂ L₁ L₂ cos Δ | |α₁|   | −m₂ L₁ L₂ ω₂² sin Δ − (m₁+m₂) g L₁ sin θ₁ |
| m₂ L₁ L₂ cos Δ    m₂ L₂²        | |α₂| = |  m₂ L₁ L₂ ω₁² sin Δ − m₂ g L₂ sin θ₂       |
```

The determinant is m₂ L₁² L₂² (m₁ + m₂ sin² Δ), positive for any positive masses, so the solve
never divides by zero. The code forms it in that factored way, not as M₁₁M₂₂ − M₁₂², which would
cancel badly when m₁ is much lighter than m₂.

**Damping** is the generalised force Q = −b M ω, so each angular acceleration simply loses b ω.
It removes power b ωᵀ M ω ≥ 0 because M is positive definite: damping can never feed the motion.

**Energy scale.** Drift is divided by (m₁+m₂) g L₁ + m₂ g L₂ (m₁ g L₁ for one arm), never by
the total energy, which is close to zero for a double pendulum released from about 100 degrees.

## Method

- Angles and angular speeds are doubles, stepped with classical fourth-order Runge–Kutta at a fixed
  1/960 s (1/480 s with many copies), through `demo_kit_advance` (TIME-1..3). Steps are far shorter
  than 1/60 s, so no blending between states is needed (TIME-4).
- sin Δ and cos Δ are formed from sin and cos of each angle: four maths-library calls per
  evaluation instead of six, which matters at 2,000 copies × 4 stages × 8 steps per frame.
- Changing a length, mass or gravity keeps the angles and angular speeds and moves the energy
  reference with it, so the energy metric only ever shows what the integrator and damping did.
- **Layers** (world units are metres; the view is a square around the pivot that fits the full
  reach and never shrinks below the default pendulum):
  1. Trail of the last bob, `DEMO_LINES`, `DEMO_FLAG_ADDITIVE`, heat palette: a 720-sample ring
     buffer (3 s at 240 samples per second) ending at the bob's current position; brightness
     falls with the square of age, so old segments fade to black and vanish. Not drawn with many
     copies.
  2. Rods, `DEMO_LINES`. One pendulum in grey; many copies semi-transparent (ghost style) and
     coloured along the spread with the spectrum palette.
  3. Bobs, `DEMO_POINTS`, radius growing with the cube root of the mass. A held bob is drawn
     selected.
  4. The pivot, `DEMO_POINTS`, static style.
- All state is static; nothing is allocated (MEM-2). Pointer input is applied once per
  `demo_advance` (IF-2), and `demo_frame` reports `changed = 0` and skips repacking when nothing
  moved.

## Tests

`test.c` drives `pendulum.c` directly (the same code the demo steps) with double-precision
parameters, so the references are exact numbers rather than float slider values. The last two
checks run the demo through the interface instead, to test what the page shows.

| Check | Reference | Tolerance | How it is measured |
|---|---|---|---|
| **Energy drift (headline)** | Constant | under 0.01% of the fixed scale | Double pendulum, 1 kg and 1 m each, from 120° on both arms, no damping, 57,600 steps of 1/960 s (60 s). The largest \|E − E₀\| over every step, divided by (m₁+m₂) g L₁ + m₂ g L₂ = 29.43 J. |
| Exact period ratio | 1.18034 | 5 × 10⁻⁶ | 2K(sin 45°)/π, with K computed from the arithmetic–geometric mean: K(k) = π / (2 AGM(1, √(1−k²))). |
| Period from 90° | T = 4 √(L/g) K(sin 45°) | 0.01% | Single pendulum, about 25 periods. Downward zero crossings of θ are found with the cubic Hermite interpolant through θ and ω at both ends of the step (accurate to O(h⁴), where a straight line would add O(h²)); period = (last − first) / (count − 1). |
| Normal modes | ω² = (g/L)(2 ∓ √2) | 0.1% (on ω²) | Equal double pendulum started from rest in each mode's exact shape, (1, +√2) and (1, −√2), at 0.001 rad, where the nonlinear shift (about amp²/16) is negligible. About 30 periods each, by zero crossings as above. |
| Halving the step | Error falls about 16 times | between 12 and 20 | The 120° double pendulum for 2 s at 1/240 s and 1/480 s, each against a reference at 1/7,680 s. Error = largest distance in (θ₁, θ₂) over all samples at multiples of 1/240 s. Steps this long keep the error thousands of times above rounding while ωh ≈ 0.03 stays deep in RK4's asymptotic range; at 1/960 s the error (about 10⁻¹⁰ rad) would start to feel rounding. |
| Live charts | Every series filled, every point finite | 0 bad points | Through the interface, as the page runs it: each scene for 6 s of 1/30 s frames with the default parameters. |
| Live period | The live exact-period metric | 0.01% | Single pendulum from 90°: the demo's measured period metric against its exact-period metric, the pair the page shows beside T = 4 √(L/g) K(…). |

Results are written by `make test` and `make test-web` to `results/pendulum-native.json` and
`results/pendulum-wasm.json`; the page reads the headline from there. No measured number is typed
into this file.

There is deliberately no check that native and WebAssembly runs agree over time: the motion is
chaotic, and sin and cos may round differently on each platform.

## Known limits

- Rigid, massless rods, point bobs and a fixed pivot. No air drag or joint friction; the damping
  slider is the linear model above, which acts on absolute angular speeds, not on the joints.
- RK4 is not symplectic, so energy drifts slowly and steadily rather than oscillating. At 1/960 s
  that drift is far below the 0.01% target over minutes; over hours it keeps growing.
- Chaos: two runs that differ in the last bit (another platform, another compiler) part ways
  after some seconds. Both are accurate; neither is "the" answer.
- Angles are not wrapped, so a pendulum that loops keeps counting turns. Doubles leave about
  10⁻¹² rad of resolution even after hours of looping.
- Speed (NEW-3): `make bench` and `make bench-web` on 30 December 2026, run under heavy load (so
  upper bounds), put the many-copies scene at the default 500 copies at a median 0.67 ms per frame
  natively and 0.60 ms in WebAssembly (Node). 2,000 copies, about 260,000 sin/cos calls per frame,
  were not measured; if that misses the budget, lower the default or the maximum copies.
