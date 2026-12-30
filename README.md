<div align="center">

# Physics Engines Demo

**Real physics simulations in C11, running natively and live in the browser through one small interface**

Two engines · eleven demos · 380 of 380 physics checks passing, natively and in WebAssembly · one C interface · WebAssembly + WebGL2 · MIT

[Demos](#demos) · [On the page](#on-the-page) · [How it works](#how-it-works) · [Tests](#tests) · [Speed](#speed) · [Build and run](#build-and-run) · [Status](#status) · [Layout](#layout) · [License](#license)

![C11](https://img.shields.io/badge/C11-00599C?style=flat-square&logo=c&logoColor=white)
![WebAssembly](https://img.shields.io/badge/WebAssembly-654FF0?style=flat-square&logo=webassembly&logoColor=white)
![WebGL2](https://img.shields.io/badge/WebGL2-990000?style=flat-square&logo=webgl&logoColor=white)
![Emscripten](https://img.shields.io/badge/Emscripten-7.0.5-4B32C3?style=flat-square)
![raylib](https://img.shields.io/badge/raylib-6.2-black?style=flat-square)
![Cloudflare Workers](https://img.shields.io/badge/Cloudflare_Workers-F38020?style=flat-square&logo=cloudflare&logoColor=white)

</div>

Each demo is a small C program written against one interface, [`shared/demo.h`](shared/demo.h): nine
functions that load a scene, step it with a fixed time step, take pointer input, and return what to draw
as a list of layers (points, lines, a field or triangles) plus up to four live charts. The same C code
builds into a native raylib viewer and into a WebAssembly module that a plain HTML page draws with WebGL2.
JavaScript holds no physics. Every demo has tests that compare it with a known physical result, and the
page shows the measured number from the test output, never a hand-typed one.

## Demos

| Demo | Physics | Checked against | Headline result |
|---|---|---|---|
| [Water](demos/water) | 2D weakly compressible SPH, AVX2, three quality levels plus a threaded High | Martin & Moyce (1952) dam-break front | Mean front error, time aligned: Low 2.74%, Medium 2.98%, High 2.57% (limit 10%) |
| [Circles](demos/circles) | Impulse solver, 4 substeps, ropes, springs, belts, attractors, bit-for-bit repeatable | Momentum, free fall, pile overlap, native-against-web state hash | Worst overlap in a settled pile of 10,000 circles: 1.92 mm (limit 5 mm) |
| [Pendulums](demos/pendulum) | Double pendulum, RK4 in double precision, hundreds of copies | Energy drift, exact large-swing period, normal modes | Energy drift over 60 s from 120°: 6.2 × 10⁻⁷ % (WebAssembly 6.4 × 10⁻⁷ %; limit 0.01%) |
| [Ripple tank](demos/ripple) | 2D wave equation on a 512 × 288 grid, absorbing edges | Two-slit band positions from the exact path difference | Second bright band within 3.2% of the exact position (limit 5%) |
| [Tearing cloth](demos/cloth) | XPBD sheet that tears | Catenary, tension, breaking load | Hanging chain against the catenary: largest gap 0.085% of the span (limit 1%) |
| [Optics](demos/optics) | Exact 2D ray tracing, Fresnel splitting, dispersion | Snell, critical angle, prism minimum deviation, lensmaker | 60° prism, n = 1.5168: minimum deviation 38.6467°, off by 7 × 10⁻¹⁵° (WebAssembly: 0; limit 0.01°) |
| [Destruction](demos/destruction) | Bonded circles on the circle engine | Tower stability, pull-apart load, momentum | Strip pulled apart at 436.0 N against 433.0 N predicted, 0.69% (limit 10%) |
| [Quantum slits](demos/quantum) | 2D Schrödinger equation, split-step Fourier on a 256 × 256 grid | Band positions, norm, free-packet spreading, energy, tunnelling | Bright bands 1 to 3 within 2.1% of the exact path difference, worst of six (limit 5%) |
| [Gravity](demos/gravity) | Barnes-Hut N-body with quadrupole cells, leapfrog | Energy, momentum, Kepler's third law, force error against direct sums | Energy error of a 6,144-star Plummer sphere over 42 dynamical times: 0.0050% (limit 0.1%) |
| [Boxes](demos/boxes) | Rigid convex polygons: contact manifolds, friction, stacking, breakable joints, cutting | SPEC stages D1 to D5 | Box sliding just above its friction threshold: acceleration equals g (sin θ − μ cos θ) to 3 × 10⁻¹⁴ (limit 5%) |
| [Soft bodies](demos/softbody) | Rings of circles on springs filled with an ideal gas, on the circle engine | Pressure-volume law, momentum, equilibrium shape | Slow squeeze: measured P·A within 0.14% of nRT (limit 2%) |

Headlines are from `results/*.json` (commit `38fad6f`, 30 December 2026). The native and WebAssembly
builds give the same value to the digits shown unless the table says otherwise; water's threaded High
gives exactly High's values. Each demo's README explains its checks, tolerances and limits.

The two engines live in their own folders, each with its own build, tests and notes:

- [`engines/fluid`](engines/fluid): the SPH engine, used by the water demo.
- [`engines/circles`](engines/circles): the circle engine `pe`, used by circles, destruction and soft
  bodies. Runs repeat bit for bit, natively and in WebAssembly.

Pendulums, ripple tank, cloth, optics, quantum slits, gravity and boxes carry their own solvers in their
demo folders.

## On the page

- **Live proof charts.** Each demo draws up to four small charts of what it measures against the
  reference while it runs: water's dam front against Martin & Moyce's 15 points, the pendulum's energy
  drift, the chain against the catenary, the quantum screen against the two-slit pattern, the Plummer
  sphere's energy error, and more. Points are taken per step, never from the clock, so a scene always
  draws the same chart. Several demos have a test scene that runs the test's own set-up live.
- **Equations.** Cards with each demo's governing equations and live values from its metrics.
- **Inside view.** Toggles that draw what the solver does: water's neighbour grid, the circle solver's
  contact groups, velocity and force arrows, and so on.
- **Autoplay.** When nobody touches the page, a ghost hand plays the demo's own pointer keyframes; any
  input stops it at once. It never runs under `prefers-reduced-motion`.
- **Share links.** Scene, seed, quality level and changed settings go in the address, for example
  `#water?scene=1&p2=12`.
- **Bit-for-bit badge.** In circles' first scene, untouched, the page compares the browser's live state
  hash after 3,600 steps with the one the native test recorded, and says whether they match.
- **Tilt to pour.** On a phone or tablet, tilting the device turns gravity (water's tilt, the circles'
  gravity direction). Off by default; iOS asks for permission.
- **Sound.** Optional clicks driven by the Impacts metric of circles, boxes and destruction. Off by default.
- **Web Worker.** The demo's WebAssembly module runs in a module worker, so a slow step never holds up
  drawing or input. Frames come back in transferred buffers, or in a SharedArrayBuffer when the page is
  cross-origin isolated. Without module workers, or if the worker does not start, the page runs the
  module itself; `?worker=0` and `?worker=1` force either path.
- **Threaded water.** `water-high-mt` runs the fluid engine's thread pool on WebAssembly threads (three
  pthreads plus the caller). The page uses it only when it is cross-origin isolated and the browser
  reports at least 4 cores; otherwise High is single-threaded.

## How it works

```
 engines/fluid, engines/circles     physics only; no drawing, no browser code
              |
 demos/<name>/demo.c                adapter: scenes, tools, layers, charts (or the whole solver)
              |
 shared/demo.h                      the interface
        /              \
 native/viewer.c        web/js/      raylib window, or the page (WebGL2) with the module in a Web Worker
```

- Each demo is its own WebAssembly file, loaded only when opened, with fixed memory and no allocation
  after start-up.
- Each demo picks its own fixed step (from 1/3,840 s for water to 1/60 s for circles) and keeps leftover
  time between frames, so the refresh rate never changes the physics. When a frame runs over budget the
  demo slows down instead of falling behind, and the page shows the speed next to the frame rate.
- The page builds its sliders, tools, scene list, charts, equation cards and Inside view toggles from
  each demo's own JSON description, so a new demo needs no page code.
- Water draws as a smooth surface: particles are splatted into a half-resolution float texture and shaded
  into depth colour, rim and foam, with plain dots as the fallback.
- The site sends the cross-origin isolation headers, `Cross-Origin-Opener-Policy: same-origin` and
  `Cross-Origin-Embedder-Policy: require-corp`, from [`web/_headers`](web/_headers), along with a strict
  Content-Security-Policy. Isolation gives the page SharedArrayBuffer, which WebAssembly threads need.
  Everything the page loads comes from its own origin.

The full specification, with requirement IDs, is [`docs/SPEC.md`](docs/SPEC.md); what plan v2 added
and its known limits are in [`docs/PLAN-v2.md`](docs/PLAN-v2.md).

## Tests

Run on 30 December 2026; the results files are stamped with commit `38fad6f`:

| Suite | Command | Result |
|---|---|---|
| Physics tests, 11 demos and 14 builds, native and WebAssembly (Node) | `make test`, `make test-web` | 28 of 28 runs, 380 of 380 checks pass |
| Interface tests: every scene, parameter and action, seeded random input with every tool, finite frames, no allocation after start-up (natively) | `make test`, `make test-web` | 28 of 28 runs, 166,972 checks, 0 failed |
| Circles, native against WebAssembly | `make parity` | 8 of 8 state hashes equal, bit for bit |
| Fluid engine | `make -C engines/fluid test` | 17 of 17 check groups pass |
| Circle engine, plain and with address and undefined-behaviour sanitizers, plus the thread sanitizer | `engines/circles/check.sh` | 11 of 11 and 11 of 11 tests pass; thread and band tests pass under TSan |

- **Replays.** Three recorded input logs for circles (`tests/replays/`: a drag and throw, a scene change
  with spawning, gravity changes) are played back step by step. The state hash at the end must equal
  the recorded one in both builds, so WebAssembly follows the native engine bit for bit on recorded
  input too.
  `make parity` compares those hashes together with the 3,600-step hash.
- **Smoke test.** `make smoke`: headless Chrome opens every demo on a laptop and a phone viewport and
  checks for console errors, a blank canvas, the controls, charts, Inside view, share links and the
  ghost hand, with the physics in the worker and on the page.
- **Screenshot tests.** `make screenshots`: headless Chrome (SwiftShader) steps each demo a fixed number
  of times from its first scene, seed 1, and compares the canvas with the stored image in
  `tests/screenshots/` within a tolerance.

The smoke and screenshot tests are not counted in the table above.

## Speed

`make bench` (native) and `make bench-web` (WebAssembly in Node 22): the median time of one 60 Hz frame
(`demo_advance(1/60)` plus `demo_frame`) over 600 frames after 120 warm-up frames, on a Core Ultra 9 285H
(16 threads), 30 December 2026. **These were measured under heavy load**: other builds were running,
with a load average of 22 to 43, and the benchmarks were not pinned to a core. Treat them as upper
bounds, and do not read the native-against-WebAssembly ratio from them; the 95th percentiles of that run
mostly show the other jobs and are left out.

| Demo | Default scene | Native | WebAssembly | Slowest scene (natively) | Native | WebAssembly |
|---|---|---|---|---|---|---|
| Water Low | Dam break | 1.66 ms | 2.46 ms | Floating objects | 2.14 ms | 3.14 ms |
| Water Medium | Dam break | 6.37 ms | 8.75 ms | the default | | |
| Water High | Dam break | 12.9 ms | 22.3 ms | Falling drop | 15.8 ms | 22.4 ms |
| Water High, 4 threads | Dam break | 4.78 ms | 12.4 ms | Floating objects | 7.66 ms | 18.0 ms |
| Circles | Funnel and pegs | 1.39 ms | 1.60 ms | Big pile (10,000 circles) | 5.37 ms | 5.66 ms |
| Pendulums | Single pendulum | 0.006 ms | 0.12 ms | Many double pendulums | 0.67 ms | 0.60 ms |
| Ripple tank | Two slits | 1.03 ms | 0.38 ms | the default | | |
| Tearing cloth | Curtain | 0.66 ms | 0.75 ms | the default | | |
| Optics | Prism | under 0.001 ms | 0.007 ms | every scene under 0.001 ms | | |
| Destruction | Wall | 0.55 ms | 0.84 ms | the default | | |
| Quantum slits | Two slits | 5.13 ms | 4.14 ms | Free packet | 5.30 ms | 4.23 ms |
| Gravity | Galaxy collision | 3.77 ms | 3.46 ms | Plummer sphere | 5.21 ms | 4.11 ms |
| Boxes | Box pyramid | 0.019 ms | 0.36 ms | Breakable wall | 1.59 ms | 2.09 ms |
| Soft bodies | Bouncing blobs | 1.98 ms | 2.39 ms | the default | | |

Optics traces its rays again only when something changes, so a benchmark frame with no input costs
almost nothing. The page gives the physics 10 ms per frame; single-threaded water High took 22.3 ms in
WebAssembly here, so in a browser without threads it runs slower than real time, and the threaded build
(12.4 ms in the same run) is used where the page is cross-origin isolated (see [`demos/water`](demos/water)).

## Build and run

Needs GCC or Clang, Make, Node, and Emscripten 7.0.5 (the version is pinned in
[`tools/emsdk-version`](tools/emsdk-version)). The native viewer also needs the X11 and OpenGL
development packages; raylib 6.2 is fetched on first build. The browser tests need Google Chrome.

```sh
make native              # one viewer per demo in build/native/
./build/native/pendulum
make test                # interface test and physics tests, natively; results in results/
make web                 # every WebAssembly module and the site, into dist/
make test-web            # the same tests built with Emscripten and run in Node
make parity              # circles: native and WebAssembly state hashes, after both tests
make serve               # serve dist/ on localhost:8080 with the live site's headers
make bench               # time every demo natively (make bench-web: in Node)
make smoke               # headless Chrome opens every demo (after make web)
make screenshots         # compare each demo with tests/screenshots/ (after make web)
make help                # every target
```

`make screenshots-update` rewrites the stored images and `make replays-update` the replay hashes; use
them only after checking that the change is intended.

`make serve` sends the headers from `web/_headers`, cross-origin isolation included, so threaded water
works locally. Any other server must send `Cross-Origin-Opener-Policy: same-origin` and
`Cross-Origin-Embedder-Policy: require-corp` too, or the page falls back to single-threaded water.

In the viewer: Space pauses, R resets, 1 to 9 pick a scene, Tab cycles tools, the arrow keys pick and
change parameters, and the mouse drives the selected tool.

## Status

All eleven demos pass their physics and interface tests natively and in WebAssembly (30 December 2026,
table above). The site is not live yet: it will be served by Cloudflare Workers Static Assets, and the
deploy step waits for the account's secrets. The plan, what each phase built and the known limits are in
[`docs/PLAN-v2.md`](docs/PLAN-v2.md).

## Layout

<details>
<summary>Folders</summary>

| Path | What |
|---|---|
| `engines/fluid/` | SPH water engine, with its own Makefile, tests and notes |
| `engines/circles/` | Circle engine `pe`, with its own CMake, `check.sh` and notes; history kept |
| `shared/` | `demo.h` (the interface), `demo_kit.h` (fixed steps, pointer, parameters, charts), `rng.h`, `results.h` |
| `demos/<name>/` | One demo: adapter or solver, `test.c`, `demo.mk`, README with equations, tests and limits |
| `native/` | raylib viewer that draws any demo |
| `web/` | The page: HTML, CSS, ES modules, WebGL2 renderer, posters, `_headers` |
| `web/js/worker.js`, `web/js/remote.js` | The demo's module in a Web Worker, and the page's side of it |
| `tests/replays/` | Recorded circles input with the expected state hash |
| `tests/screenshots/` | Stored images for the screenshot tests |
| `tools/` | Interface test, benchmarks, site builder with content hashes, local server, hash comparison, smoke and screenshot tests |
| `results/` | Test results as JSON, read by the page |
| `docs/` | The specification and plan v2 |
| `.github/workflows/` | Build, test and deploy |

</details>

## Credits

- J. C. Martin and W. J. Moyce, *Phil. Trans. R. Soc. A* 244 (1952), for the dam-break measurements.
- [raylib](https://www.raylib.com/) by Ramon Santamaria and contributors (zlib license), fetched at
  build time for the native viewers.
- [Emscripten](https://emscripten.org/) for the WebAssembly builds.

## License

[MIT](LICENSE)

## Contact

[GitHub: TanKaizokuO](https://github.com/TanKaizokuO)
