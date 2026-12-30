# Destruction

Walls, towers and a bridge built from bonded circles, knocked down with a wrecking ball (the small
version of SPEC 10.5). It runs on the circle engine (`engines/circles`) and uses only its public
API, `pe.h`.

| File | What |
|---|---|
| `bonds.h`, `bonds.c` | Triangular blocks of circles, their bonds, and breaking |
| `demo.c` | Scenes, tools, parameters and layers behind `shared/demo.h` |
| `test.c` | The physics checks |

## Method

**Packing.** Every bonded circle has radius `r = 0.1 m`. Rows are `r √3` apart and every other
row is shifted by `r`, like bricks, so each circle touches up to six neighbours. Even rows hold
`cols` circles and odd rows one fewer, so every block is mirror symmetric.

**Bonds.** Every pair of circles whose centres are within `r_a + r_b + 0.01 m` is joined by an
engine link of kind `PE_LINK_SPRING` at its current length: 120 Hz, damping ratio 1. The engine
solves a spring as a soft constraint (`make_soft` in `engines/circles/src/solver.c`), with
stiffness `k = μ ω²`, where `μ` is the pair's reduced mass and `ω = 2π · 120 /s`. For two bricks
(0.0314 kg each) that is about 8.9 kN/m, so a bond at the default strength of 50 N is stretched by
about 5.6 mm (2.8%) when it lets go. Critical damping keeps a struck wall from ringing. Each
interior circle has three bonds of its own (six shared), so a scene stays well inside the engine's
4,096 links: 1,448 bonds for the Wall scene, 1,278 for Towers.

Touching circles also meet through the engine's ordinary contacts, which are rigid beyond a
1 mm overlap. So a bond carries tension and only small compression, like mortar.

**Breaking.** Each link records `peak`, the largest impulse it applied in one substep of the
step. Its force is `peak / h`, with `h = (1/60 s) / 8` (the demo runs the engine with 8 substeps
instead of 4, so stiff bonds converge). After every `pe_step`, a bond whose force passed its
breaking force is removed with `pe_remove_link`. This is the engine's own rule
(`break_links`: `peak > breakForce · h`), applied by the demo rather than by the engine, because
the engine fixes a link's breaking force when the link is made and the Bond strength slider must
change it on live bonds. Changing it wakes every body, so a sleeping structure feels it at once.
A bond whose two circles both sleep is not solved; it keeps its last measured load.

**Drawing.** One engine step is 1/60 s, so positions and angles are blended between the last two
steps (TIME-4). Bonds are coloured by `load / breaking force` (palette STRESS). Circles that still
have a bond, circles with none left, and thrown circles get three colours; sleeping circles are
drawn dimmer.

## Scenes and controls

| Scene | Set-up |
|---|---|
| Wall | A wall 14 circles wide and 28 rows high (4.8 m), a lower one behind it, and the ball on a 5.7 m rope let go from up to 60° back, so it swings straight into the wall |
| Towers | Three towers (5 × 34, 7 × 26 and 5 × 40 rows, the tallest 6.9 m); the ball hangs still beside them |
| Bridge | Two piers five circles wide under a deck six rows deep, spanning 4.6 m; the ball hangs above it |

The wrecking ball has density 5 (bricks 1, thrown circles 3) and hangs from a rope link, which
only limits the length.

Tools: **Wrecking ball** pulls the ball towards the pointer with the engine's drag spring from
anywhere on the screen; letting go swings it. **Throw**: drag to aim, let go to launch a 0.2 m
circle at 3 m/s per metre dragged (at most 25 m/s); the 16 most recent stay. **Hand** drags any
circle. Parameters: bond strength (2 to 400 N, default 50), ball radius (0.3 to 1.5 m, applied at
the next reset), gravity (0 to 20 m/s²). Actions: Reset, Explode (at the middle of what is still
bonded, 2.5 m radius).

## Tests

`test.c` writes `results/destruction-<build>.json`; the page reads the headline from there, so no
number is typed here.

