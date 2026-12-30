# Quantum slits

An electron's wave function passes through two slits, and a detection screen catches electrons one
dot at a time until the bands appear. The two-dimensional time-dependent Schrödinger equation,
solved with the split-step Fourier method on a 256 × 256 grid.

| File | What |
|---|---|
| `qm.h`, `qm.c` | Solver only: the radix-2 FFT, the split-step, the absorbing edges, packets, norm, energy, moments, flux |
| `scene.h` | Layout, the scene, parameter, tool, action, metric and chart ids, shared with the test |
| `demo.c` | Adapter to `shared/demo.h`: scenes, walls, tools, the detection screen, layers, charts |
| `test.c` | Physics checks, recorded with `shared/results.h` |
| `demo.mk` | Build settings (engine `none`, `-O3`, 16 MB of WebAssembly memory) |

## Scenes and controls

The world is the grid, one unit per cell: x and y from 0 to 256. The frame's view leaves out the
24-cell absorbing band at every edge (x and y 24 to 232) and adds, to the right, the detection
screen seen face on (x 240 to 296).

| Scene | Layout |
|---|---|
| Two slits (scene 0, the default) | A packet of λ = 8 cells, 10 cells long and 24 across, starts at x = 64 and runs right into a wall in columns 112–115 with two slits 6 cells wide, 48 apart (centre to centre). The screen is the line x = 224.5 |
| One slit | The same wall with one slit 16 cells wide |
| Free packet | A round packet, σ₀ = 6 cells, from x = 60 through empty space |
| Tunnelling | A packet of λ = 16 cells, 14 long and 20 across, from x = 84 against a rectangular barrier of 1.25 E, 6 cells wide (columns 140–145), the full height of the box |

Loaded after another scene, each scene sets the wavelength, the slit gap and width and the barrier
height it needs (the table above); a reset of the same scene keeps what the visitor chose.

- **Tools** (parameter 0): *Launch* (press where the electron starts and drag the way it should go;
  a tap launches it to the right; the packet replaces the one in flight), *Draw wall* and *Erase
  wall* (drag; brush radius 3 cells). The right mouse button always erases.
- **Parameters**: wavelength λ of a new packet (6 to 16 cells; changing it launches again), slit
  gap (24 to 80 cells) and slit width (2 to 24 cells; both rebuild the slits and launch again),
  barrier height of every wall (0.5 to 10, in units of the packet's energy E), *Measure* (the
  screen records hits), *Repeat* (launch again once the box is empty).
- **Inside view** (overlay toggles): *Phase (Re ψ)* draws the real part of ψ instead of |ψ|²;
  *Absorbing edges* widens the view to the whole grid and shows the absorbing band.
