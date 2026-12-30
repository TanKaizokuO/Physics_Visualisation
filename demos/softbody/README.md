# Soft bodies

Jelly blobs and a balloon: rings of circles joined by springs and filled with a 2D ideal gas. It
runs on the circle engine (`engines/circles`) and uses only its public API, `pe.h`.

| File | What |
|---|---|
| `blob.h`, `blob.c` | The soft-body model: rings, gas force, damping, measured pressure, popping, topology check |
| `demo.c` | Scenes, tools, parameters, layers, charts and equations behind `shared/demo.h` |
| `test.c` | The physics checks |

## Method

**Ring.** A blob of rest radius `R0` is a ring of `N` circles of radius `r = 0.06 m` (45 g each),
`N` chosen so the rest edge `L0 = 2 R0 sin(π/N)` is as close to 0.15 m as possible (and never under
`2r`, so neighbours do not overlap at rest). Each circle is joined to the next by an engine spring link
(`PE_LINK_SPRING`) of rest length `L0`, stiffness `k` (the Spring stiffness slider) and damping ratio
0.5. The engine makes a spring of frequency `f` as stiff as `μ (2π f)²`, with `μ` the pair's reduced
mass, so the demo sets `f = √(2k/m) / 2π` (then scaled for slow motion, below). Neighbouring circles
also collide, so a ring can be squeezed only until its circles touch. A circle is wider than the gap
between two skin circles until an edge stretches by 60%, so at the defaults nothing slips through a skin.

**Gas.** The area `A` of the polygon through the circle centres comes from the shoelace formula,
`A = ½ Σ (x_i y_{i+1} − x_{i+1} y_i)`, in double precision. The gas is ideal and isothermal:
`P = nRT / A`, with `nRT = p A0 g`, where `p` is the Pressure slider (the pressure the blob would have
at its rest area `A0`) and `g` the blob's own inflation (1 at start; the Inflate and Deflate tools
change it). Each edge of length `L` and outward normal `n̂` is pushed with `F = P L n̂`, half on each of
its circles. Summed at a circle that is `F_i = ½ P rot(p_{i+1} − p_{i−1})`, `rot(x, y) = (y, −x)`,
which is exactly `nRT ∇_i ln A`: the gas force is the gradient of the gas energy `−nRT ln A`. So the
forces of a ring add up to zero and have no torque, and the blob keeps its momentum and angular
momentum. Below a tenth of its rest area a blob's gas uses `0.1 A0` instead, so a crushed or
twisted ring never sees an unbounded force.

**Slow motion.** The engine has no per-body force; the gas acts through `pe_apply_impulse` before each
`pe_step`. Once per 1/60 s is far too coarse: between impulses the skin would spring back to its rest
length, and a blob would breathe at 60 Hz. So the engine runs in slow motion. One engine step (1/60 s
of engine time) stands for `SB_DT = 1/480 s` of real time; gravity is divided by 64, velocities by 8,
spring frequencies by 8, so the motion is real time and the gas impulse comes 480 times a second.
Within one step the gas pushes a circle out and the springs pull it back, a swing of about
`F τ² / 12m` around the true equilibrium (`τ` the step, `F` the gas force on a circle, `m` its mass);
at the defaults that is under 0.1 mm, against a stretch of about 2 cm. The demo's fixed step is
`SB_DT`, shorter than 1/60 s, so nothing needs blending (TIME-4).

**Damping.** Apart from the springs' own damping, each blob's motion relative to its rigid motion (the
velocity of its centre of mass plus the rotation that carries its angular momentum) decays at the rate
of the Damping slider, through impulses that keep momentum and angular momentum. A thrown blob flies
and spins freely; its wobble dies out.

**Measured pressure.** `P = nRT / A` is what the model applies. The demo also reads the pressure back
from all the *other* forces on a ring, through the 2D virial theorem. For a closed ring the gas forces
satisfy `Σ q_i · F_gas,i = 2 P A` exactly (`q_i` from the centre of mass). In equilibrium, averaged over
time, every circle's forces balance, so

    2 P A = −Σ q_i · F_other,i − Σ m u_i²,

where `F_other` is the springs' elastic force `k (L − L0)` along each edge, the contact impulses the
engine applied during the step (normal impulse over the whole step; friction from the last substep),
and the tool and damping impulses; `u_i` are velocities relative to the centre of mass. Gravity drops
out (all circles of a blob weigh the same), and so does a spring's damping force on average, since
`c (dL/dt) L = (c/2) d(L²)/dt`. Reading the springs' damping as well biased the result by 0.7% in the
squeeze test (it is read at the end of a step, in the middle of the in-step swing), so it is left out.
This measured pressure agrees with `nRT / A` only if the gas force is right and the blob is in
equilibrium: off the line on the chart means the blob is moving, or something pushes it.

**Popping.** An edge stretched to twice its rest length tears, and so does the edge next to a circle that
touches the Balloon scene's spike. A torn blob loses its gas; its open skin snaps back under its own
tension.

## Scenes and controls

| Scene | Set-up |
|---|---|
| Bouncing blobs | Five blobs (rest radii 0.4 to 0.6 m) between two slanted shelves; one rests on the floor, four are dropped |
| Squeeze | One blob of rest radius 1 m (42 circles) on the floor under a 5.2 m plate that goes down to 0.75 m and back up every 14 s; the chart follows the ideal-gas line |
| Pile of jelly | Sixteen blobs of random rest radius 0.32 to 0.42 m (from the seed) dropped into a 6 m bin |
| Balloon | A balloon of rest radius 0.9 m (38 circles) on a table under a spike. It reaches the spike at a Pressure of about 225 N/m with the default stiffness, or sooner with Inflate |

