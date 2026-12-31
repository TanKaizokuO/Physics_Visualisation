<div align="center">

<picture>
  <source media="(prefers-color-scheme: light)" srcset="docs/screenshots/water-hero-light.webp">
  <img src="docs/screenshots/water-hero.webp" alt="Physics Visualisation site: the water demo's dam break folding into a breaking wave, with its controls below and a small live chart and the measured error above" width="100%">
</picture>

# Physics Visualisation

**Real physics in C11, running natively and live in the browser, every demo checked against a known result.**

2 engines · 11 demos · 14 builds · 380 of 380 physics checks passing, natively and in WebAssembly

[Demos](#demos) · [Look around](#look-around) · [Run it](#run-it) · [Tests](#tests) · [How it works](#how-it-works) · [Deploy](#deploy-to-cloudflare) · [Credits](#credits) · [License](#license)

![C11](https://img.shields.io/badge/C11-00599C?style=flat-square&logo=c&logoColor=white)
![WebAssembly](https://img.shields.io/badge/WebAssembly-654FF0?style=flat-square&logo=webassembly&logoColor=white)
![WebGL2](https://img.shields.io/badge/WebGL2-990000?style=flat-square&logo=webgl&logoColor=white)
![Emscripten 7.0.5](https://img.shields.io/badge/Emscripten-7.0.5-4B32C3?style=flat-square)
![raylib 6.2](https://img.shields.io/badge/raylib-6.2-black?style=flat-square)
![Node 22](https://img.shields.io/badge/Node-22-5FA04E?style=flat-square&logo=nodedotjs&logoColor=white)
![Cloudflare Workers](https://img.shields.io/badge/Cloudflare_Workers-F38020?style=flat-square&logo=cloudflare&logoColor=white)
[![CI](https://img.shields.io/github/actions/workflow/status/TanKaizokuO/Physics_Visualisation/ci.yml?branch=main&style=flat-square&label=CI)](https://github.com/TanKaizokuO/Physics_Visualisation/actions/workflows/ci.yml)
[![MIT](https://img.shields.io/badge/License-MIT-blue?style=flat-square)](LICENSE)

</div>

Each demo is a small C program written against one interface, [`shared/demo.h`](shared/demo.h): nine functions
that load a scene, step it with a fixed time step, take pointer input, and return what to draw as layers plus up
to four live charts. The same C code builds into a native raylib viewer and into a WebAssembly module that a
plain HTML page draws with WebGL2. JavaScript holds no physics. Every demo has tests that compare it with a
known physical result, and the page shows the number the test measured, never a typed one. The live site shows 10 of the demos.

## Demos

Pick a card to read that demo's notes: its equations, its checks and tolerances, and its limits.

<div align="center">

<a href="demos/water/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/water-dark.svg"><img src="docs/cards/water-light.svg" width="264" alt="Water: Dam front mean error 2.57–2.98%. 2D SPH water to push, pour and wall in, at three quality levels."></picture></a>
<a href="demos/circles/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/circles-dark.svg"><img src="docs/cards/circles-light.svg" width="264" alt="Circles: 1.92 mm worst overlap, 10k pile. Impulse solver with ropes, springs and motors, bit-for-bit repeatable."></picture></a>
<a href="demos/pendulum/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/pendulum-dark.svg"><img src="docs/cards/pendulum-light.svg" width="264" alt="Pendulums: Energy drift 6.2 × 10⁻⁷ % in 60 s. Double pendulums in RK4, hundreds of copies drifting into chaos."></picture></a>
<a href="demos/ripple/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/ripple-dark.svg"><img src="docs/cards/ripple-light.svg" width="264" alt="Ripple tank: Bright band within 3.2% of exact. Wave equation on a 512 × 288 grid, two slits and absorbing edges."></picture></a>
<a href="demos/optics/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/optics-dark.svg"><img src="docs/cards/optics-light.svg" width="264" alt="Optics: Prism deviation off by 7 × 10⁻¹⁵°. Exact 2D ray tracing with Fresnel splitting and dispersion."></picture></a>
<a href="demos/cloth/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/cloth-dark.svg"><img src="docs/cards/cloth-light.svg" width="264" alt="Tearing cloth: Catenary gap 0.085% of the span. An XPBD sheet that stretches, sags and tears where you pull."></picture></a>
<a href="demos/destruction/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/destruction-dark.svg"><img src="docs/cards/destruction-light.svg" width="264" alt="Destruction: Breaks at 436 N, 433 N predicted. Walls of bonded circles that crack under a wrecking ball."></picture></a>
<a href="demos/quantum/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/quantum-dark.svg"><img src="docs/cards/quantum-light.svg" width="264" alt="Quantum slits: Bright bands within 2.1% of exact. Schrödinger equation, split-step Fourier on a 256 × 256 grid."></picture></a>
<a href="demos/gravity/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/gravity-dark.svg"><img src="docs/cards/gravity-light.svg" width="264" alt="Gravity: Energy error 0.0050%, 6,144 stars. Barnes-Hut N-body: colliding galaxies and a star cluster."></picture></a>
<a href="demos/boxes/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/boxes-dark.svg"><img src="docs/cards/boxes-light.svg" width="264" alt="Boxes: Slope slide within 3 × 10⁻¹⁴ of exact. Rigid polygons that stack, slide, break joints and slice in two."></picture></a>
<a href="demos/softbody/README.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/cards/softbody-dark.svg"><img src="docs/cards/softbody-light.svg" width="264" alt="Soft bodies: P·A within 0.14% of nRT. Rings of circles on springs, filled with an ideal gas."></picture></a>

</div>

<details>
<summary><b>Headline numbers and what each demo is checked against</b></summary>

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
| [Boxes](demos/boxes) | Rigid convex polygons: contact manifolds, friction, stacking, breakable joints, cutting | SPEC stages D1 to D5 | Box sliding just above its friction threshold: acceleration equals g (sin θ − μ cos θ) to 3 × 10⁻¹⁴, relative (limit 5%) |
| [Soft bodies](demos/softbody) | Rings of circles on springs filled with an ideal gas, on the circle engine | Pressure-volume law, momentum, equilibrium shape | Slow squeeze: measured P·A within 0.14% of nRT (limit 2%) |

Headlines are from `results/*.json` (commit `38fad6f`, 30 December 2026). The native and WebAssembly builds give
the same value to the digits shown unless the table says otherwise; water's threaded High gives exactly High's
values.

</details>

The two engines live in their own folders, each with its own build, tests and notes:
[`engines/fluid`](engines/fluid) (SPH, used by water) and [`engines/circles`](engines/circles) (the circle
engine `pe`, used by circles, destruction and soft bodies; its runs repeat bit for bit, natively and in
WebAssembly). The other seven demos carry their own solvers in their folders.

## Look around

The site has a light and a dark theme. The simulation stage stays dark in both.

### Live proof

Each demo draws up to four charts of what it measures against the reference while it runs. One small chart stays
in view; **All charts** opens the rest under the canvas, with cards of the governing equations and live values. Here the quantum screen's detections follow the
two-slit far-field pattern.

<picture>
  <source media="(prefers-color-scheme: light)" srcset="docs/screenshots/quantum-proof-light.webp">
  <img src="docs/screenshots/quantum-proof.webp" alt="Live proof panel of the quantum demo: a chart of detected electrons per screen height over the dashed Fraunhofer far-field curve, and equation cards with live values" width="100%">
</picture>

### Demos in action

<table>
<tr>
<td width="50%" valign="top">
<img src="docs/screenshots/gravity.webp" alt="Two spiral galaxies of blue-white stars merging in the middle of the canvas">
<br><b>Gravity</b><br>
Two galaxies of 6,144 stars in all collide on a Barnes-Hut tree.
</td>
<td width="50%" valign="top">
<img src="docs/screenshots/optics.webp" alt="A ray of white light entering a glass prism and leaving as a rainbow fan">
<br><b>Optics</b><br>
White light splits in a prism; drag the light or the glass.
</td>
</tr>
<tr>
<td width="50%" valign="top">
<img src="docs/screenshots/ripple.webp" alt="Plane waves passing through two slits and spreading as interfering circular wavefronts">
<br><b>Ripple tank</b><br>
Plane waves pass two slits and interfere; tap to make a drop.
</td>
<td width="50%" valign="top">
<img src="docs/screenshots/cloth.webp" alt="A green thread sheet torn open in the middle after a hard pull">
<br><b>Tearing cloth</b><br>
Yank the sheet: a thread breaks once the force it carries passes its strength.
</td>
</tr>
<tr>
<td width="50%" valign="top">
<img src="docs/screenshots/quantum.webp" alt="A wave packet's probability density in orange beyond two slits, with electron hits building bands on the screen at the right">
<br><b>Quantum slits</b><br>
The wave function crosses two slits; the screen catches electrons dot by dot.
</td>
<td width="50%" valign="top">
<img src="docs/screenshots/circles.webp" alt="Thousands of coloured circles pouring from a funnel through rows of pegs">
<br><b>Circles</b><br>
Thousands of circles pour through a funnel and a field of pegs.
</td>
</tr>
</table>

<details>
<summary><b>Everything else on the page</b></summary>

- **Inside view.** Toggles that draw what the solver does: water's neighbour grid, the circle solver's contact
  groups, velocity and force arrows, and so on.
- **Autoplay.** When nobody touches the page, a ghost hand plays the demo's own pointer keyframes; any input
  stops it at once. It never runs under `prefers-reduced-motion`.
- **Share links.** Scene, seed, quality level and changed settings go in the address, for example
  `#water?scene=1&p2=12`.
- **Bit-for-bit badge.** In circles' first scene, untouched, the page compares the browser's live state hash
  after 3,600 steps with the one the native test recorded, and says whether they match.
- **Tilt to pour.** On a phone or tablet, tilting the device turns gravity (water's tilt, the circles' gravity
  direction). Off by default; iOS asks for permission.
- **Sound.** Optional clicks driven by the Impacts metric of circles, boxes and destruction. Off by default.
- **Web Worker.** The demo's WebAssembly module runs in a module worker, so a slow step never holds up drawing
  or input. Without module workers, or if the worker does not start, the page runs the module itself;
  `?worker=0` and `?worker=1` force either path.
- **Threaded water.** `water-high-mt` runs the fluid engine's thread pool on WebAssembly threads (three pthreads
  plus the caller). The page uses it only when it is cross-origin isolated and the browser reports at least 4
  cores; otherwise High is single-threaded.
- **Automatic quality.** If water cannot keep real time for two seconds in a row it drops one level and says so;
  it never overrides a level you picked.

</details>

## Run it

### What you need

| Tool | Version | Needed for |
|---|---|---|
| GCC or Clang | C11 (tested with GCC 13.3) | `make native`, `make test` |
| GNU Make | 4.3 or newer | every command |
| Git | any | cloning, and fetching raylib |
| Node.js | 22 | building the site, `make serve`, WebAssembly tests, browser tests |
| Emscripten | 7.0.5, pinned in [`tools/emsdk-version`](tools/emsdk-version) | `make web`, `make test-web` |
| X11 and OpenGL development packages | | the native viewer; raylib 6.2 itself is cloned and built by [`tools/fetch_raylib.sh`](tools/fetch_raylib.sh) on the first `make native` |
| Google Chrome | any recent | only `make smoke` and `make screenshots` |

On Ubuntu or Debian, the compiler, Make, Git and raylib's packages (the same list CI installs):

```sh
sudo apt-get install -y build-essential git \
  libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev
```

Node 22 from [nodejs.org](https://nodejs.org/) or `nvm install 22`. Then Emscripten, once, with emsdk:

```sh
git clone https://github.com/emscripten-core/emsdk.git ~/.local/emsdk
~/.local/emsdk/emsdk install 7.0.5
~/.local/emsdk/emsdk activate 7.0.5
```

In each new shell, before `make web` or `make test-web`, run `source ~/.local/emsdk/emsdk_env.sh`. The build
warns if `emcc` is not the pinned version.

### In the browser

```sh
git clone https://github.com/TanKaizokuO/Physics_Visualisation.git
cd Physics_Visualisation
source ~/.local/emsdk/emsdk_env.sh
make -j"$(nproc)" web     # every WebAssembly module and the site, into dist/
make serve                # http://127.0.0.1:8080/
```

Open **http://127.0.0.1:8080/** and the water demo starts; pick another under Demos. `make serve PORT=8091` uses
another port. `make serve` sends the headers from [`web/_headers`](web/_headers), cross-origin isolation
included, so threaded water works locally. Any other server must also send
`Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp`, or the page falls
back to single-threaded water.

### The native viewer

```sh
make -j"$(nproc)" native  # first run clones and builds raylib 6.2 into build/_deps/
./build/native/pendulum   # or: make run-pendulum
```

There is one viewer per build in `build/native/`: `water-low`, `water-medium`, `water-high`, `water-high-mt`,
`circles`, `pendulum`, `ripple`, `cloth`, `optics`, `destruction`, `quantum`, `gravity`, `boxes` and
`softbody`. Options: `--scene INDEX`, `--seed N`, `--paused`, and `--shot FILE FRAMES [--drag]` to save one
frame as a PNG.

<table>
<tr>
<td width="50%" valign="top">
<img src="docs/screenshots/native-pendulum.webp" alt="The native raylib viewer: a pendulum with a glowing trail, its parameter list at the top left and two charts at the bottom right">
<br><b>Native viewer</b><br>
The same pendulum code in a raylib window, with its parameters and charts.
</td>
<td width="50%" valign="top">

| Key | Does |
|---|---|
| <kbd>Space</kbd> | pause |
| <kbd>.</kbd> | one step, while paused |
| <kbd>R</kbd> | reset the scene |
| <kbd>1</kbd> to <kbd>9</kbd> | pick a scene |
| <kbd>Tab</kbd>, <kbd>Shift</kbd> <kbd>Tab</kbd> | next or previous tool |
| <kbd>F1</kbd> to <kbd>F8</kbd> | the demo's actions |
| <kbd>↑</kbd> <kbd>↓</kbd> | pick a parameter |
| <kbd>←</kbd> <kbd>→</kbd> | change it (<kbd>Shift</kbd>: ten steps) |
| <kbd>H</kbd> | hide the text |
| Mouse | left button drives the tool |

</td>
</tr>
</table>

### Test commands

| Command | Does | Needs |
|---|---|---|
| `make test` | Interface test and physics tests for every build, natively; results in `results/*-native.json` | compiler |
| `make test-web` | The same tests built with Emscripten and run in Node; `results/*-wasm.json` | emsdk |
| `make parity` | Circles: native and WebAssembly state hashes (3,600 steps and the replays) must match. Run it on its own after both tests | both results |
| `make smoke` | Headless Chrome opens every demo on a laptop and a phone viewport: no console errors, no blank canvas, every tool, scene and action | `make web`, Chrome |
| `make screenshots` | Headless Chrome steps each demo a fixed number of times and compares the canvas with `tests/screenshots/` | `make web`, Chrome |
| `make -C engines/fluid test` | Fluid engine tests | compiler |
| `cd engines/circles && sh check.sh` | Circle engine tests, plain and with sanitizers | CMake, Ninja |
| `make bench` | Times every demo natively (`make bench-web`: in Node) | |
| `make help` | Every target, including per-build ones such as `make test-water-high` | |

`make screenshots-update` rewrites the stored images and `make replays-update` the replay hashes; use them only
after checking that the change is intended.

## Tests

Run on 30 December 2026; the results files are stamped with commit `38fad6f`:

| Suite | Command | Result |
|---|---|---|
| Physics tests, 11 demos and 14 builds, native and WebAssembly (Node) | `make test`, `make test-web` | 28 of 28 runs, 380 of 380 checks pass |
| Interface tests: every scene, parameter and action, seeded random input with every tool, finite frames, no allocation after start-up | `make test`, `make test-web` | 28 of 28 runs, 166,972 checks, 0 failed |
| Circles, native against WebAssembly | `make parity` | 8 of 8 state hashes equal, bit for bit |
| Fluid engine | `make -C engines/fluid test` | 17 of 17 check groups pass |
| Circle engine, plain and with address and undefined-behaviour sanitizers, plus the thread sanitizer | `engines/circles/check.sh` | 11 of 11 and 11 of 11 tests pass; thread and band tests pass under TSan |

- **Replays.** Three recorded input logs for circles (`tests/replays/`: a drag and throw, a scene change with
  spawning, gravity changes) are played back step by step. The state hash at the end must equal the recorded
  one in both builds, so WebAssembly follows the native engine bit for bit on recorded input too.
- **Smoke and screenshot tests** run in CI on every push, in headless Chrome with software WebGL 2
  (SwiftShader). They are not counted in the table above.

<details>
<summary><b>Speed: one 60 Hz frame per demo, native and WebAssembly</b></summary>

`make bench` (native) and `make bench-web` (WebAssembly in Node 22): the median time of one 60 Hz frame
(`demo_advance(1/60)` plus `demo_frame`) over 600 frames after 120 warm-up frames, on a Core Ultra 9 285H
(16 threads), 30 December 2026. **These were measured under heavy load**: other builds were running, with a load
average of 22 to 43, and the benchmarks were not pinned to a core. Treat them as upper bounds, and do not read
the native-against-WebAssembly ratio from them.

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

Optics traces its rays again only when something changes, so a benchmark frame with no input costs almost
nothing. The page gives the physics 10 ms per frame; single-threaded water High took 22.3 ms in WebAssembly
here, so in a browser without threads it runs slower than real time, and the threaded build (12.4 ms in the same
run) is used where the page is cross-origin isolated (see [`demos/water`](demos/water)).

</details>

## How it works

```text
engines/fluid, engines/circles   physics only, no drawing or browser
             |
demos/<name>/demo.c              adapter: scenes, tools, layers, charts
             |                   (or the whole solver)
shared/demo.h                    the interface
       /            \
native/viewer.c    web/js/       a raylib window, or the WebGL2 page
                                 with the module in a Web Worker
```

- Each demo is its own WebAssembly file, loaded only when opened, with fixed memory and no allocation after
  start-up.
- Each demo picks its own fixed step (from 1/3,840 s for water to 1/60 s for circles) and keeps leftover time
  between frames, so the refresh rate never changes the physics. When a frame runs over budget the demo slows
  down instead of falling behind, and the page shows the speed next to the frame rate.
- The page builds its sliders, tools, scene list, charts, equation cards and Inside view toggles from each
  demo's own JSON description, so a new demo needs no page code.
- Water draws as a smooth surface: particles are splatted into a half-resolution float texture and shaded into
  depth colour, rim and foam, with plain dots as the fallback.
- The site sends `Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp`
  from [`web/_headers`](web/_headers), with a strict Content-Security-Policy. Isolation gives the page
  SharedArrayBuffer, which WebAssembly threads need. Everything the page loads comes from its own origin.

The full specification, with requirement IDs, is [`docs/SPEC.md`](docs/SPEC.md); what plan v2 added and its
known limits are in [`docs/PLAN-v2.md`](docs/PLAN-v2.md).

## Deploy to Cloudflare

The site is built for Cloudflare Workers Static Assets: [`wrangler.jsonc`](wrangler.jsonc) describes an
assets-only Worker, `physics-engines-demo`, that serves `dist/` with the rules in `dist/_headers` and a
`workers.dev` address. It is not live yet, because the repository has no Cloudflare secrets.

To turn it on, add two repository secrets (Settings → Secrets and variables → Actions, or `gh secret set`):

| Secret | Value |
|---|---|
| `CLOUDFLARE_API_TOKEN` | A Cloudflare API token that may edit Workers (the "Edit Cloudflare Workers" template) |
| `CLOUDFLARE_ACCOUNT_ID` | The account ID from the Cloudflare dashboard |

What [CI](.github/workflows/ci.yml) does on every push and pull request:

1. **Engine tests**: `engines/circles/check.sh` (with sanitizers) and `make -C engines/fluid test`.
2. **Build and test**: native tests, native viewers, the WebAssembly tests in Node, `make parity` (reported, not
   blocking), `make web` with size budgets, `make screenshots` and `make smoke` in headless Chrome. The site,
   results and screenshots are uploaded as artifacts.
3. **Deploy**, only after both jobs pass: a push to `main` runs `wrangler deploy` (wrangler 4) and goes live; a
   pull request uploads a preview version with `wrangler versions upload`. The link goes in the job summary.
   Without the two secrets this job skips with a notice, so forks build cleanly.

## Project layout

<details>
<summary><b>Folders</b></summary>

```text
engines/fluid/      SPH water engine: own Makefile, tests and notes
engines/circles/    circle engine pe: own CMake, check.sh and notes
shared/             demo.h (the interface), demo_kit.h, rng.h, results.h
demos/<name>/       one demo: solver or adapter, test.c, demo.mk, README
native/viewer.c     raylib viewer that draws any demo
web/                the page: HTML, CSS, ES modules, WebGL2, _headers
web/js/worker.js    the module in a Web Worker (remote.js: the page side)
tests/replays/      recorded circles input with the expected state hash
tests/screenshots/  stored images for the screenshot tests
tools/              interface test, benchmarks, site builder, server,
                    smoke and screenshot tests
results/            test results as JSON, read by the page
docs/               the spec, plan v2, and the README's cards and pictures
.github/workflows/  build, test and deploy
wrangler.jsonc      Cloudflare Workers Static Assets
```

</details>

## Credits

- J. C. Martin and W. J. Moyce, *Phil. Trans. R. Soc. A* 244 (1952), for the dam-break measurements.
- [raylib](https://www.raylib.com/) by Ramon Santamaria and contributors (zlib license), fetched at build time
  for the native viewers.
- [Emscripten](https://emscripten.org/) for the WebAssembly builds.

## License

The code is under the [MIT License](LICENSE). raylib is not part of this repository: `tools/fetch_raylib.sh`
downloads it at build time under its own zlib license.

## Contact

Found a mistake? [Open an issue](https://github.com/TanKaizokuO/Physics_Visualisation/issues) or write to
[tanishqbhattacharjee22@gmail.com](mailto:tanishqbhattacharjee22@gmail.com).
