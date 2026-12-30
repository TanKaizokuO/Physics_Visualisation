# Optics

Beams of light bending through glass. White light fans out into a spectrum
in a prism, a lens brings parallel rays to a focus, a glass block shifts a
beam sideways, and a half disc shows total internal reflection.

The demo traces rays exactly in 2D through glass made of straight edges and
circular arcs (SPEC 10.4). Nothing moves on its own. There is no time step:
the rays are traced again only when the light, the glass or a setting
changes. Every other frame is marked unchanged, so an idle page costs almost
nothing.

| File | What |
|---|---|
| `optics.h`, `optics.c` | The tracer: shapes, intersections, Fresnel, the splitting tree |
| `demo.c` | The `shared/demo.h` adapter: scenes, tools, parameters, layers, charts, equations, overlay, autoplay |
| `test.c` | Physics checks; writes `results/optics-<build>.json` |
| `demo.mk` | Build settings: no engine, 16 MB of WebAssembly memory |

## Equations

**Snell's law, vector form.** For a unit direction **d** reaching a surface
whose unit normal **N** faces the incoming side, with cos i = −**d**·**N**,
η = n₁/n₂ and sin²t = η²(1 − cos²i):

- reflected: **r** = **d** + 2 cos i **N**
- refracted: **t** = η**d** + (η cos i − cos t) **N**, with cos t = √(1 − sin²t)
- if sin²t > 1, there is no refracted ray: total internal reflection.

**Fresnel equations.** With a = n₁ cos i, b = n₂ cos t for s polarisation
(electric field out of the plane) and c = n₂ cos i, d = n₁ cos t for p
polarisation (field in the plane):

    R_s = ((a − b)/(a + b))²      T_s = 4ab/(a + b)²
    R_p = ((c − d)/(c + d))²      T_p = 4cd/(c + d)²

T comes from the transmitted amplitude t_s = 2a/(a + b), times the factor
b/a for the change in beam width and wave impedance. It is not computed as
1 − R. R + T = 1 follows from the algebra, and the energy check tests it.

**Polarisation.** In 2D every plane of incidence is the drawing plane, so s
and p light never mix. Each ray carries both powers and splits each with its
own coefficients. This is exact, costs no extra rays, and is right after
many surfaces. Averaging R_s and R_p at each surface would be right only at
the first. Sources are unpolarised: half the power s, half p.

**Dispersion.** The Cauchy law n(λ) = A + B/λ² with λ in micrometres and
B = 0.0042 µm². The *Glass index* parameter is the index at the helium d
line, 587.56 nm, where glass catalogues quote it. A is set so that n(587.56)
equals the parameter, so moving the slider shifts the whole curve and keeps
the spread of colours. At the default, 1.5168 (BK7), A = 1.50463, which is
the spec's 1.5046 to its four decimals. The index then runs from 1.5328 at
386 nm to 1.5116 at 774 nm. White light is traced as 32 wavelengths, the
centres of 32 equal bands from 380 to 780 nm, each starting at full power.
Single-colour light traces one wavelength, set by the *Wavelength*
parameter, on the same curve.

## Method

- **Shapes.** Each glass piece is a closed boundary of up to 8 edges, run
  anticlockwise, so the outward normal is on the right of each edge. An edge
  is a line segment or a circular arc with a signed sweep: positive bulges
  out (convex), negative curves in (concave). Builders make polygons
  (prisms, blocks), circles, half discs and converging lenses. A lens is two
  arcs, or an arc and a flat face, meeting at the rim height where the two
  sags add up to the centre thickness, found by bisection.
- **Intersections** are solved in closed form. A line uses two cross
  products. A circle uses the numerically stable pair of quadratic roots,
  then an angle test that keeps only hits within the arc. The arc test lets
  a ray pass outside a lens rim cleanly, and stops a ray leaving one face of
  a lens from hitting the far side of that face's circle.
- **Self-intersection.** A new ray starts on the surface it came from. A
  straight edge cannot be met again by a straight ray, so that edge is
  skipped. On an arc, the root at the start point is exactly t = 0, so the
  other root is exactly −2 **d**·(**o** − **c**) and is used directly, with
  no epsilon fight. Other surfaces must be at least 10⁻⁹ cm away. Corners
  are widened by 10⁻¹² of an edge, so a ray through a corner hits one edge
  rather than slipping between them.
- **Which side is glass.** A hit whose outward normal faces the ray is air
  to glass. Any other hit is glass to air. Rays keep no record of the medium
  they are in, so a light placed inside glass is handled by its first hit.
- **The splitting tree** is walked depth first with a fixed stack that
  never holds more than 33 entries: one waiting sibling per level, plus the
  pair just pushed.
  There is no recursion and no allocation. A branch is dropped when its
  power is at or below 0.5% of its source ray's starting power, and a path
  stops at the 32nd surface. The segment after the 32nd surface is drawn up
  to where it would meet the next one. The total is capped at 65,536
  segments. Each source ray gets an equal share of the space still free, so
  a cap that bites thins every part of the beam a little instead of
  dropping its last rays.