Tools: **Drag** pulls the nearest circle within 1 m and its two neighbours towards the pointer with a
critically damped spring sized for the blob's mass (3 Hz); letting go throws the blob. **Poke** is a
round finger of radius 0.25 m that pushes circles out of it. **Inflate** and **Deflate** pump gas into
or out of the blob under the pointer, by a factor `e^{±0.8 t}` (inflation from 0.05 to 12 times).

Parameters: Pressure `nRT/A0` (0 to 400 N/m, default 70; the gas follows the slider over 0.25 s, so a
jump does not shock a skin into bursting), Spring stiffness (200 to 5,000 N/m, default 1,500), Damping
(0 to 10 /s, default 1.5), Gravity (0 to 20 m/s², default 9.81). Inside view: **Gas forces** draws the
gas force on every circle (0.015 m per newton). Actions: Reset, Pop (the blob shown in the metrics, or
the one with the highest pressure).

Charts, for the blob last touched (or the scene's main blob): **Pressure against 1/area**, the measured
pressure (smoothed over 0.1 s) against `1/A` with the ideal-gas line `P = nRT · (1/A)` across the same
range (a new line starts when the blob's gas changes); and **P·A over time**, measured against `nRT`.
Metrics: pressure `nRT/A`, area, `nRT`, measured pressure, mean edge length, edge force `P L`, intact
blobs, physics time. Equations: `P·A = nRT`, `F = P·L·n̂` and the virial balance.

Autoplay (first scene, Drag): grabs the blob resting on the floor, swings it up and throws it, then
another near the left.

## Tests

`test.c` writes `results/softbody-<build>.json`; the page reads the headline from there, so no number
is typed here.

| Check | Set-up | Reference | Tolerance |
|---|---|---|---|
| **Slow squeeze: measured P·A against nRT** (headline) | A blob of rest radius 0.8 m, `p` 50 N/m, `k` 3,000 N/m, gravity off, frictionless, between the floor and a plate coming down at 4 cm/s until the gap is 36% of the start; every 10 cm the measured `P·A` (virial) averaged over 0.1 s; the area must fall below 75% of its start | `nRT`, constant (isothermal) | 2%, worst checkpoint |
| Momentum through a collision | Gravity off, a 48 m world: two blobs (0.5 m at 2 m/s, 0.6 m at −1 m/s, off centre) collide, 2 s; the first must pass on over 5% of the momentum | Total momentum stays the same | 0.1% |
| Free blob at rest | Gravity off; a blob of rest radius 0.5 m spawned without gas, then inflated and left for 6 s; at the defaults (`p` 70, `k` 1,500) and with a soft skin (`p` 250, `k` 600) | The regular N-gon with `k (L − L0) = 2 nRT / (N L)`, so `L = ½ (L0 + √(L0² + 8 nRT / Nk))` | 0.5% of the area |
| No circle leaves its ring | Through `demo.h`: Pile of jelly 20 s, Bouncing blobs 10 s with the autoplay's first drag and throw, Squeeze 15 s (one full stroke); after every frame | Every intact ring is a simple polygon (no two non-neighbouring edges cross), counter-clockwise, with no other body's centre inside; no blob popped | Exact (0) |

**Where the free-blob prediction comes from.** At rest the ring is a regular N-gon. Its circles feel
the gas force `P R sin(2π/N)` outwards and two spring tensions `T` inwards, together `2T sin(π/N)`;
so `T = P R cos(π/N)`, the discrete form of Laplace's law. With `P = nRT / (½ N R² sin(2π/N))` and
`L = 2R sin(π/N)` that is `T = 2 nRT / (N L)`, and `T = k (L − L0)`.

**Why 2% for the squeeze.** The measured pressure matches `nRT / A` exactly only in equilibrium, and the
plate moves; the once-per-step gas impulse shifts the sampled shape by `(ωτ)²/12` of the stretch (ω the
breathing frequency), well under 0.1%; springs are read at the end of the step and friction-free contacts
over the whole step. The first run (30 December 2026) was off by at most 0.15% (at the deepest
checkpoint). 2% leaves room for the plate's speed and the contacts' 1 mm slop, and still catches any real
mistake in the gas force: a missing ½ would be 100% off, a force per circle instead of per edge a
factor 2, the wrong normal a change of sign.

**Why 0.5% for the free blob.** The splitting leaves the sampled edge short of equilibrium by about
`F τ² / 12m`, 7×10⁻⁵ m on a radius of 0.55 m, or 0.03% of the area; the engine's soft spring reaches
exactly `k (L − L0)` at rest. The first run was off by 0.004% (defaults) and 0.05% (soft skin). Any
mistake in the gas law, the spring constant or the time scaling would be 10% or more.

## Known limits

- No bending stiffness: a ring holds its shape only by its gas and its tension. With little gas it
  flops like a chain.
- The gas is isothermal and has no mass or inertia: pressure is the same everywhere inside, at once.
- The fill is drawn as a fan from the centre, so a strongly bent ring overlaps itself in the drawing.
- With friction, the measured pressure reads friction from the last substep only, so a blob resting
  on the floor reads about 1% off; the squeeze test is frictionless.
- Very high pressure on a soft skin opens gaps wider than a circle before an edge tears, so blobs could
  pass through each other there; at the settings that can do it (`p` near 400 with `k` near 200) every
  blob bursts instead.
- Everything is circles: skins are bumpy, and the circles' own radius adds 6 cm around each polygon.
