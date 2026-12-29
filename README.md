<div align="center">

# Physics Engines Demo

**Real physics simulations in C11, running natively and live in the browser through one small interface**

Two engines · seven demos · one C interface · WebAssembly + WebGL2 · MIT

[Demos](#demos) · [How it works](#how-it-works) · [Build and run](#build-and-run) · [Status](#status) · [Layout](#layout) · [License](#license)

![C11](https://img.shields.io/badge/C11-00599C?style=flat-square&logo=c&logoColor=white)
![WebAssembly](https://img.shields.io/badge/WebAssembly-654FF0?style=flat-square&logo=webassembly&logoColor=white)
![WebGL2](https://img.shields.io/badge/WebGL2-990000?style=flat-square&logo=webgl&logoColor=white)
![Emscripten](https://img.shields.io/badge/Emscripten-7.0.5-4B32C3?style=flat-square)
![raylib](https://img.shields.io/badge/raylib-6.2-black?style=flat-square)
![Cloudflare Workers](https://img.shields.io/badge/Cloudflare_Workers-F38020?style=flat-square&logo=cloudflare&logoColor=white)

</div>

Each demo is a small C program written against one interface, [`shared/demo.h`](shared/demo.h): nine
functions that load a scene, step it with a fixed time step, take pointer input, and return what to draw
as a list of layers (points, lines, a field or triangles). The same C code builds into a native raylib
viewer and into a WebAssembly module that a plain HTML page draws with WebGL2. JavaScript holds no physics.
Every demo has tests that compare it with a known physical result, and the page shows the measured
number from the test output, never a hand-typed one.

## Demos

| Demo | Physics | Check against |
|---|---|---|
| [Water](demos/water) | 2D weakly compressible SPH, AVX2, three quality levels | Martin & Moyce (1952) dam-break front |
| [Circles](demos/circles) | Impulse solver, 4 substeps, ropes, springs, belts, attractors, bit-for-bit repeatable | Momentum, free fall, pile overlap, native-against-web state hash |
| [Pendulums](demos/pendulum) | Double pendulum, RK4 in double precision, hundreds of copies | Energy drift, exact large-swing period, normal modes |
| [Ripple tank](demos/ripple) | 2D wave equation on a 512 × 288 grid, absorbing edges | Two-slit band positions from the exact path difference |
| [Cloth](demos/cloth) | XPBD sheet that tears | Catenary, tension, breaking load |
| [Optics](demos/optics) | Exact 2D ray tracing, Fresnel splitting, dispersion | Snell, critical angle, prism minimum deviation, lensmaker |
| [Destruction](demos/destruction) | Bonded circles on the circle engine | Tower stability, pull-apart load, momentum |

The two engines live in their own folders, each with its own build, tests and notes:

- [`engines/fluid`](engines/fluid): the SPH engine. Its dam front matched Martin & Moyce to 2.6% on average
  at 0.04 m spacing, with time aligned as in their paper (measured natively before this repo existed).
- [`engines/circles`](engines/circles): the circle engine `pe`. A typical step of 10,000 settled circles took
  1.83 ms on one core of a Core Ultra 9 285H (measured natively on 30 December 2026).

## How it works

```
 engines/fluid, engines/circles     physics only; no drawing, no browser code
              |
 demos/<name>/demo.c                adapter: scenes, tools, layers (or the whole solver)
              |
 shared/demo.h                      the interface
        /              \
 native/viewer.c        web/js/      raylib window, or the page and WebGL2
```

- Each demo is its own WebAssembly file, loaded only when opened, with fixed memory and no allocation
  after start-up.
- Each demo picks its own fixed step (from 1/3,840 s for water to 1/60 s for circles) and keeps leftover
  time between frames, so the refresh rate never changes the physics. When a frame runs over budget the
  demo slows down instead of falling behind, and the page shows the speed next to the frame rate.
- The page builds its sliders, tools and scene list from each demo's own JSON description, so a new demo
  needs no page code.
- Water draws as a smooth surface: particles are splatted into a half-resolution float texture and shaded
  into depth colour, rim and foam, with plain dots as the fallback.

The full specification, with requirement IDs, is [`docs/SPEC.md`](docs/SPEC.md).

## Build and run

Needs GCC or Clang, Make, Node, and Emscripten 7.0.5 (the version is pinned in
[`tools/emsdk-version`](tools/emsdk-version)). The native viewer also needs the X11 and OpenGL
development packages; raylib 6.2 is fetched on first build.

```sh
make native            # one viewer per demo in build/native/
./build/native/pendulum
make test              # interface test and physics tests, natively; results in results/
make web               # every WebAssembly module and the site, into dist/
make test-web          # the same tests built with Emscripten and run in Node
make serve             # serve dist/ on localhost:8080 with the live site's headers
make help              # every target
```

In the viewer: Space pauses, R resets, 1 to 9 pick a scene, Tab cycles tools, the arrow keys pick and
change parameters, and the mouse drives the selected tool.

## Status

All the code for every phase of the spec was written on the night of 30 December 2026 and compiles with
GCC, Clang and Emscripten 7.0.5. **None of it has been run yet**: the tests, the page and the speed
targets are checked next. The site is not live yet; it will be served by Cloudflare Workers Static Assets.

## Layout

<details>
<summary>Folders</summary>

| Path | What |
|---|---|
| `engines/fluid/` | SPH water engine, with its own Makefile, tests and notes |
| `engines/circles/` | Circle engine `pe`, with its own CMake, `check.sh` and notes; history kept |
| `shared/` | `demo.h` (the interface), `demo_kit.h` (fixed steps, pointer, parameters), `rng.h`, `results.h` |
| `demos/<name>/` | One demo: adapter or solver, `test.c`, `demo.mk`, README with equations and limits |
| `native/` | raylib viewer that draws any demo |
| `web/` | The page: HTML, CSS, ES modules, WebGL2 renderer, posters, `_headers` |
| `tools/` | Interface test, benchmarks, site builder with content hashes, local server, hash comparison |
| `results/` | Test results as JSON, read by the page |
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
