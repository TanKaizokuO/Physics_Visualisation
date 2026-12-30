# Physics_Visualisation

Two C physics engines (SPH water, impulse-solver circles) and eleven demos (water, circles, pendulums,
ripple tank, cloth, optics, destruction, quantum slits, gravity, boxes, soft bodies), each running
natively and in the browser through one small C interface.
The full specification is `docs/SPEC.md`; requirement IDs such as `WEB-4` refer to it.

Decisions taken on 30 December 2026, which override the spec where they differ: **one repo** (this one;
the engines are plain folders under `engines/`, not submodules), **MIT license**, **Cloudflare Workers
Static Assets** for hosting.

## Layout

| Path | What | Rule |
|---|---|---|
| `engines/fluid/` | 2D weakly compressible SPH (C11, AVX2) | Has its own Makefile, tests and `CLAUDE.md` |
| `engines/circles/` | Circle physics `pe` (C11) | Has its own CMake, `check.sh` and `CLAUDE.md` |
| `shared/demo.h` | **The interface** (`DEMO_ABI` 2). Nine functions, the frame with its layers and charts, the info JSON (params, overlays, equations, autoplay) | Change it only together with every demo, `native/viewer.c`, `web/js/abi.js` and `tools/iface_test.c` |
| `shared/demo_kit.h` | Clock, fixed steps within a budget, pointer tracking, parameter table, layer and chart helpers | |
| `shared/rng.h` | Seeded PCG32 | Use it for every random number in a demo |
| `shared/results.h` | How tests record measured results | Tests only |
| `demos/<name>/` | One demo: `demo.c` (+ more `.c`), `test.c`, `demo.mk`, `README.md` | |
| `demos/{water,circles,destruction,softbody}` | On an engine: `fluid` for water, `circles` for the others | |
| `demos/{pendulum,ripple,cloth,optics,quantum,gravity,boxes}` | Own solver in the demo folder (boxes: `rb.c`) | |
| `native/viewer.c` | raylib viewer that draws any demo's layers | |
| `web/` | The site: `index.html`, `css/`, `js/`, `posters/`, `_headers` | Plain HTML, CSS and ES modules; no framework, no bundler |
| `web/js/worker.js`, `remote.js` | The demo's module in a Web Worker, and the page's side of it (`?worker=0` or `1` forces a path) | No physics here either |
| `web/_headers` | CSP, caching, and COOP/COEP cross-origin isolation (water High's threads need it) | Everything the page loads stays same-origin |
| `tests/replays/` | Recorded circles input with the expected state hash, checked by `make test` and `make test-web` | Rewrite hashes only with `make replays-update` |
| `tests/screenshots/` | Stored SwiftShader images for `make screenshots` | Rewrite only with `make screenshots-update`, after checking the change |
| `tools/` | Build helpers, interface test, wasm test runner, site builder, server, smoke and screenshot tests | |
| `results/` | One JSON file per demo and build, written by the tests | Never type a measured number by hand |
| `Makefile` | Every build command | |

Engines must not know about demos, and demos must not know about the browser (ARC-1). JavaScript
contains no physics (ARC-2). Nothing in `engines/` includes anything from `shared/`, `demos/` or `web/`.

## Commands

| Command | Does |
|---|---|
| `make native` | One viewer program per demo (and variant) in `build/native/` |
| `make web` | Every WebAssembly module plus the site, into `dist/` |
| `make test` | Interface test and physics tests for every demo, natively |
| `make test-web` | The same tests built with Emscripten and run in Node |
| `make serve` | Serves `dist/` on localhost with the headers from `web/_headers` |
| `make parity` | Compares the circles state hashes (3,600 steps and the replays) in `results/circles-native.json` and `-wasm.json`. Run it on its own after both tests: it has no prerequisites, so under `make -j` it can read old files |
| `make bench` | Times each demo natively, one build at a time; JSON in `build/bench/` (`make bench-web`: in Node) |
| `make smoke` | Headless Chrome opens every demo on a laptop and a phone viewport: no console errors, no blank canvas, screenshots in `build/shots/` |
| `make screenshots` | Headless Chrome steps each demo a fixed number of times and compares the canvas with `tests/screenshots/` within a tolerance; failures in `build/screenshots/` |
| `make screenshots-update` | Rewrites the stored images in `tests/screenshots/` |
| `make replays-update` | Replays `tests/replays/*.replay` natively and rewrites each log's hash line |
| `make shots-native` | One PNG per demo from the native viewer (`--shot FILE FRAMES [--drag]`) |

Emscripten version is pinned in `tools/emsdk-version`. Locally: `source ~/.local/emsdk/emsdk_env.sh`.

## Build conventions

**A demo's files.** Every `demos/<name>/*.c` except `test*.c` is part of the demo. `test.c` holds its
physics checks and its own `main`. Include paths: `-Ishared -Idemos/<name>` plus the engine's.

**`demos/<name>/demo.mk`** (Make syntax, included by the root Makefile; prefix every variable with the
demo name):

```make
# Comments go on their own lines: in Make, a comment after a value leaves trailing spaces in it.
# Engine: fluid, circles or none.
DEMOS += water
water_ENGINE := fluid
# Sources outside demos/water, e.g. engines/circles/demo/scenes.c
water_EXTRA_SRC :=
# Extra flags for the demo's own files, both builds
water_CFLAGS :=
# Optional: one build of everything per variant; flags apply to the engine, the demo and its tests
water_VARIANTS := low medium high
water_VARIANT_FLAGS_low := -DFLUID_LEVEL=0
water_VARIANT_FLAGS_medium := -DFLUID_LEVEL=1
water_VARIANT_FLAGS_high := -DFLUID_LEVEL=2
# Optional: extra WebAssembly link flags for one variant (water-high-mt uses -pthread -sPTHREAD_POOL_SIZE=3)
water_VARIANT_LDFLAGS_WEB_high-mt := -pthread -sPTHREAD_POOL_SIZE=3
# Fixed WebAssembly memory in MB (MEM-1); must hold the whole state
water_MEMORY_MB := 32
```

**`engines/<e>/engine.mk`** (paths relative to the repo root):

```make
# Physics only, never main.c or render.c
fluid_SRC := engines/fluid/src/pool.c ...
fluid_INC := -Iengines/fluid/src
fluid_CFLAGS :=
fluid_CFLAGS_NATIVE := -march=native
fluid_CFLAGS_WEB := -msimd128 -mavx2 -mfma -DFLUID_NO_THREADS
fluid_LDLIBS_NATIVE := -lm -lpthread
```

The root Makefile wraps every value from these files in `$(strip ...)`.

**Outputs.** Native: `build/native/<demo>[-<variant>]` (viewer) and `build/native/test-<demo>[-<variant>]`.
Web: `dist/demos/<demo>[-<variant>].mjs` and `.wasm`, plus test builds in `build/web/`.

**WebAssembly modules** are Emscripten ES modules built with
`-sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createDemo -sENVIRONMENT=web,worker,node
-sALLOW_MEMORY_GROWTH=0 -sINITIAL_MEMORY=<MB> -sSTACK_SIZE=262144 -sFILESYSTEM=0 -sDYNAMIC_EXECUTION=0
-sEXPORTED_FUNCTIONS=_demo_abi,_demo_info,_demo_init,_demo_advance,_demo_pointer,_demo_set_param,_demo_get_param,_demo_action,_demo_frame
-sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAP32,HEAPF32,UTF8ToString`. The page imports the `.mjs`, calls
`await createDemo({ locateFile: () => wasmUrl })`, then uses `module._demo_*` and `module.HEAPF32`.
Memory never grows, so typed-array views stay valid.

**The site manifest** is `web/js/manifest.js`. It lists every demo, its variants and the module path
`demos/<demo>[-<variant>].mjs`. `tools/build_site.mjs` copies `web/` into `dist/`, adds a content hash to
the name of every script and module, and rewrites the references.

## Rules that are easy to break

- No allocation after `demo_init`; keep all state in static storage (MEM-2).
- Never `-ffast-math`. The circle engine must repeat bit for bit; build it with `-ffp-contract=off` and
  never with relaxed SIMD (BLD-3, BLD-4).
- Warnings are errors in `demos/`, `shared/`, `native/` and `tools/` (BLD-6).
- Each demo picks its own fixed step and uses `demo_kit_advance`, which caps a call at 1/30 s and drops
  time beyond the budget (TIME-1..3). Demos with steps of 1/60 s or longer blend positions (TIME-4).
- `demo_set_param` must clamp, ignore non-finite values and unknown ids, and work before `demo_init`.
- Pack only live items into layers (IF-3). Scene-changing tools run once per `demo_advance` (IF-2).
- Tests check physics against references with the tolerances in the spec. Never loosen a tolerance to
  make a test pass; if a correct method cannot meet one, change it in the spec and say why.