- **Actions**: launch again, clear the screen, clear walls (all of them, the scene's too).
- **Metrics**: detections, probability left in the box, probability through the screen, the exact
  transmission (tunnelling scene), wavelength, energy k²/2, rms width of |ψ|² and its exact value
  (free packet), time since the launch, physics time and steps per frame.
- **Charts**: the screen's histogram against the Fraunhofer far-field intensity (slit scenes);
  the packet's width against σ(t) (free packet); the probability through the screen against the
  exact transmission (tunnelling).
- **Equations**: the Schrödinger equation, λ = 2π/k and E = ħ²k²/2m, the bright-band condition,
  σ(t), and the transmission of a rectangular barrier, each with its live values.
- **Autoplay**: in the Two slits scene a hand presses at (60, 128), drags right and lets go, then
  watches the packet for 7 s.

## Equation and method

```
iħ ∂ψ/∂t = −(ħ²/2m) ∇²ψ + V ψ
```

in units where ħ = m = 1 and lengths are grid cells. A packet of wavenumber k has the de Broglie
wavelength λ = 2π/k and energy E = k²/2; it moves at k cells per unit of time.

**Split-step Fourier (Strang splitting).** One step of length dt:

```
ψ ← P ψ,            P = exp(−i V dt/2 − W dt/2)        in real space
ψ ← F⁻¹ K F ψ,      K = exp(−i dt (kx² + ky²)/2)        in Fourier space
ψ ← P ψ
```

The kinetic factor is exact for every wavenumber the grid holds (|k| ≤ π per cell): a free packet
moves and spreads exactly, in every direction, with no grid dispersion or anisotropy. The only
error is the splitting, second order in dt, and it comes from the commutator of T and V, so only
where V changes. With W = 0 every factor has modulus 1 and the FFT pair is unitary, so the norm is
kept to rounding.

**Time.** dt = 0.25. The demo's fixed step is 1/240 s, so four solver steps per 60 Hz frame and one
unit of solver time per frame: the default packet crosses the 208 visible cells in about 4.4 s.

**FFT.** Written here, radix 2, with static buffers. The 2D transform is two passes of a "vector"
FFT that transforms along the row index with whole rows as the elements, so the inner loop runs
along a row, contiguous in memory, and vectorises; a blocked transpose sits between the passes.
The forward transform decimates in frequency (output in bit-reversed order) and the inverse
decimates in time (input in that order), so there is no bit-reversal pass: the kinetic table is
stored in the same order, and the 1/(nx ny) of the inverse is folded into it. The solver takes any
power-of-two grid up to 65,536 cells.

**Walls** are a potential V = V₀ × (wall field, 0 to 1), with V₀ the barrier height times the
packet's energy. The slit wall and drawn walls have soft faces, a smoothstep over one cell either
side: the splitting error goes with how fast V changes, and with sharp faces the energy of the Two
slits run wandered by 0.3% at dt = 0.5 (measured while building this demo); soft faces and
dt = 0.25 bring it well under the 0.1% the test asks. The slit wall is 4 cells thick at 6 E, so the
wave crossing it falls by about e⁻⁷, a factor of a thousand, in amplitude. The tunnelling barrier is a sharp rectangle,
since the exact formula is for one.

**Absorbing edges.** A complex absorbing potential −iW in a 24-cell band at every edge, with
W = 1.3 E s², where s rises from 0 at the inner side of the band to 1 at the edge. Without it the
periodic grid would bring every wave back in on the far side. Measured while building this demo
(1D packets at normal incidence, dt = 0.5), it returns about 10⁻⁷ of the probability at λ = 6 to
8 cells and 6 × 10⁻⁶ at 16; the strength scales with E because a fixed W = 0.4 returned 37 times
more at 16 cells.

**Detection (the Born rule).** The screen is the line x = 224.5. Each step, the probability that
crosses it row by row is the current j_x = Im(ψ* ∂ψ/∂x) times dt (8th-order central difference),
the exact distribution of where an electron first meets the screen. Each launch stands for 3,000
identical electrons sent one at a time, so the screen owes 3,000 times that probability in dots,
and each dot's row is drawn from the step's flux profile with the seeded generator
(`shared/rng.h`); its position across the panel is random (the slits are long in the third
direction, which the model does not resolve). The panel keeps the latest 4,000 dots; the newest
are drawn larger, and also on the screen line.

**Far-field curve.** The chart's reference is the Fraunhofer intensity of two slits of width w,
d apart, cos²(πd sinθ/λ) sinc²(πw sinθ/λ), projected onto the flat screen L = 108.5 cells
behind the slits' exit face (per unit height that is F(θ) cos²θ / L) and scaled to the number of
dots. It is the textbook far field, so near the edges of the screen it differs from the
simulation by a few per cent in position and more in height.

## Drawing

1. The wave: a `DEMO_FIELD` over the visible window, heat palette, of p / (p + 0.4 p_ref) with
   p = |ψ|²: linear for faint waves, saturating smoothly, so the faint bands and the bright
   reflected wave both keep their shape. p_ref is an exposure that follows the brightest |ψ|² in
   view, or, in the slit scenes once something has come through, the brightest behind the slits.
   With *Phase (Re ψ)*, Re ψ / (|ψ| + 0.5 √p_ref) on the diverging palette: blue and orange are
   troughs and crests (the phase), brightness grows with |ψ|.
2. Walls: a second field, added as grey, brighter for higher walls.
3. With *Absorbing edges*, the band as a blue glow rising towards the edge.
4. The screen panel's backdrop, then the dots (points, added).
5. The screen line; while launching, the aim as a dashed line and the packet as a ghost circle;
   the wall brush as a ghost circle.

## Tests

| Check | Reference | Tolerance | How it is measured |
|---|---|---|---|
| Norm, no absorber | Exactly 1 | 10⁻⁶ absolute | The Two slits scene with the absorber switched off, 1,600 steps (the whole run: the packet hits the wall, splits and wraps round); worst \|N − 1\|, every 8 steps |
| Free packet width | σ(t) = σ₀ √(1 + (t / 2σ₀²)²) | 0.5% | The Free packet scene; second moments of \|ψ\|² in x and y at t = 40, 80, 120 (σ grows from 6 to 11.7 cells); worst of the six |
| **Bright bands 1–3, both sides (headline: the worst of the six)** | Where the distances to the two slits differ by mλ, λ = 2π/k: √(L² + (y + d/2)²) − √(L² + (y − d/2)²) = mλ, solved by bisection, L = 108.5 cells from the slits' exit face | 5% | The demo's Two slits scene as it opens, until the box is empty (t = 500); the demo's own record of the probability through the screen per row (the dots' exact distribution, without their noise); each peak is the highest row within 6 cells of the reference, refined by a parabola. The far-field formula L tan(asin(mλ/d)) is printed for information |
| Energy, closed box | Constant ⟨T⟩ + ⟨V⟩, kinetic part in Fourier space | 0.1% | Worst \|E − E₀\|/E₀ every 8 steps, absorber off: the Two slits run above, and the Tunnelling scene for 3,200 steps |
| Tunnelling | T(E) = [1 + V₀² sinh²(κa) / 4E(V₀ − E)]⁻¹, κ = √(2(V₀ − E)) (sin above the barrier), averaged over the packet's Gaussian distribution of kx (mean k, standard deviation 1/2σ_along) by Simpson's rule in the test | 5% | The demo's Tunnelling scene as it opens: barrier and packet separate into x and y, so the motion across x is exactly one-dimensional (quasi-1D on the 2D solver). The probability through the screen over the whole run (t = 1,400, the box empty) |

