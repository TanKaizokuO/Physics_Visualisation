# Tearing cloth

A hanging sheet to pull, cut and tear, with circles to throw at it (SPEC 10.3). Four scenes: a
curtain hung from a rod, a flag on a pole in gusty wind, a net that catches falling circles, and a
chain that falls into a catenary. Live charts beside the canvas compare what the solver does with
what statics says it must do.

| File | What |
|---|---|
| `cloth.h`, `cloth.c` | The solver: XPBD links, breaking, discs, collisions. No allocation |
| `demo.c` | Scenes, tools, parameters and layers behind `shared/demo.h` |
| `test.c` | The physics checks |

## Why a separate solver instead of the circle engine's ropes

The spec says to build the sheet from the circle engine's rope links first, and to write an XPBD
solver only if the threads stretch by more than 5%. That measurement could not be made before
writing the demo (the code was written in one night with nothing run), so the XPBD solver was
written directly. The reasons it is the better bet anyway:

- The engine's links are impulse constraints solved once per pass, four substeps per step. A
  column of 25 nodes puts 24 node weights on its top link, and sequential impulses converge
  slowly down long chains; noticeable stretch was likely.
- The engine allows 4,096 links. The sheet needs 3,847 for threads, diagonals and pins, which
  leaves no room for bending links, the circles' rope, or a second sheet.
- XPBD gives the force in every link directly from its Lagrange multiplier, which is exactly
  what breaking needs, and makes threads that resist only stretching a one-line rule.

The interface and the page are the same either way.

## Method

Nodes have mass `m = 0.015 kg` (0.24 kg/m² over a 0.25 m cell); pinned nodes have inverse mass
0. Positions and velocities are doubles: a resting node moves by `g h² ≈ 11 µm` per substep and a
link's force comes from corrections of that size, while a float stores a position near 10 m only to
about 1 µm, which made the reported forces several per cent wrong (the tension check failed by 7%)
and threads break early. Every 1/60 s step is split into `n = 16` substeps of `h = 1/960 s`
(Macklin et al., "Small Steps in Physics Simulation", SCA 2019).
Each substep:

1. **Predict.** First drag towards the wind, implicitly so it is stable for any drag:
   `v = (v + c h w) / (1 + c h)` with `c = 0.8 /s`. Then `v += h (f/m - g ŷ)`, `p_prev = x`,
   `x += h v`. Drag goes first so it acts only on the velocity a node already has: a node at rest
   gains exactly `g h`, so the forces the links report at rest are exactly the weights they hold,
   whatever the drag (with drag after gravity they read low by `1 / (1 + c h)`).
2. **Project every link once** (one Gauss-Seidel pass). For a link between nodes a and b with
   rest length `L`, compliance `α` (m/N) and inverse masses `w_a`, `w_b`:

   ```
   C  = |x_b - x_a| - L
   Δλ = -C / (w_a + w_b + α / h²)        (λ starts at 0 in every substep)
   x_a -= w_a Δλ n,   x_b += w_b Δλ n,   n = (x_b - x_a) / |x_b - x_a|
   ```

   A thread is skipped when `C ≤ 0`: it pulls but never pushes, as a thread does.
3. **Collide.** Discs against nodes and against each other: non-penetration as a position
   constraint with zero compliance, split by inverse mass. Nodes and discs stay inside the box.
   Pins do not collide with discs (they are where the cloth is sewn to its rod or pole).
4. **Velocities** from the change in position, `v = (x - p_prev) / h`. A disc that hit a wall
   gets back 30% of the normal speed it arrived with, and the floor slows a sliding disc.

