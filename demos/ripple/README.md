# Ripple tank

Waves on a grid that spread from a tap, pass through slits and make bands (SPEC 10.2).

| File | What |
|---|---|
| `ripple.h`, `ripple.c` | Solver only: the wave equation, edges, walls, sources, drops, energy |
| `scene.h` | Scene layout and the scene, parameter, tool and metric ids, shared with the test |
| `bands.h`, `bands.c` | Where the bright bands of two coherent sources lie on this grid: the test's exact reference, and a fast table of it for the live chart |
| `demo.c` | Adapter to `shared/demo.h`: scenes, tools, parameters, layers, chart, equations, overlays, autoplay |
| `test.c` | Physics checks, recorded with `shared/results.h` |
| `demo.mk` | Build settings (engine `none`, 16 MB of WebAssembly memory) |

## Scenes and controls

The world is the grid, one unit per cell: x from 0 to 512, y from 0 to 288. The frame's view
leaves out a 24-cell band at every edge, so the open edges are out of sight and the tank seems
endless.

| Scene | Layout |
|---|---|
| Two slits (scene 0, the default) | Plane waves from a source column at x = 40; a full-height barrier in columns 192–193 with two slits |
| Open water | Three drops placed by the seed |
| One slit | As two slits, with one slit of the set width |
| Two sources | Two point sources in phase at x = 256, the slit gap apart |
| Curved mirror | Plane waves from the left onto a parabolic wall, vertex x = 456, focus (360, 144) |

Two slits is scene 0 because a page that opens a demo without naming a scene loads scene 0.

- **Tools** (parameter 0): *Drop* (tap: one Gaussian drop per press), *Draw wall* and *Erase
  wall* (drag; brush radius 2.5 cells). The right mouse button always erases.
- **Parameters**, all applied at once: wavelength (12 to 40 cells, default 16), slit gap (centre
  to centre, 16 to 160, default 64; also the spacing of the two sources), slit width (2 to 48
  open cells, default 8), damping (0 to 2 per second, default 0), sources on or off.
- **Actions**: calm water (sources fade in again), clear walls.
- **Metrics**: source frequency in Hz, physics time per frame, steps in the last call, and the
  first bright band in cells from the axis, measured and exact (two slits and two sources; 0
  elsewhere, and the measured one stays 0 until a peak forms).
- **Inside view** (overlay toggles, two slits and two sources only):
  - *Paths to the pointer*: the two paths from the slit centres (or the sources) to the pointer,
    brighter when they arrive in step (a bright band) and darker when they cancel, with
    brightness 0.3 + 0.65 cos²(Δφ/2). Until the pointer has been over the water behind the
    sources, they go to the first band on the chart's line.
  - *Exact band lines*: the lines where the phase difference is 2πm, m = −4 … 4, from just past
    the sources to the chart's line, and that line itself (dashed, x = 448.5). Built only while
    shown.

## Proof chart and equations

The chart reads the line SCENE_SCREEN_L = 256 cells behind the middle of the barrier, x = 448.5,
between columns 448 and 449: the line of the two-slit check. Every step adds h² there to a running
exponential mean over about 8 periods, so the chart settles within a second of the waves arriving
and follows changes; it depends only on the steps simulated, never on the wall clock. The mean is
cleared at a reset, by *Calm water*, and when the slit gap or width changes.