- **Layers.** Rays are `DEMO_LINES` with `DEMO_PAL_SPECTRUM` and
  `DEMO_FLAG_ADDITIVE`. `value` is the wavelength, (λ − 380)/400. `width` is
  0.06 cm × √(power), with power relative to the start. The square root
  keeps a 4% reflection visible, a fifth of the beam's width, while strong
  beams still dominate. Under additive blending, 32 overlapping colours add
  up to white. Glass is a `DEMO_TRIANGLES` fan (arcs cut into 3.75° pieces)
  with `DEMO_PAL_MATERIAL` entry 5 in `GHOST` style, outlined with lines. The
  light is a `DEMO_FLAG_RING` point whose radius line points along the beam,
  plus a short line for its exit window. With the inside view on, two more
  `DEMO_LINES` layers follow: the normals (mono, dashed) and the reflected and
  refracted stubs (`DEMO_PAL_STRESS`, value 1 red, 0 green). Units are
  centimetres; the view is 32 × 18 cm.
- **Tools.** *Move* drags the light or a piece of glass. *Rotate* turns a
  piece about its origin, or aims the light at the pointer when the press is
  on the light or on empty space. The right mouse button always turns. A
  half disc turns about the centre of its flat face, so in the total
  internal reflection scene the light keeps entering the curved side square
  on while the angle at the flat face changes. Tools run once per
  `demo_advance` (IF-2). The *Reset* action puts the scene back as it was
  loaded but leaves the clock running, since `sim_time` counts from
  `demo_init` (`shared/demo.h`).

## Proof charts, metrics and inside view

Each change traces the centre line of the beam once more, on its own, at the reference wavelength
(the d line, 587.56 nm, for white light; the chosen colour otherwise), with every branch kept to
three surfaces, and measures it from its segments alone, as `test.c` does:

- **Incidence** and **Reflected**: at the surface the scene is about. That is where the beam
  enters glass, except in the total internal reflection scene, where it is the flat face met
  from inside. Reflected is the reflected segment's power over the incoming one, in %.
- **Deviation** and **Deviation, Snell**: when the beam enters one flat face and leaves straight
  through another, the angle between the ray coming in and the ray going out, and the value
  δ = θᵢ + asin(n sin(A − asin(sin θᵢ / n))) − A for those two faces (A is the angle between them,
  0 for parallel faces, and θᵢ is signed towards their meeting point). Both stay 0 through a
  curved face or after a total reflection, where that formula does not apply.

Charts, swept with single traced rays at the same wavelength after every change (180 rays, about
0.2 ms). The current beam is marked on the measured curve by a vertical stem (three points at one
x: up, down to the foot, up again). Nothing depends on the wall clock.

