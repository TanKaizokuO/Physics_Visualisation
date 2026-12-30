# Destruction

Walls, towers and a bridge built from bonded circles, knocked down with a wrecking ball (the small
version of SPEC 10.5). It runs on the circle engine (`engines/circles`) and uses only its public
API, `pe.h`.

| File | What |
|---|---|
| `bonds.h`, `bonds.c` | Triangular blocks of circles, their bonds, breaking, and the hanging strip used by the headline test and the Strip test scene |
| `demo.c` | Scenes, tools, parameters, layers, live charts, equations and the autoplay behind `shared/demo.h` |
| `test.c` | The physics checks, and checks of the charts and the autoplay |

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
drawn dimmer; the Strip test's heavy grip is steel grey. The inside view "Show contact forces" recolours the bonds and adds the contacts
(see below).

## Scenes and controls

| Scene | Set-up |
|---|---|
| Wall | A wall 14 circles wide and 28 rows high (4.8 m), a lower one behind it, and the ball on a 5.7 m rope let go from up to 60° back, so it swings straight into the wall |
| Towers | Three towers (5 × 34, 7 × 26 and 5 × 40 rows, the tallest 6.9 m); the ball hangs still beside them |
| Bridge | Two piers five circles wide under a deck six rows deep, spanning 4.6 m; the ball hangs above it |
| Strip test | The headline test's strip (below), hung in the middle of the world with its grip 3.9 m above the floor; gravity starts at 0 and rises by itself so that it reaches the predicted breaking load after 12 s, then holds once the strip has come apart. The ball hangs still 3 m to the left |

The wrecking ball has density 5 (bricks 1, thrown circles 3) and hangs from a rope link, which
only limits the length.

Tools: **Wrecking ball** pulls the ball towards the pointer with the engine's drag spring from
anywhere on the screen; letting go swings it. **Throw**: drag to aim, let go to launch a 0.2 m
circle at 3 m/s per metre dragged (at most 25 m/s); the 16 most recent stay. **Hand** drags any
circle. Parameters: bond strength (2 to 400 N, default 50), ball radius (0.3 to 1.5 m, applied at
the next reset), gravity (0 to 20 m/s²), and the inside-view toggle "Show contact forces". In the
Strip test scene gravity is driven by the ramp, not by the Gravity slider (the slider keeps its
value and acts again in the other scenes); the Bond strength slider still acts there, and the
ramp follows it. Actions: Reset, Explode (at the middle of what is still bonded, 2.5 m radius).

**Autoplay.** While a visitor is idle the page plays 6.5 s of pointer keyframes in the Wall scene
with the Wrecking ball tool: the pointer catches the ball as the scene lets it go, pulls it up and
back to the left, holds it, and lets go, so the ball swings into the wall about 1.4 s later. The
keys are written once in `demo.c` (`AUTOPLAY_KEYS`), for `demo_info` and for `test.c`, which plays
them the way the page does and checks that the press grabs the ball and the swing breaks bonds.

## Live charts, equations and the inside view

The frame carries live charts (interface version 2). Every point is recorded once per fixed step,
from simulated time, never per drawn frame, so the same seed and scene give the same charts.

| Chart | Scenes | x | y | Series |
|---|---|---|---|---|
| Highest bond load | Wall, Towers, Bridge | Time (s), the last 20 s | % of strength | The most loaded breakable bond, read after the solve and before breaking; the 100% line |
| Bonds intact | Wall, Towers, Bridge | Time (s), the last 20 s | Bonds | Bonds still whole |
| Strip: bond force vs weight hung | Strip test | Weight hung (N) | Force (N) | `Σ F · cos θ` over the live bonds under the top row; the predicted breaking load as a line |

**What they prove.** In the Strip test, the vertical components of the forces in the ten bonds
under the top row must carry exactly the weight hanging below them, since nothing else holds it
(contacts cannot pull, and the strip moves slowly). The measured line lies on `y = x` the whole way
(within 2.2 N, the most in the first second as the strip takes up the rising load; about 0.3 N near
400 N), and it stops where the strip comes apart, at the dashed line
`W_break = Σ F_break · cos θ = 10 · F_break · cos 30°` (433 N at the default 50 N); the strip opens
there, as in the headline test, whose measured value is in `results/`. The x value is gravity times the mass still bonded below the top
row, so the chart shows the force balance and the breaking rule at once. Moving the Bond strength
slider moves the dashed line, and the ramp follows it.