| Scene | Chart | Measured | Reference |
|---|---|---|---|
| Two slits | Bands behind the slits | The running mean of h² on every visible row, divided by its largest value, against the distance from the axis (cells) | cos²(Δφ/2), with Δφ the phase difference of the two paths on this grid: 1 exactly on every exact band (the test's reference) and 0 halfway between |
| Two sources | Bands from two sources | The same, on the same line, L = 192.5 cells from the sources | The same, from the two point sources |
| One slit | Behind one slit | The same | None |

Δφ = κ(θ_a) r_a − κ(θ_b) r_b, with κ the far-field phase rate of a point source on this grid
(`bands.c`, from the exact dispersion relation). Computing κ exactly costs about 16,000 sines, so
the demo keeps a table of it from 0° to 45°, every 2.5°, folded onto any direction by the grid's
eight symmetries and read with Catmull-Rom interpolation. The table is rebuilt only when the
wavelength changes (a few milliseconds); its band positions match the exact ones to under 0.003
cells over wavelengths 12–40, gaps 16–160 and both line distances, and the test checks band 1.

Equations shown with live metrics:

| Equation | Metrics |
|---|---|
| ∂²u/∂t² + 2β ∂u/∂t = c² ∇²u | Frequency |
| sin(ω/2) = C √(sin²(k_x/2) + sin²(k_y/2)), C = ½ | Frequency |
| Bright band m: κ(θ₁) r₁ − κ(θ₂) r₂ = 2πm | Band 1 measured (the peak within 10 cells of the exact band on each side of the running mean, refined by a parabola, both sides averaged) and exact |

**Autoplay** (first scene, 7 s loop): three taps with the Drop tool, two behind the slits and one
in front of the barrier, which ripple through the band pattern and teach the main tool.

## Equation and scheme

```
u_tt + 2β u_t = c² (u_xx + u_yy)
```

in cells and steps, with c = 0.5 cells per step. The fixed step is 1/360 s, six steps per 60 Hz
frame, so waves move 180 cells per second and cross the tank in 2.8 s.

The standard second-order leapfrog scheme, with the damping term centred too:

```
(1 + s) u⁺ = 2u − (1 − s) u⁻ + C² (u_E + u_W + u_N + u_S − 4u),     C = c dt/dx = 0.5
```

where s = β dt is the damping per step (the damping slider). It is stable for C ≤ 1/√2 ≈ 0.707.
The new value overwrites u⁻ in place, so the tank needs three float grids in all: two time levels
and the walls (1.7 MB, static).

**Dispersion.** A wave with wavenumbers (kx, ky) runs at the frequency given by
sin(ω/2) = C √(sin²(kx/2) + sin²(ky/2)). Along a grid axis that makes 12-cell waves 0.86% too slow
and 48-cell waves 0.05% too slow; along a diagonal, 12-cell waves are 0.30% slow. Sources are
driven at ω = 2 asin(C sin(π/λ)), so the waves on the grid are exactly the chosen length along
the axis instead of 0.9% shorter.

**Conserved energy.** Because the discrete Laplacian is symmetric, the undamped scheme conserves

```
E = Σ (u⁺ − u)² − C² Σ u⁺ (L u)
```

exactly, up to rounding. E ≥ 0 exactly when C² ≤ ½, the same condition as stability. A naive sum
of squared heights and slopes is not conserved by the scheme and drifts by itself.

**Open edges.** A first-order Mur boundary on the outermost cells,
u⁺[0] = u[1] + (C − 1)/(C + 1) (u⁺[1] − u[0]), the averaged form of the one-way equation
u_t + c u_n = 0. Putting a discrete plane wave into it gives the scheme's exact reflection: at
normal incidence 1.3% of the height at 12 cells, 0.7% at 16 and 0.1% at 40; at an angle θ it
returns about (cos θ − 1)/(cos θ + 1), 7% at 30°, 17% at 45° and 33% at 60°. The 24-cell band in
front of it is plain water, hidden from view, so the corners (each the mean of its two
neighbours) and waves running along an edge stay out of sight. Sources leave the edge cells alone.

Two ways of absorbing oblique waves better were built, measured and dropped (details in
`ripple.c`):

- **A damping band** (s = 0.1 depth³, the first version). The Mur cells then sit in damped water,
  which they are not made for, and the damping's own gradient reflects long waves. Together they
  failed the 2% reflection check at 16 cells and returned far more of 40-cell waves. Any damping
  profile that fits in 24 cells reflects long waves this way.
- **Higdon's second-order boundary** (two one-way factors, at 0° and 60°), which returns well under
  1% at normal incidence and at most 3% up to 60°. Its double root at zero frequency let flat
  offsets grow: a drop released near an edge left offsets several times its height, and in a long
  run with random drops and walls a pocket of water walled off against an edge grew without bound.

A perfectly matched layer in the band would absorb oblique and long waves alike; it is not written
yet.

**Walls** are cells held at height 0 after every step; with a 5-point stencil even a one-cell wall
passes nothing, so walls reflect fully, with a change of sign.

**Sources** add to the new heights after each step, which is a forcing term in the equation. A
full column with forcing F per step radiates plane waves of height F / (2 C² sin k); a single
cell radiates circular waves of height (F / 4C²) √(2 / (π k r)) far away. The demo uses these to
give plane waves height 1 and point sources height 1 at 32 cells. Sources fade in and out over
three periods (raised cosine), so switching them adds no burst of short waves.

**Drops** are Gaussian bumps, σ = 6 cells, released at rest; less than 1% of their amplitude lies at
12-cell wavelengths, the shortest the grid is allowed to carry.

## Drawing

1. Height: `DEMO_FIELD` pointing straight at the current grid (row 0 at the bottom, as the
   layer expects), `DEMO_FLAG_SMOOTH | DEMO_FLAG_SHADED`, diverging palette, symmetric range per
   scene (±0.4 for two slits, ±0.3 one slit, ±0.25 open water, ±1 sources and mirror). Behind a
   slit 8 cells wide the waves are roughly 0.2 high at 100 cells, so the slit scenes use a small
   range and the bright side in front of the barrier simply saturates.
2. Walls: a second `DEMO_FIELD` with `DEMO_FLAG_MASK`.
3. Sources: the source column as a dashed line, or the two point sources as points.
4. The wall brush as a ghost circle while a wall tool is chosen.
5. Overlays, when on: the exact band lines (`DEMO_LINES`, mono) and the paths to the pointer
   (`DEMO_LINES`, heat palette).

## Tests

| Check | Reference | Tolerance | How it is measured |
|---|---|---|---|
| **Bright bands 1 and 2, both sides (headline: band 2, mean of both sides)** | The path difference counted in the grid's own wavelengths: the phase along each path is κ(direction) × length, κ being the far-field phase rate of a point source from the scheme's exact dispersion relation (stationary phase), and a band is where the phases differ by 2πm. Solved by bisection (`bands_position_exact` in `bands.c`): 51.4 and 108.0 cells | 5% | The demo's own Two slits scene through the interface, with λ = 12, d = 64 and 7-cell slits. Mean of h² over 60 periods after 2,400 steps of settling, along the line L = 256 cells behind the middle of the barrier (x = 448.5, averaging columns 448 and 449). Each peak: highest sample within 10 cells of the reference position, refined by a parabola. The continuum formula √(L² + (y + d/2)²) − √(L² + (y − d/2)²) = mλ (49.2 and 104.2 cells, SPEC 10.2) and the error against it are printed with every run, for information. |
| Wave speed, 48.7 cells | The set speed, 0.5 cells per step | 1% | A long wavelength, where the grid's dispersion is 0.05%. The exact standing mode sin(kx x) sin(ky y) of a closed tank (kx = 21π/511, ky = π/287) oscillates at ω; its amplitude (the field projected onto the mode) is timed by zero crossings over about 30 periods, and speed = ω/\|k\|. |
| Wave speed, 12.0 cells | The scheme's exact dispersion relation | 1% | The same with kx = 85π/511. This checks the solver at the shortest allowed wavelength, where the scheme itself is 0.86% slow. |
| Energy, closed tank | Constant | 0.5% | Two drops in a closed tank (edges held at 0), no damping, 3,600 steps (10 s); worst \|E − E₀\|/E₀ of the conserved discrete energy above. |
| Reflection at the edge | None | under 2% of the incoming height | A 16-cell wave packet (Gaussian envelope, σ = 24 cells) started moving right along a channel between walls on rows 40 and 248. The channel keeps it one guided mode, 2.2° off the normal, so nothing diffracts off the top and bottom edges into the probe. Largest \|u\| at the probe (x = 360) after step 600, over the largest before it. |
| Live band chart | Both series filled with one point per visible row, every point finite, the measured one peaking at 1 | 0 bad points | The demo's frame straight after the two-slit check. |
| Live band 1 reference | `bands_position_exact`, the reference above | 0.01 cells | The *Band 1, exact* metric, from the demo's κ table. |
| Live band 1, measured | The same | 5% | The *Band 1, measured* metric, from the demo's running mean (about the last 8 periods). |

**Why the band reference counts the grid's wavelengths.** The source is tuned so waves along x
are exactly 12 cells long, but waves leaving the slits at an angle are slightly longer on this grid
(0.19% at 17.6°, 0.39% at 28°). The exact dispersion relation therefore puts the bands 2.1 cells
(4.3%) and 3.7 cells (3.6%) further out than the continuum formula. Checked against the formula,
band 1 sat at the 5% limit, or past it on one side, because of the grid's anisotropy rather than
anything the solver does. The wave-speed check at 12 cells already uses the exact dispersion
relation for the same reason. What still moves the measured peaks: the intensity envelope pulls
each band about 1% towards the axis, and the edges send back part of the diffracted waves. Band 2
lies 40 cells from the top and bottom edges, which those waves meet at 55° to 70°, where the Mur
boundary returns a quarter to a half of their height; that pulls band 2 inwards by a few cells,
the largest error left in these checks. The reflection check at normal incidence should read near
0.7%, and the energy should move only by float rounding.

Results are written by `make test` and `make test-web` to `results/ripple-native.json` and
`results/ripple-wasm.json`; the page reads the headline from there. No measured number is typed
into this file.

## Known limits

- The grid is fixed at 512 × 288 cells and the wave speed at half a cell per step.
- No wavelengths under 12 cells. Even there, waves along the axes are 0.86% slow and along the
  diagonals 0.30% slow, so the grid is slightly anisotropic.
- The open edges absorb well only near normal incidence (above): waves that meet an edge at 45°
  come back with about a sixth of their height, at 60° a third, and grazing waves barely leave.
  The check tests normal incidence at 16 cells only. A perfectly matched layer in the hidden band
  would fix this; the damping band and Higdon's boundary that were tried are described above.
- Walls are whole cells, so the mirror is a staircase parabola, and they hold the water at zero
  (a fixed end) rather than at zero slope. Fringe positions do not depend on that, but a slit
  narrower than about half a wavelength between wall centres stops passing a travelling wave.
- Heights are floats. The energy is conserved to float rounding, not exactly.
- Point-source heights use the continuum far-field formula, and the per-scene colour ranges are
  estimates; both may need tuning once the page draws them.
- Speed (NEW-3): each frame is about 885,000 cell updates. `make bench` and `make bench-web` on
  30 December 2026, run under heavy load (so upper bounds), put every scene at a median of 0.89 to
  1.03 ms per frame natively and 0.35 to 0.38 ms in WebAssembly (Node).