**Near field and the bands.** The bands are measured 108.5 cells behind slits 48 apart, so the
exact path difference is used, not the far-field formula, which puts band 3 2% closer to the axis.
L is measured from the slits' exit face: the wave is guided through the 4-cell channels and
spreads from their far end; measured from the middle of the wall, as for a thin screen, every
reference moves out by 2%. What still moves the peaks: the intensity envelope (each slit's own
diffraction, the 1/r spreading and the slant of a flat screen) falls away from the axis and pulls
each peak towards it. While building this demo a Rayleigh–Sommerfeld integral for these slits (monochromatic, uniform
slits) put that pull at 0.6%, 0.9% and 1.6% for bands 1 to 3, close to what the simulation shows.
The gap of 48 cells (λ/d = 1/6) keeps it small; at d = 32 the same integral put band 2 3.6% in.

**The grid and tunnelling.** A sharp step on a grid is not quite the continuum's. In a convergence
study while building this demo (1D, same method), the transmission of this barrier came out low
by 7.4% with 8 cells per wavelength, 1.7% with 16 and 0.4% with 32: a part that falls as the square
of the cell size per wavelength. That is why the Tunnelling scene uses λ = 16, and why the test
measures the scene as it opens. Run through the scene itself while building this demo, the
measured transmission sat 1.8% under the exact figure at λ = 16, 3.6% at 12 and 9% at 8 (where the
barrier is more opaque, T about 3%); the page shows both figures side by side.

Results are written by `make test` and `make test-web` to `results/quantum-native.json` and
`results/quantum-wasm.json`; the page reads the headline from there. No test result is typed into
this file.

## Known limits

- Two dimensions: the slits are long in the third direction, and the dots' horizontal position on
  the panel is only drawn at random.
- The grid is fixed at 256 × 256 cells; wavelengths run from 6 to 16 cells. Shorter waves would
  alias against the sharp barrier's edges; longer ones need more room than the box has.
- One packet at a time, not interacting; "electrons" sent one at a time are identical runs.
- The absorbing band absorbs well at all angles the scenes produce, but not perfectly: waves that
  graze it return a little, and a packet launched into it loses part of itself at once.
- Walls are a finite potential: below about 1 E they let much of the wave through (on purpose for
  the barrier height slider), and their soft faces make a slit's edges fuzzy by about a cell.
- The display is not linear in |ψ|² above the exposure (see Drawing), and the exposure changes as
  the packet moves.
- The Fraunhofer curve in the screen chart is the far field; the simulation is not.