In the other scenes the highest-load chart shows that bonds break only past 100% of their strength:
it is read before breaking, so the step that breaks a bond shows the overshoot above the line, and
the bonds-intact chart drops at exactly those steps. A structure standing still stays well below
100% (at the default strength, about 12% for the Towers and 30% for the Bridge, whose deck bends).

**Equations** (shown with live values):

| Equation | Live values |
|---|---|
| `F = J_peak ÷ h   (h = 1/480 s); a bond breaks when F > F_break` | Highest bond load (%) |
| `W_break = Σ F_break · cos θ = 10 · F_break · cos 30°` | Weight hung (N), Predicted break (N) |

`h` is the substep, `(1/60 s) / 8`; `demo.c` fails to compile if `DX_SUBSTEPS` changes without the
text. The metrics Weight hung and Predicted break are 0 outside the Strip test.

The last metric, **Impacts**, drives the page's optional click sound (`web/js/sound.js`): a running
count, since the scene was built, of contacts that took load in a step while closing at 1 m/s or
faster, read after each `pe_step` from the engine's own list of the step's impacts (`PeWorld.hit`), so
the step is the same with or without it. 1 m/s rather than the Circles demo's 2 m/s: a bonded wall
crumbles gently, and 2 m/s would count under a third of the Wall's impacts.

**Inside view: Show contact forces.** With the toggle on, the bonds and the contacts are drawn in
the diverging palette (DIVERGE), dark at the middle of the scale:

| Colour | Meaning |
|---|---|
| Orange | Tension: a bond pulling its two circles together (the sign of the link's impulse says which way it acts) |
| Blue | Compression: a contact pushing two circles apart (a line from centre to centre, or from a circle's centre to the point where it touches a wall), or a bond being squeezed |
| Dark | Little force |

Value `0.5 ± 0.5 · force / scale`, clamped, with scale = the Bond strength, so full colour means a
force equal to the strength and both kinds of line share one scale. A contact's force is its normal
impulse in the last substep divided by `h`; a bond's is its measured load. Contacts in sleeping
piles keep the impulse they had when the pile fell asleep. At rest most lines are dark, since the
forces are small next to the strength (the strongest contact in the Towers carries about 16 N); a
blow lights up the paths the force takes, and in the Strip test the diagonal bonds turn orange
while the rods and the contacts along the rows turn blue (the rows are squeezed inwards). Contacts
drawn are capped at 8,192, far above what these scenes hold.

## Tests

`test.c` writes `results/destruction-<build>.json`; the page reads the headline from there, so no
number is typed here.

| Check | Set-up | Reference | Tolerance |
|---|---|---|---|
| Bonded tower standing for 60 s | The Towers scene through `demo.h`, default strength, 3,600 steps | No bond lost | Exact |
| | The same run | The highest circle stays where it settled after the first second | 2 cm |
| **Load that pulls a bonded strip apart** (headline) | A strip 6 circles wide and 14 rows high, its top row held by rods, the bottom 3 rows 40 times denser as a weight, the even rows held at their length (below); gravity raised from 0 so the predicted break comes after about 12 s | Sum over the bonds below the top row of `F_break · cos θ`, θ each bond's angle to the pull | 10% |
| Momentum through a collision | Gravity off, sleeping off: the wrecking ball at 6 m/s into a free 8 × 8 bonded block, 1 s | Total momentum stays the same | 0.1% |
| Charts | The Wall scene driven by the autoplay keys, and the Strip test scene until it comes apart, through `demo.h` | Each frame reports the designed charts (index, series count), each measured series has points and every point is finite | Exact |
| Autoplay | The same Wall run | The press grabs the ball and the swing it lets go breaks bonds | At least 1 |
| Strip test scene | The scene through `demo.h`, default strength | The weight hung at the chart's last point (when the strip came apart) against the scene's predicted breaking load | 10% (the headline's: same strip and same claim; this checks the scene and its chart, it is not a second headline) |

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
specimen. `dx_strip_build` in `bonds.c` builds the strip for both the test and the Strip test scene,
in the same order of engine calls as before it was shared (the headline's measured value did not
change by a bit).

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