| Check | Set-up | Reference | Tolerance |
|---|---|---|---|
| Bonded tower standing for 60 s | The Towers scene through `demo.h`, default strength, 3,600 steps | No bond lost | Exact |
| | The same run | The highest circle stays where it settled after the first second | 2 cm |
| **Load that pulls a bonded strip apart** (headline) | A strip 6 circles wide and 14 rows high, its top row held by rods, the bottom 3 rows 40 times denser as a weight, the even rows held at their length (below); gravity raised from 0 so the predicted break comes after about 12 s | Sum over the bonds below the top row of `F_break · cos θ`, θ each bond's angle to the pull | 10% |
| Momentum through a collision | Gravity off, sleeping off: the wrecking ball at 6 m/s into a free 8 × 8 bonded block, 1 s | Total momentum stays the same | 0.1% |

**Why the strip has a clean reference.** The rows are horizontal and the pull is vertical, so the
bonds across a row interface are all diagonals at 30° to the pull (the horizontal bonds do not
cross it). Under a vertical pull, a uniform stretch with every diagonal at the same tension is an
exact equilibrium of this lattice, provided the even rows keep their length: both diagonals of an
even row's end circle pull it inwards, and the row must push back without giving. The odd rows
need nothing. Then the ten bonds of an interface reach their breaking force together. The
interface under the anchored top row carries the most weight, and the strip should open there at
`weight = 10 · F_break · cos 30°`. The load is raised through gravity because the engine applies
gravity in every substep, while an impulse applied between steps would reach the bonds as a jolt.
The measured load is gravity times the mass of everything cut off, at the step the grip loses its
last bonded path to the top row. Bonds inside the grip are unbreakable: it is the clamp, not the
specimen.

**Why the even rows are held by rods.** In the demo's own structures nothing holds a row at its
length. Contacts leave the first 1 mm of overlap alone (`SLOP` in `engines/circles/src/solver.c`),
and the horizontal bonds are springs as soft as the diagonals. So under load the even rows narrow at
their ends: the outermost diagonal of each interface loses part of its stretch and the one next to
it takes more. The first run of this test (30 December 2026) was made that way. It opened at 90% of
the reference, and not under the top row but three rows lower, where the strip is free to narrow; the
top row is held in place by its rods. That is a real stress concentration of this lattice, not an
error of the solver, but it means the ten bonds no longer share the load equally, so the reference
no longer applies. In the test the even rows' horizontal bonds are therefore rods: rigid,
unbreakable, and crossing no interface, so they change nothing in the reference except making its
assumption true. The bonds stretch by about 3% before they break, which turns them slightly towards
the pull and raises the expected load by under 1%; the reference keeps the undeformed 30°.

A narrower strip, two circles wide, needs no rods, since mirror symmetry alone makes its two
diagonals share the load; it was not chosen because it tests only two bonds.

A design that was rejected: pulling along the rows. Then the horizontal bonds take most of the
load. A 60° diagonal stretches only a quarter as much as a horizontal bond when the contacts stop
the strip from narrowing, and not at all when it may narrow freely. So the horizontal bonds break
first, at roughly 70 to 75% of the "sum times cosine" reference.

**Headline.** The strip test is the headline because it is the only check of breaking itself,
which is what this demo is about. The tower check is pass or fail, and conservation of momentum
is a property of the engine that the Circles demo already shows.

## Known limits

- Everything is circles, so broken pieces are bumpy and pack loosely.
- A bond's strength does not depend on whether it is pulled or squeezed. Compression goes mostly
  through contacts, so in practice bonds break in tension.
- The force read from `peak` is the largest in any substep, so a sharp blow counts at full
  strength even if it lasts one substep (1/480 s).
- Rows of a loaded structure narrow a little (contacts leave 1 mm of overlap alone, and bonds are
  springs), so the bonds at a structure's edges share load unevenly and it breaks somewhat below
  the sum of its bonds' strengths. The strip test holds its rows with rods to measure breaking
  itself (see Tests).
- The circles in a structure are all the same size; the lattice builder assumes it.
- Building bonds checks every pair of a block, O(n²), once per scene load (about 400 circles per
  block here).