**Force and breaking.** The force a link carries in one substep is `λ / h²`
(Macklin, Müller and Chentanez, "XPBD: Position-Based Simulation of Compliant Constrained
Dynamics", Motion in Games 2016). A thread breaks when the
mean of that force over one step passes its breaking force (the Strength parameter). The mean is
taken over 1/60 s so that a single substep's impulse, such as a slack thread snapping taut, does
not decide alone; a real thread's own stretch spreads such a jerk over a few milliseconds. A
steady load, as in the tests, gives the same force in every substep, so the mean is that force.

**Links of a 40 × 25 sheet** (1,000 nodes, 5,677 links, 1,872 triangles):

| Kind | Count | Compliance | Stiffness | Rule |
|---|---|---|---|---|
| Thread (horizontal and vertical neighbours) | 1,935 | 2×10⁻⁵ m/N | 50 kN/m | Pulls only; breaks under load |
| Shear (both diagonals of each cell) | 1,872 | 5×10⁻² m/N | 20 N/m | Removed when its cell's threads go |
| Bend (every second node along a thread) | 1,870 | 10⁻² m/N | 100 N/m | Removed when either thread it spans goes |

Threads are stiff enough to look inextensible: 10 N stretches one by 0.2 mm. Shear and bend links
only stop the weave from folding up in its own plane, and are soft on purpose. Fabric shears
easily, and stiff shear links would turn the flag into a cantilevered plate whose top threads
carry its whole bending moment.

A shear link lives while either pair of threads around its cell (a-b-d or a-c-d) is whole, and a
bend link while both threads it spans are whole, so a tear leaves no rubbery strands behind. Each
cell is filled by two triangles, and a triangle is drawn only while all three of its links are
whole. The diagonal that splits the cell alternates, so the fill has no direction of its own.

**Wind** is a steady push along +x with gusts that travel along the sheet:
`w_x = W (1 + 0.35 sin(1.7t - 0.8x) sin(0.9t + 0.5y))`, `w_y = 0.25 W sin(2.3t - 1.1x + 0.4y)`.
It acts through the drag term above.

**Drawing.** Positions are blended between the last two steps (TIME-4). Threads are coloured by
`force / breaking force` (palette STRESS). The shear and bend links are normally not drawn; the
"Show hidden links" toggle (under Inside view) draws them, see below.

## Scenes and controls

| Scene | Set-up |
|---|---|
| Curtain | 40 × 25 nodes, the whole top row pinned to a rod |
| Flag in wind | 28 × 16 nodes pinned along a pole; the scene sets the wind to 18 m/s |
| Net | A 40 × 5 band between posts 8.5 m apart (its threads are 9.75 m long, so it sags); no bend links, no fill; three circles drop onto it |
| Chain test | The tests' catenary chain: 30 threads of 0.25 m (S = 7.5 m) between pins at (5, 7.5) and (11, 7.5), D = 6 m apart. It starts on the straight line between the pins, every thread slack, and falls into shape, sagging about 2 m. Threads only, no shear or bend links. Its threads never break, whatever the Strength (see below) |

Tools: **Pull** grabs the nearest node within 0.6 m and drags it, no faster than 12 m/s; a pinned
node stays pinned where it is let go. **Cut** breaks every link a swipe crosses. **Throw**: drag
to aim, let go to launch a circle at 3 m/s per metre dragged (at most 20 m/s). Parameters:
strength (2 to 60 N, default 20), wind (0 to 30 m/s), gravity (0 to 20 m/s²), and the Inside view
toggle Show hidden links. Actions: Reset sheet (keeps the parameters), Drop circles.

The falling chain jerks taut with about 27 N (the largest step-mean force in an unbreakable run
with the demo's drag), more than the default 20 N, so it would snap every time it is loaded. Its
threads are therefore unbreakable and the Strength slider does not act on them; the chain is there
for the catenary, and the other three scenes are for tearing.

## Live proof: charts, metrics, equations, inside view

Each frame carries the charts its scene uses (demo_info `"charts"`). Every point comes from the
current state or from a trace recorded once per fixed step on the simulated clock, so the same seed
and scene give the same frames.

| Chart | Scenes | Measured | Reference |
|---|---|---|---|
| **Tension down the middle column**: x thread number from the rod (1 to 24), y tension (N) | Curtain | The force `λ / h²` of each vertical thread of the middle column (column 20 of 0 to 39), refilled every frame; a torn thread shows 0 | The weight hanging below that thread: thread k holds the `25 − k` nodes below it, so `(25 − k) m g` with the live gravity, a straight line from 3.53 N to 0.147 N at 9.81 m/s² |
| **Chain vs catenary**: x (m), y height (m) | Chain test | The 31 nodes of the chain, pins included, at their drawn (blended) positions | The exact catenary `y = 7.5 − a (cosh(D/2a) − cosh((x − 8)/a))`, 61 samples, with `a` from `2a sinh(D/2a) = S` by the same bisection the tests use (`cloth_catenary_a` in `cloth.c`) |
| **Highest thread load**: x time (s), y % of strength | Curtain, Flag, Net | Once per step, the largest `force / breaking force` over the threads, taken before breaking, so a thread that snaps shows by how much it overshot; the last 20 s | A line at 100%, where a thread breaks |

**Why they prove something.** The force a thread reports, `λ / h²`, is the number that colours it
and decides when it breaks. The first chart checks that number against plain statics: a hanging
column at rest must hold up exactly what hangs below it, whatever the solver does inside. The second
checks the shape the solver settles on against a curve solved independently of it. The third shows
the breaking rule at work: a thread goes when its curve crosses 100%, not before.

**How well they agree.** After the curtain settles, the top thread of the middle column reads
3.466 N against 3.532 N (1.9% low) and the threads further down read 1 to 4% low. The rest of the
load goes through the vertical bend links: each spans two threads, is stretched along with them
(mostly by the small residual stretch of one pass per substep, see Known limits) and, at 100 N/m,
carries up to 0.06 N in the top rows. The shear links carry under 0.006 N and the horizontal threads
under 0.002 N, as they rest at their laid-out lengths. The reference is for the intact sheet at
rest, so pulling or tearing the curtain makes the two lines part on purpose. The chain settles within
0.09% of the span of the catenary (test check 8).

**Metrics** added after the first four (whose order is unchanged):

| Metric | Unit | Curtain | Chain test | Flag, Net |
|---|---|---|---|---|
| Top tension | N | Force in the top thread of the middle column | The upward pull of the thread at the left pin (its force times the sine of its angle) | 0 |
| Weight below | N | `24 m g`, the weight that thread holds | `14.5 m g`: by symmetry each pin holds up half of the 29 hanging nodes | 0 |
| Catenary gap | % | 0 | Largest vertical gap between a hanging node and the catenary, over the span D, × 100 | 0 |

In the Chain test, the pin thread is not vertical, so its full tension (about 2.60 N) is more than the
weight it holds; the vertical part is what balances that weight, and it does to five digits.
**Peak load** now includes the overshoot of a thread that breaks in the step, so it can read above
100% for one frame.

**Equations** (demo_info `"equations"`, with the live metrics the page shows beside them):

| Equation | Metrics |
|---|---|
| `T = λ ÷ h²   (h = 1/960 s)` | Top tension |
| `T_top = n_below · m · g   (m = 0.015 kg)` | Top tension, Weight below |
| `y = y₀ − a·(cosh(D/2a) − cosh((x − xₘ)/a))` | Catenary gap |

**Inside view: Show hidden links** (parameter 4, a toggle marked `"overlay": true`) adds a layer of
the links that are normally invisible: the shear links across every cell (solid) and the bend links
along every second node (dashed). Each is coloured by the force it carries with palette DIVERGE:
value `0.5 + 0.5 · sign(F) · √min(|F| / 1 N, 1)`. Dark (0.5) means no force, orange means
tension, blue means compression, and full colour is 1 N or more. The square root lets a few
hundredths of a newton show: on the hanging curtain the vertical bend links of the top eight rows
glow faintly orange (0.04 to 0.06 N, the share of the weight described above) while the rest stay
dark. Drag the hem sideways by 0.2 m and nearly every shear link in the sheet lights up; lift the
hem and the bend links just above the hand turn blue as they push.

**Autoplay** (demo_info `"autoplay"`, played by the page in the Curtain while the visitor is idle,
tool Pull): a 10 s loop of 14 keys. The hand comes up from below, presses on the hem in the middle
(8.125, 2.397) at 0.8 s, pulls it 0.31 m to the right along the arc its column swings on (eased
over 2 s), holds for 0.4 s, lets go at 3.2 s, and moves away while the curtain swings. It is small on
purpose: a 2D sheet cannot fold out of its plane, so a sideways pull shears the whole sheet (see
Known limits), and a pull much past 0.4 m tears a thread at the default 20 N. The loop is long
enough for the swing to die down before the next press; with a 6 s loop the hand grabs a swinging
hem and a thread snaps. Played at 60 Hz for two loops, the highest thread load is 51% of the
strength (test check 6); at 30, 50 and 144 Hz and over six loops it stayed under 53%.

## Tests

`test.c` writes `results/cloth-<build>.json`; the page reads the headline from there, so no number
is typed here. Checks 1 to 3 use the demo's solver and material in a separate `Cloth`, with drag
raised to 3 /s to settle faster (drag damps motion; it changes no static shape or force).

| Check | Set-up | Reference | Tolerance |
|---|---|---|---|
| **Hanging chain against the catenary** (headline) | 30 threads of 0.25 m (S = 7.5 m) between pins D = 6 m apart, released from a straight slack line, 40 s | Catenary `y = y_p - a (cosh(D/2a) - cosh((x - x_m)/a))`, with `a` from `2a sinh(D/2a) = S` solved by bisection | Largest vertical gap at any node ≤ 1% of the span |
| Tension at the top of a hanging chain | 20 nodes hanging from one pin, 15 s | Weight below: `20 m g` | 5% |
| Load that breaks one link | 10-link chain, every link 5 N; the bottom node pulled down at +0.25 N/s | The set breaking force; the load is the pull plus the chain's weight at the step the first thread breaks, which must be the top one | 5% |
| Longest thread in a hanging sheet | The Curtain scene through `demo.h`, 10 s at default strength | Each column's length from rod to hem against 24 × 0.25 m | 5% stretch |
| Charts are filled and finite | The Curtain and the Chain test through `demo.h`, 5 s each | The Curtain shows 2 charts and the Chain test 1; every chart has measured points and every point and axis value is finite | 0 problems |
| Autoplay does not tear the curtain | The `"autoplay"` keys read from `demo_info`, played through `demo_pointer` at 60 Hz for two loops as the page plays them (released at `loop_s`), default parameters | No thread breaks: the highest thread load stays below 100% of the strength | 100% |
| Curtain: top thread vs weight below | The Curtain through `demo.h`, 10 s; the live Top tension and Weight below metrics | `24 m g` | 5% (as the chain tension check) |
| Chain test scene against the catenary | The Chain test scene through `demo.h`, 30 s with the demo's drag (0.8 /s); the live Catenary gap metric | The catenary, as in the headline check | 1% of the span (as the headline check) |

Why the catenary is a fair reference for a chain of point masses: with equal masses at the nodes,
the slope of each segment of the settled chain equals the continuous catenary's slope at the
segment's midpoint, so the nodes lie on it up to a second-order chord error (millimetres here).
The other error sources are the thread's elastic stretch (about 0.02%) and the residual stretch of
one pass per substep (of order `N g h²` per link, about 0.1%); together they move the sag by under
1 cm, against a 6 cm tolerance.

In steady state the tension test is exact by construction: positions do not change from substep
to substep, so the multipliers acting on each node must exactly cancel its weight. It therefore
checks the force readout and the settling, not the solver's stiffness.

## Known limits

- The cloth lives in the plane. A circle that enters the sheet pushes nodes aside and opens a
  hole, so circles tear through rather than bounce off. Nodes do not collide with each other.
- One pass per substep leaves a small stretch that grows with the length of a hanging thread
  (about `N g h²` per link). It is far below the 5% limit at this size.
- Discs do not spin, and only their collisions with walls bounce; against cloth and each other
  they are perfectly inelastic.
- The breaking rule uses the force averaged over a 1/60 s step, so the strength reads as a
  steady load, not as an instantaneous peak.
- Wind is a made-up field acting through drag; there is no aerodynamics.
- A 2D sheet cannot fold out of its plane, so dragging it sideways shears the whole sheet. Each
  shear link is soft (20 N/m), but all 1,872 of them together resist a sideways move of the hem
  with about 30 N/m, which goes through the few threads next to the hand: a slow sideways pull of
  0.2 m loads the thread beside the grabbed node with about 6 N on top of the weight it already
  holds. A real curtain would fold towards you instead. Lifting the hem compresses the column
  below the hand in the plane, where the bend links push back.
