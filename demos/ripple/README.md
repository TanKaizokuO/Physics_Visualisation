# Ripple tank

Waves on a grid that spread from a tap, pass through slits and make bands (SPEC 10.2).

| File | What |
|---|---|
| `ripple.h`, `ripple.c` | Solver only: the wave equation, edges, walls, sources, drops, energy |
| `scene.h` | Scene layout and the scene, parameter, tool and metric ids, shared with the test |
| `demo.c` | Adapter to `shared/demo.h`: scenes, tools, parameters, layers |
| `test.c` | Physics checks, recorded with `shared/results.h` |
| `demo.mk` | Build settings (engine `none`, 16 MB of WebAssembly memory) |

## Scenes and controls

The world is the grid, one unit per cell: x from 0 to 512, y from 0 to 288. The frame's view
leaves out the 24-cell absorbing band, so the tank seems endless.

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
- **Metrics**: source frequency in Hz, physics time per frame, steps in the last call.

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

where s = β dt is the damping per step (sponge plus slider). It is stable for C ≤ 1/√2 ≈ 0.707.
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
u⁺[0] = u[1] + (C − 1)/(C + 1) (u⁺[1] − u[0]), passes waves at normal incidence; it returns about
(1 − C²) k²/16 of the height (0.7% at 16 cells, 1.3% at 12) and more at oblique incidence,
(cos θ − 1)/(cos θ + 1), 17% at 45°. In front of it a 24-cell sponge, s = 0.1 depth³ (depth 0 at
the inner edge of the band, 1 at the grid edge), damps whatever crosses the band and comes back by
exp(−2.4 / cos θ): 0.09 at normal incidence, 0.03 at 45°. Starting the sponge as a cube keeps its
own reflection, from the change in damping, at about s‴/(16 k³ ω): 0.02% at 16 cells, 0.9% at 40.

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

## Tests

| Check | Reference | Tolerance | How it is measured |
|---|---|---|---|
| **Bright bands 1 and 2, both sides (headline: band 2, mean of both sides)** | √(L² + (y + d/2)²) − √(L² + (y − d/2)²) = mλ, solved by bisection in the test: 49.2 and 104.2 cells | 5% | The demo's own Two slits scene through the interface, with λ = 12, d = 64 and 7-cell slits. Mean of h² over 60 periods after 2,400 steps of settling, along the line L = 256 cells behind the middle of the barrier (x = 448.5, averaging columns 448 and 449). Each peak: highest sample within 10 cells of the exact position, refined by a parabola. |
| Wave speed, 48.7 cells | The set speed, 0.5 cells per step | 1% | A long wavelength, where the grid's dispersion is 0.05%. The exact standing mode sin(kx x) sin(ky y) of a closed tank (kx = 21π/511, ky = π/287) oscillates at ω; its amplitude (the field projected onto the mode) is timed by zero crossings over about 30 periods, and speed = ω/\|k\|. |
| Wave speed, 12.0 cells | The scheme's exact dispersion relation | 1% | The same with kx = 85π/511. This checks the solver at the shortest allowed wavelength, where the scheme itself is 0.86% slow. |
| Energy, closed tank | Constant | 0.5% | Two drops in a closed tank (edges held at 0), no damping, 3,600 steps (10 s); worst \|E − E₀\|/E₀ of the conserved discrete energy above. |
| Reflection at the edge | None | under 2% of the incoming height | A 16-cell wave packet (Gaussian envelope, σ = 24 cells) started moving right along a channel between walls on rows 40 and 248. The channel keeps it one guided mode, 2.2° off the normal, so nothing diffracts off the top and bottom bands into the probe. Largest \|u\| at the probe (x = 360) after step 600, over the largest before it. |

Expected sizes, from the analysis above: the envelope pulls each band about 1% towards the axis,
the reflection should be near 0.1%, and the energy should move only by float rounding. The grid's
anisotropy pushes the bands the other way: the source is tuned so waves along x are exactly 12
cells long, and waves leaving the slits at an angle are slightly longer (0.19% at 17.6°, 0.39% at
28°). The exact dispersion relation puts the bands 2.2 cells (4.4%) and 3.7 cells (3.6%) further
out than the formula, so band 1 should read about 3 to 4% high: inside the 5% tolerance, but with
the least margin of any check here.

Results are written by `make test` and `make test-web` to `results/ripple-native.json` and
`results/ripple-wasm.json`; the page reads the headline from there. No measured number is typed
into this file.

## Known limits

- The grid is fixed at 512 × 288 cells and the wave speed at half a cell per step.
- No wavelengths under 12 cells. Even there, waves along the axes are 0.86% slow and along the
  diagonals 0.30% slow, so the grid is slightly anisotropic.
- The absorbing edge is tested only at normal incidence and 16 cells. By the estimates above it
  returns about 1% of 40-cell waves and up to about 0.6% at 45°; long waves at steep angles fare
  worst, since the band is only 24 cells deep.
- Walls are whole cells, so the mirror is a staircase parabola, and they hold the water at zero
  (a fixed end) rather than at zero slope. Fringe positions do not depend on that, but a slit
  narrower than about half a wavelength between wall centres stops passing a travelling wave.
- Heights are floats. The energy is conserved to float rounding, not exactly.
- Point-source heights use the continuum far-field formula, and the per-scene colour ranges are
  estimates; both may need tuning once the page draws them.
- Speed has not been measured yet (NEW-3). Each frame is about 885,000 cell updates.
