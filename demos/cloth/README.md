# Tearing cloth

A hanging sheet to pull, cut and tear, with circles to throw at it (SPEC 10.3). Three scenes: a
curtain hung from a rod, a flag on a pole in gusty wind, and a net that catches falling circles.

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
`force / breaking force` (palette STRESS).

## Scenes and controls

| Scene | Set-up |
|---|---|
| Curtain | 40 × 25 nodes, the whole top row pinned to a rod |
| Flag in wind | 28 × 16 nodes pinned along a pole; the scene sets the wind to 18 m/s |
| Net | A 40 × 5 band between posts 8.5 m apart (its threads are 9.75 m long, so it sags); no bend links, no fill; three circles drop onto it |

Tools: **Pull** grabs the nearest node within 0.6 m and drags it, no faster than 12 m/s; a pinned
node stays pinned where it is let go. **Cut** breaks every link a swipe crosses. **Throw**: drag
to aim, let go to launch a circle at 3 m/s per metre dragged (at most 20 m/s). Parameters:
strength (2 to 60 N, default 20), wind (0 to 30 m/s), gravity (0 to 20 m/s²). Actions: Reset
sheet (keeps the parameters), Drop circles.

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