| Scene | Chart | Traced | Reference |
|---|---|---|---|
| Prism | Prism deviation | Rays at the midpoint of the face the beam enters, incidence 0°–89.5° in 0.5° steps towards the apex, kept when they leave through the face the beam leaves by; deviation between the entering and leaving segments | Snell's law for those two faces, δ(θᵢ) above, where the second face lets light out (from about 29° at n = 1.5168) |
| Total internal reflection | Reflection at the flat face | Rays aimed at the centre of the flat face, so they enter the curved side square on and meet the flat face from inside at 0°–89.5°; reflected over arriving power | The Fresnel equations for unpolarised light written out in `demo.c` (not the tracer's `opt_fresnel`), 100% past the critical angle |

The prism chart follows the faces the beam crosses; if the beam stops crossing two flat faces
(missing the prism, or reflected inside), it keeps the last faces it had, without the stem. The
lens and glass block scenes have no chart.

Equations shown with live metrics:

| Equation | Metrics |
|---|---|
| n₁ sin θ₁ = n₂ sin θ₂ | Index, incidence |
| δ = θ₁ + asin(n sin(A − asin(sin θ₁ / n))) − A | Incidence, deviation, deviation by Snell |
| R = ½(Rₛ + Rₚ), Rₛ = ((n₁cos θ₁ − n₂cos θ₂)/(n₁cos θ₁ + n₂cos θ₂))² | Reflected, critical angle |

**Inside view** (*Normals and strengths*, an overlay toggle): at every surface a ray meets with at
least 2% of its source's power, the surface normal (dashed, 0.9 cm each side) and two stubs along
the reflected (red) and refracted (green) rays, each STUB_LEN × √(share) long with STUB_LEN =
1.6 cm, the share being the Fresnel split of that ray's own s and p power. A total reflection
shows one full-length red stub. For white light only the band nearest the d line is marked, since
32 colours would draw the same marks; at most 256 surfaces.

**Autoplay** (first scene, 8.5 s loop): drags the light up and back with *Move* (the beam shifts
but its incidence does not change), then turns the prism with the right button 15° each way and
back, so the stem on the deviation chart runs from about 34° to 62° through the minimum.

## Scenes

| Scene | Set-up |
|---|---|
| Prism (default) | 60° prism, side 7 cm. One white ray meets it near minimum deviation |
| Lens | Biconvex lens, both radii 12 cm, 2 cm thick. A 6 cm beam of 11 rays |
| Glass block | 10 × 4 cm block, then a glass rod 2 cm in radius. 3 rays heading 40° below horizontal |
| Total internal reflection | Half disc, radius 6 cm. One ray at the centre of the flat face, at 45° |

## Checks

Testing Snell's law with code built on Snell's law proves little. Every
angle in `test.c` is measured from the traced segments alone. A segment's
direction is (x₁ − x₀, y₁ − y₀). Surface normals come from the shapes the
test built, never from the tracer. Angles between directions use atan2 of
the cross and dot products, which keeps full precision near 0°. Reflected
and refracted children are told apart by geometry: a refracted ray still
moves the same way along the normal. The glass in the checks has no
dispersion: n = 1.5168 at every wavelength.

| Check | How | Reference | Tolerance |
|---|---|---|---|
| Refraction angle | A ray meets a block's flat face at every whole degree from 0° to 89° from air, and 0° to 40° from inside. The refraction angle is measured from the refracted segment and compared with asin(sin θᵢ n₁/n₂), using the *measured* incidence | Snell's law | 0.001° |
| Critical angle | A ray enters a half disc square on and meets the flat face from inside. Bisection on the source angle finds where the refracted ray stops appearing in the trace. The incidence is then measured from the inside segment | asin(1/1.5168) = 41.2452° | 0.01° |
| **Minimum deviation** (headline) | 60° prism. Scan the incidence from 30° to 85° in 0.25° steps, then refine with a golden-section search. Deviation is the angle between the entering and the leaving segment | 2 asin(n sin 30°) − 60° = 38.6467° | 0.01° |
| Lens focus, biconvex | R₁ = 15 cm, R₂ = −15 cm, d = 0.8 cm. Rays at 0.01 and 0.02 cm from the axis. Where each exit segment crosses the axis, extrapolated to height 0 to remove the h² aberration term | Thick-lens lensmaker, back focal length 14.379 cm | 1% |
| Lens focus, plano-convex | R₁ = 12 cm, flat back, d = 1 cm, the same way | Thick-lens lensmaker, back focal length 22.561 cm | 1% |
| Energy | Powers on the reflected and refracted segments over the incoming power, for s and p light separately, at 10 angles from air (with Brewster's 56.6°) and 7 from glass (with 33.4°) | R + T = 100% | 0.0001% |
| 32 surfaces | A ray inside a glass disc with sin i = 4/5 reflects totally for ever | Stops after 32 surfaces | exact |
| 0.5% cut | A ray through a slab with the demo's settings | Weakest drawn ray ≥ 0.5%, and some branch cut | exact |
| Live charts | The demo's prism and total internal reflection scenes through the interface: both series filled, every point finite | 0 bad points | exact |
| Live prism chart | Every traced point on the deviation chart (stem excluded) | 60° prism, δ = i + asin(n sin(60° − asin(sin i / n))) − 60°, worked out in the test with n = 1.5168 as a float | 0.01° |
| Live flat-face chart | Every traced point on the reflection chart (stem excluded) | Fresnel equations for unpolarised light, worked out in the test | 0.001 percentage points |

The lens uses the **thick-lens** form, because the thin-lens formula puts the
focus of the biconvex test lens nearly 2% too close. That form is exact for rays near the
axis at any thickness:

    1/f = (n − 1) [1/R₁ − 1/R₂ + (n − 1) d / (n R₁ R₂)]
    BFL = f [1 − (n − 1) d / (n R₁)]

The checks use no hidden tolerances. Each search either finds a value or
fails the check (NaN), and the shapes are built so that the expected path
exists.

## Results

The test writes its measured values to `results/optics-native.json` and
`results/optics-wasm.json`, and the page reads them from there. No measured
number is typed into this file. The table above gives the reference values,
which come from the formulas.

## Known limits

- 2D only. Rays stay in the plane; real lenses also focus out of it.
- No absorption, scattering, diffraction or interference. Light is rays,
  not waves.
- Glass pieces must not overlap. Where they do, every surface is still
  treated as glass against air. Pieces can be dragged into each other; the
  result is then wrong but harmless.
- Every piece shares one glass. The index parameter applies to all of them.
- A ray that passes exactly through a corner hits one of the two edges,
  chosen by rounding. A ray that would meet a neighbouring surface within
  10⁻⁹ cm of its start misses it.
- Power is drawn as line width with a square root, which is a display
  choice. The traced powers themselves are exact.
- The Cauchy law is a fit for visible light. It is not valid in the
  ultraviolet or infrared, and the demo never goes there.
