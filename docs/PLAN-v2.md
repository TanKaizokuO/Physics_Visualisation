# Plan v2: test, then improve (started 30 December 2026, morning)

Owner's decisions: build **everything** in the improvement list; **Opus agents only**; commit by feature and
**push to main once tests pass** (CI then runs on GitHub). Cloudflare deploy is not possible yet (no secrets).
If a usage limit stops work, resume automatically after it resets; never ask to continue.

Running programs is allowed now (tests, viewers, headless Chrome). Each agent owns its paths; the lead commits.
Every agent reports: what it changed, the exact commands it ran and their results (pass/fail counts), what is
still failing, and changes needed outside its paths. Never loosen a tolerance just to pass (CLAUDE.md).

## Phase A: make what exists pass (4 agents in parallel)

| Agent | Paths | Runs |
|---|---|---|
| A1 water | engines/fluid, demos/water | `make -C engines/fluid test`; `make test-water-{low,medium,high}`, the matching `iface` and `test-web-*` targets |
| A2 circles | engines/circles (all), demos/circles, demos/destruction | `engines/circles/check.sh`; circles and destruction native + web tests and iface; `make parity` |
| A3 standalone | demos/pendulum, demos/ripple, demos/optics, demos/cloth | their native + web tests and iface |
| A4 page | web/, tools/, native/, Makefile, .github | `make web`, then a headless-Chrome smoke test of every demo (loads, canvas not blank, no console errors; screenshots to build/shots/), the native viewers start and draw (one `--shot`-style frame if added) |

Results JSON written by the tests go in `results/` and are committed (the page shows them).

## Phase B0: interface v2 (one agent, after phase A)

Bump DEMO_ABI to 2 and add, in one change across shared/demo.h, every demo, native/viewer.c, web/js/abi.js
and tools/iface_test.c:
- **Charts** in the frame: up to 4 small charts, each with a title, axis labels and up to 2 series of
  (x, y) points (measured and reference), so the page can draw live proof graphs.
- **Overlays**: params with `"overlay": true` in demo_info are shown as "Inside view" toggles.
- **Equations**: demo_info `"equations": [{"tex": "...", "metrics": [ids]}]`, plain-text/Unicode, with live
  values taken from metrics.
- **Autoplay script**: demo_info `"autoplay": [{"t":0,"x":..,"y":..,"b":1}, ...]` pointer keyframes in world
  units, played by the page when idle.
- **Hash metrics** for circles: the state hash as two 16-bit halves in metrics (floats are exact to 2^24).

## Phase B1: features (agents in parallel, after B0)

| Agent | Builds |
|---|---|
| B1 proof | Live proof graphs and equation cards and inside-view overlays for water, circles, pendulum, ripple, cloth, optics, destruction (dam front vs Martin & Moyce points; energy drift; band intensity vs exact; catenary; prism deviation; ...) |
| B2 page | Draws charts, equation cards, overlay toggles; idle autoplay with a ghost hand; tilt-to-pour (DeviceOrientation, with the iOS permission prompt) mapped to gravity params; share links (scene, seed, params in the URL hash); circles bit-for-bit badge (live hash vs results/circles-native.json); optional sound (WebAudio, off by default, driven by metrics) |
| B3 worker | Physics in a Web Worker (module + wasm in the worker; frames transferred or in SharedArrayBuffer when cross-origin isolated) with a main-thread fallback |
| B4 threads | Water High with wasm threads: fluid pool on pthreads under Emscripten, a `water-high-mt` variant, COOP/COEP headers in web/_headers, the page picks it only when `crossOriginIsolated` |
| B5 quantum | New demo `demos/quantum`: 2D Schrodinger split-step Fourier, wave packet through two slits, measurement builds the pattern dot by dot; checks: norm conservation, free-packet spreading vs exact, fringe spacing vs exact path difference, energy |
| B6 gravity | New demo `demos/gravity`: Barnes-Hut N-body (galaxy collision, Plummer sphere); checks: energy and momentum, two-body orbit vs Kepler, force error vs direct sum |
| B7 boxes | New demo `demos/boxes`: rigid boxes with friction and stacking, stages D1-D5 of SPEC 10.5; checks as listed there |
| B8 softbody | New demo `demos/softbody`: pressure soft bodies on the circle engine's springs; checks: ideal-gas pressure-volume, momentum |
| B9 tests | Screenshot tests in CI (headless Chrome, compare against stored images with a tolerance) and recorded-input replay tests for circles (input log + expected hash) |

Each new demo: demo.c, test.c, demo.mk, README, a poster SVG, and an entry in web/js/manifest.js (the
page agent owns the manifest; new-demo agents send the entry in their report).

## Phase C: integrate and ship

Full `make test test-web web`, headless smoke test, fix, README update (true numbers from results/),
commit by feature, push to main, check CI on GitHub.

## B0 result (done): interface v2 as built

- DemoFrame 692 bytes on wasm32: metrics[16] at 32, layers[8] at 96, chart_count at 512, charts[4] at 516.
  DemoChart 44 bytes (kind DEMO_CHART_LINE, info = index into JSON "charts", series_count, x0 y0 x1 y1 with
  x1 <= x0 meaning fit to data, series[2] of {count, data -> x,y pairs}), up to 4096 points per series.
- JSON: "charts":[{"title","x","y","series":[names]}], "equations":[{"text","metrics":[ids]}],
  "autoplay":{"loop_s","keys":[{"t","x","y","b"}]}, params may have "overlay":true (toggles only).
- Hash convention: metrics with unit "hash" are 16-bit pieces, least significant first.
- Helpers in shared/demo_kit.h: demo_kit_chart, demo_kit_chart_series, DemoKitTrace (SCROLL or THIN).
  Chart data must not depend on wall-clock time (the interface test compares first frames).
- web/js/runtime.js still drops the new info keys; the page agent (B2) adds them.

## Waves (to avoid two agents editing the same files)

- Wave 1: B1a proof (water, circles, destruction, cloth), B1b proof (pendulum, ripple, optics), B2 page,
  B5 quantum, B6 gravity, B7 boxes, B8 softbody.
- Wave 2, after wave 1 and the CI fix: B3 worker, B4 water threads, B9 screenshot and replay tests.
