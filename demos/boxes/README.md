# Boxes

Rigid boxes, and the convex pieces cut from them: a pyramid, tall stacks, a domino run, a brick wall
held by breakable joints, and a slope. This is the full version of SPEC 10.5 (stages D1 to D5). It
uses no engine from `engines/`: the rigid-body engine is `rb.c`, written for this demo.

| File | What |
|---|---|
| `rb.h`, `rb.c` | The engine: convex polygons, collisions, the solver, joints, sleeping, cutting |
| `boxes.h` | Scene and parameter numbers and the world accessor, shared by `demo.c` and `test.c` |
| `demo.c` | Scenes, tools, parameters, layers, charts, equations and autoplay behind `shared/demo.h` |
| `test.c` | The physics checks, stages D1 to D5 |

## Method

**Bodies.** Every body is a convex polygon of up to 8 vertices, stored counter-clockwise around its
centroid. Mass, centroid and moment of inertia come from a fan of triangles (as Box2D's
`b2ComputePolygonMass`). Masses are per metre of depth (densities in kg/m²). Everything is double
precision and static: 512 body slots, 1,024 joints, two contact lists of 4,096 pairs. Nothing is
allocated.

**Collision.** Pairs are found by sweep and prune along x: the order is kept from the last substep and
re-sorted by insertion. Each pair gets the separating axis test, then the incident edge is clipped
against the reference face's side planes. That gives a manifold of up to two points, each with a
feature id (Box2D's `b2CollidePolygons`). Contacts are speculative: a pair gets contacts from
2 cm apart plus the distance both bodies could move in the substep. A point that is still apart may
close its gap in this substep and no more, so a fast box stops at the surface instead of sinking in.

**Solver.** Sequential impulses with warm starting. Each point's accumulated normal and friction
impulses are carried to the next substep by feature id. Friction is Coulomb's law per point: the
tangent impulse stays within `μ` times that point's normal impulse. A pair uses the smaller of its
two friction coefficients and the larger of its two restitutions. Static surfaces have friction 1,
so a box's own value rules. Restitution applies to impacts faster than 1 m/s, in the substep where
the surfaces meet.

**Position correction: split impulses.** Overlap beyond a slop of 5 mm is removed through separate
pseudo velocities. They are solved like the contacts, move positions only, and are discarded after
each substep. Each substep removes 20% of the excess overlap, at most 5 cm. So the correction
never adds momentum or energy, unlike Baumgarte terms in the real velocities. Joint drift is
corrected the same way.

**Substeps.** One step is 1/60 s with 4 substeps (the *Substeps* parameter, 1 to 8). Each substep
detects collisions afresh, adds gravity, warm-starts, runs 8 velocity iterations (*Iterations*,
1 to 30), checks joints, runs the same number of pseudo-velocity iterations and moves the bodies.
Since the step is 1/60 s, poses are blended between the last two steps for drawing (TIME-4).

**Joints.** A revolute joint pins a point of one body to a point of another (2 constraints, solved
with the 2×2 effective mass). A joint's load is the impulse it applied in the substep divided by the
substep. A joint whose load passes its breaking force is removed at once, and both bodies wake.
Joints may join two bodies that also touch; their contacts still act.

**Sleeping.** A body's sleep timer runs while it moves slower than 1 cm/s and 2°/s. Bodies joined by
touching contacts or by joints form an island (union-find, each step). An island sleeps when all
its bodies have been slow for 0.5 s, and wakes as soon as any of them moves. A moving body that
reaches a sleeping one wakes it within the same substep. Sleeping bodies are drawn dimmer.

**Cutting.** `rb_cut` splits a body along a line into two convex pieces (Sutherland-Hodgman on its
local polygon). A cut is refused if a piece would be smaller than 40 cm² or thinner than about 3 cm
(2 · area / perimeter ≥ 1.5 cm), or have more than 8 vertices. Each piece moves exactly as that part
of the body did: `v + ω × (c_piece − c)`, the same `ω` and angle. So momentum, angular momentum,
kinetic energy and the centre of mass are kept up to rounding. Joints go with the piece their
anchor is on.

**Exact mass.** Every mass is a whole multiple of 2⁻⁴⁰ kg, and the world's total stays below
2¹³ kg. So every sum or difference of masses needs at most 53 bits and is exact in double precision,
in any order. A cut rounds the larger piece's share to that grid and gives the smaller piece the
rest, so `m₁ + m₂ = m` with no rounding at all. The total mass, however many cuts are made, is
exactly what it was.

## Scenes and controls

| Scene | Set-up |
|---|---|
| Box pyramid | 10 rows of 0.5 m boxes, 55 in all. The page's idle autoplay lifts the top box off and flings it, then pulls a bottom corner box out |
| Tall stack | Columns of 10 boxes of 0.6 m, 15 of 0.5 m and 20 of 0.4 m (8 m tall), each box off centre by up to 1 cm at random (seeded) |
| Domino run | An octagon rolls down a ramp into 22 dominoes, each 9% taller than the last (0.35 m up to about 2.1 m), which end on a small pile of boxes |
| Breakable wall | 14 rows of 0.5 × 0.25 m bricks in running bond, every touching pair held by two joints near the ends of the shared edge (787 joints), and a heavy octagon (density 6) on a 6 m rigid rod, let go from 60° |
| Slope | A slope of the set angle (default 30°) with four boxes of friction 0.2, 0.4, 0.6 and 0.8 from the bottom. A box slides when tan θ is above its own μ; the chart compares the μ = 0.2 box's slide with ½ g (sin θ − μ cos θ) t² |

The room is 16 m wide, with walls, a floor and a ceiling at 12 m (the view shows up to 9 m).

Tools: **Drag** pulls a box with a soft spring (Box2D's mouse joint: 5 Hz, damping ratio 0.7, force
up to 1,000 times the box's weight); letting go flings it. The right mouse button always drags.
**Throw**: drag to aim, let go to launch a 0.4 m box at 3 m/s per metre dragged (at most 25 m/s); the
16 most recent stay. **Cut**: drag a line right through boxes; each one the line crosses from side to
side is split (up to 24 per stroke). **Explode**: tap to push everything within 2.5 m outwards
(10 m/s at the centre).

Parameters: gravity, friction (not the slope boxes, which keep their own), restitution, substeps,
iterations, sleeping, joint strength (5 to 2,000 N, default 40), slope angle (5° to 40°, applied at
the next reset). Inside view: contact points with their normals, coloured by force, and joint
loads (load over strength). Actions: Reset, Explode.

Charts: stack height against the start (pyramid, stack), dominoes down, joints holding, the slide
on the slope against the formula, and total energy (kinetic plus potential) in every scene.

The last metric, **Impacts**, drives the page's optional click sound (`web/js/sound.js`): a running
count, since the scene was built, of pairs whose surfaces met within a substep while closing at 1 m/s
or faster (`RB_IMPACT_SPEED`, the speed from which impacts bounce), once per pair and substep. `rb.c`
counts them in `RbWorld.impacts` while it prepares the contacts; nothing in the step reads the count,
so the motion is the same with or without it. The scenes start at rest, so the count stays near 0
until something falls, is thrown or explodes (the untouched domino run counts 35).

## Tests

`test.c` writes `results/boxes-<build>.json`; the page reads the headline from there, so no number
is typed here.

| Stage | Check | Set-up | Reference | Tolerance |
|---|---|---|---|---|
| D1 | **Slides above the threshold** (headline) | A 0.5 m box, μ = 0.5, on a slope with tan θ = 1.02 μ (and 1.005 μ), sleeping off | Acceleration from 1 s to 5 s equals g (sin θ − μ cos θ) | 5% |
| D1 | Sticks below it | The same at tan θ = 0.98 μ (and 0.995 μ) | Distance slid from 1 s to 5 s | 1 mm |
| D2 | Momentum, box against box | Gravity off: a 0.5 m box at 12 m/s, turning at 1 rad/s, hits a 0.8 × 0.4 m box off centre, 2 s | Total momentum unchanged; the struck box must get over 10% of it | 0.1% |
| D2 | No deep overlap | The same collision | Deepest overlap of any contact | 1 cm |
| D2 | Restitution | Head-on, faces parallel, no friction, e = 0.5, equal boxes | Separation speed / approach speed = e | 2% |
| D3 | Ten boxes stand | 10 boxes of 0.5 m, each off centre by up to 1 cm, sleeping off, 60 s | Largest sideways drift, and the top box's height change, from 1 s to 60 s | 1 cm each |
| D3 | Then sleep | Sleeping switched on afterwards | Time until all ten sleep | 2 s |
| D3 | The demo's Tall stack | The scene through `demo.h`, default parameters, 60 s | All 45 boxes asleep; highest corner unchanged from 1 s | 2 cm |
| D4 | A joint breaks at its load | A 0.4 m box on a joint of strength 20 N, then a force on it rising at 2 N/s, down or sideways | Load at the step it breaks (weight plus pull, as vectors) | 5% each |
| D5 | Total mass after cutting | Three moving boxes, gravity off, one cut, then 40 random cut attempts (at least 10 must succeed) | Sum of masses | Exact |
| D5 | Momentum, angular momentum, kinetic energy, centre of mass | The same cuts | Unchanged | 10⁻⁹ (relative; metres for the centre) |
| D5 | Momentum while the pieces collide | The pieces, 2 s later | Unchanged | 0.1% |
| D5 | Cut tool | A Cut stroke across the pyramid's top box through `demo.h` | Total mass, and one more body | Exact |

Notes on the set-ups:

- **D1** measures from 1 s on, because the box starts 1 mm above the slope. While it drops it slides
  freely, by `1 mm · tan θ`, which is not friction. Sleeping is off, so a slow start can never pass
  for rest. The threshold is checked at ±2% (as SPEC 10.5 asks) and at ±0.5%, to show it is sharp.
- **D2**'s 0.1% is the destruction demo's momentum tolerance. Impulses act in equal and opposite
  pairs and the split-impulse correction never touches velocities, so the change is rounding alone.
- **D3**'s first part runs with sleeping off, so the solver itself holds the stack for 60 s.
- **D4**'s anchor block sits 0.3 m above the box, so the box's corners cannot strike it as it swings
  out sideways. Joined bodies collide, and the first run of this test (30 December 2026) had the
  block touching the box: the turning box struck it and broke the joint early. The load rises
  slowly enough to count as static.
- **D5**'s 10⁻⁹ is far above double rounding (about 10⁻¹⁶) and far below any real error: a piece
  given a wrong velocity, or a mass off by one grid step, would miss it.

## Known limits

- Polygons only, with up to 8 vertices; no circles. Cuts that would make more are refused.
- No continuous collision. Speculative contacts catch anything that moves less than about its own
  size in a substep. A thin piece thrown very fast at a thin wall could still pass through it (the
  room is closed, and a body that leaves it or goes non-finite is removed).
- Stacking uses one point at a time (no block solver for two-point manifolds). Stacks of 20 stand
  at the default 4 substeps and 8 iterations; taller ones may need more.
- Speculative restitution: a fast box bounces in the substep its surface would meet the other, so it
  may turn back up to one substep's travel short of touching.
- A joint's load is that of one substep, so a sharp blow counts at full strength.
- Joined bodies still collide. That is what the wall needs (bricks in contact, joints for tension
  and shear), but it means a pin joint must leave room for the bodies to turn.
- Sleeping can stop a box on a slope only just steeper than its friction: below 0.02 m/s² it stays
  under 1 cm/s for the 0.5 s it takes to fall asleep. Switch Sleeping off to see it slide.
