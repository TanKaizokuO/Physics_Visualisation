# Physics Lab: specification

Two C physics engines, plus new demos, running live on one public website.

| | |
|---|---|
| Status | Draft 2, 30 December 2026. Code for every phase written on the night of 30 December, then run, fixed and extended the same day under `docs/PLAN-v2.md` (interface v2, four more demos, worker, threads, browser tests). Where this spec and the plan differ, the plan and `CLAUDE.md` describe what was built. |
| Based on | The six-phase plan, and a read of both engines as they stood on 30 December 2026 at 01:41 IST |
| Readers | The owner, and the agents who will build it |
| Lives in | `Physics_Visualisation/docs/SPEC.md` |

**Owner decisions, 30 December 2026.** These override the text below where they differ:

- **One repo**, `Physics_Visualisation`, public under `TanKaizokuO`. The engines are plain folders in `engines/`, not submodules pinned to tags, so the "engine repo" and "submodule" wording below means those folders. Engine changes (6.4) are made there directly. The circle engine keeps its git history; the fluid engine had none.
- **MIT license** for everything (section 14, decision 1).
- **Cloudflare Workers Static Assets** for hosting (decision 3).
- **Cloth** uses its own small XPBD solver instead of the circle engine's ropes. The stretch trial in 10.3 could not be run first, and impulse ropes with 4 substeps usually stretch too much under a 25-node load.
- By the time Phase 0 started, both open circle-engine branches had been merged on `main` (`6071d58`, `69ad971`), so ENG-1 to ENG-5 are already met.

**How to read this.** *Must* is a requirement and *should* is a strong default. Requirements have IDs such as `WEB-4`, so tasks and pull requests can refer to them. Numbers marked **(estimate)** are planning figures that have not been measured. Numbers marked **(target)** are goals. Every other number comes from the repos, from arithmetic shown here, or from the linked documentation.

## Contents

1. [What changed from the plan](#1-what-changed-from-the-plan)
2. [Goals and limits](#2-goals-and-limits)
3. [Where things stand today](#3-where-things-stand-today)
4. [Architecture](#4-architecture)
5. [The demo interface](#5-the-demo-interface)
6. [Phase 0: freeze the engines](#6-phase-0-freeze-the-engines)
7. [Phase 1: one repo and a working skeleton](#7-phase-1-one-repo-and-a-working-skeleton)
8. [Phase 2: water in the browser](#8-phase-2-water-in-the-browser)
9. [Phase 3: launch](#9-phase-3-launch)
10. [Phase 4: new demos](#10-phase-4-new-demos)
11. [Phase 5: polish](#11-phase-5-polish)
12. [Testing](#12-testing)
13. [Risks](#13-risks)
14. [Decisions for the owner](#14-decisions-for-the-owner)
15. [Work order](#15-work-order)

---

## 1. What changed from the plan

The plan's order and its "launch before building anything new" rule are kept. These are the improvements, most important first.

| # | The plan said | This spec says | Why |
|---|---|---|---|
| 1 | Water runs at 60 fps; add SIMD later if needed | Use SIMD from the first build, and ship water in three quality levels | Today's dam break takes 10.2 ms of a 16.7 ms frame natively, on one core of a Core Ultra 9 285H with AVX2. The browser will be slower, and a phone slower still. See 8.1. |
| 2 | Done when water runs at 60 fps | Done when it holds 60 fps **and** runs at real-time speed | The fluid slows down when physics is over budget. It can show 60 fps while the water moves in slow motion. |
| 3 | `demo_positions()` returns points | Each demo returns a list of layers: points, lines, a field, or triangles | Ripples are a grid, optics is lines, and boxes have corners. None of them fit a list of positions. |
| 4 | `demo_step(dt)` | `demo_advance(seconds, budget)`; each demo picks its own fixed step | The fluid steps at 3,840 Hz and the circles at 60 Hz. The website should not need to know that. |
| 5 | Sliders use `demo_set_param(id, value)` | Each demo also describes its own sliders, buttons and scenes | The page builds its controls from that description, so a new demo needs no new page code. |
| 6 | Pointer is `x, y, buttons` | Add a pointer ID | Allows more than one finger. |
| 7 | Start with water | Prove the whole path with a pendulum first, on a private preview link | It is the smallest demo and has no speed risk. Build, page and hosting problems then show up before the hard port. |
| 8 | Host on Cloudflare Pages | Use Cloudflare Workers Static Assets | Cloudflare's Pages docs now say to use it for new static sites. It is still free for static files and supports the same `_headers` file. |
| 9 | Check fringe spacing against the two-slit formula | Check against the exact path difference | The usual formula assumes a distant screen. In a tank this size it is 2.5% off at the first fringe and 7.9% off at the second. See 10.2. |
| 10 | Cloth has no physics check | Check the hanging curve, the tension and the breaking load | Every other demo has a check. |
| 11 | Destruction is a new box engine | Build a small version first from circles joined by breakable links | The circle engine already has links with a breaking force, so walls can crumble without a box solver. |
| 12 | Tests run natively | Run the same physics tests on the WebAssembly build too | Visitors get the WebAssembly build, so that is the one to check. |
| 13 | One measured result per demo | The page reads that number from a file the tests write | A hand-typed number goes stale. |

---

## 2. Goals and limits

**Goal.** A public page where anyone can play with real physics simulations on a laptop or phone. Each one has its source and one measured result that shows it is accurate.

**Main reader.** Someone reviewing a portfolio, probably on a phone, for under a minute. The first thing they touch must respond.

**In scope**

- Water and circles at launch, then pendulums, ripple tank, cloth, optics and destruction.
- One shared page: demo picker, sliders, pause, reset, source link.
- Physics written in C11, with plain HTML, CSS and JavaScript around it.

**Out of scope**

- 3D, accounts, saving or sharing scenes, a server, a JavaScript framework.
- Changing how either engine does its physics, except for the listed changes in 6.4.
- Threads, unless Phase 5 measurements show they are needed.

**Minimum strong result.** Water, circles, pendulums and ripples. If time runs short, stop there.

---

## 3. Where things stand today

Read from the two folders. No test was run for this spec.

### 3.1 Fluid engine (`fluid_simulation/`)

| Fact | Value |
|---|---|
| Method | Weakly compressible SPH, 2D, one core, C11 |
| Capacity | 8,192 fluid and 4,096 wall particles, all in one 2.4 MB block |
| Tank | 8.0 × 4.48 m, particle spacing 0.04 m |
| Time step | Fixed at 1/3,840 s, which is 64 steps per 60 Hz frame |
| Speed | 10.2 ms per frame at 6,000 splashing particles, using AVX2 |
| Accuracy | Dam front within 2.6% of Martin & Moyce (1952) on average, with time aligned as in their Table 2; 9.6% without that alignment |
| Drawing | raylib, kept out of the physics files |

Problems to deal with:

- **It is not a git repository.** It has no history and no remote.
- The saved test logs all pass, but **there is no log for the `sleep` check**. `make test` writes one for each check, so that check has not been run this way since the last clean build.
- Spacing, steps per frame and scene sizes are fixed at compile time. Scenes are written as particle counts (`100 × 60`), so a different spacing would change their size.
- The vendored raylib folder is 21 MB. The website does not need it.
- It has no `LICENSE`, `CLAUDE.md` or `AGENTS.md`.

### 3.2 Circle engine (`2D_physics_engine/`)

| Fact | Value |
|---|---|
| Method | Impulse solver with 4 substeps, contact cache, sleeping, C11, no dependencies |
| Capacity | 16,384 circles, 65,536 contacts, 4,096 links, 256 wall segments |
| World | The demo uses 60 × 40 m, with circle radius 0.1 to 0.2 m |
| Time step | Fixed at 1/60 s |
| Extras | Rods, ropes, springs, breakable links, attractors, wind and water zones, motors, belts |
| Repeatability | Designed to repeat bit for bit; `pe_hash()` fingerprints the state |
| Demo | 8 scenes. Tools and controls live in `demo/controls.c`, which is free of raylib |

Problems to deal with:

- **Two agents are still working on it.** Two locked worktrees have uncommitted changes, and files in both changed within minutes of this read:
  - `agent-ab91d41ca95f56980`: 8-wide SIMD solver, up to 32,768 circles.
  - `agent-ac93a6d1f343166ec`: circle radius from 0.05 to 2.0 m, using a layered grid.
- Both started from `91bcd55`, before the forces work was merged. Both change `include/pe.h` and `src/internal.h`, so conflicts are likely.
- It has no remote, no tags, no README and no `LICENSE`. No benchmark results are written down.
- `demo/scenes.c` uses raylib only for random numbers. That alone stops the scenes from being reused on the web.

### 3.3 Machine

GCC, Clang, CMake, Ninja, Node 22 and `gh` are installed. **Emscripten and Wrangler are not.** The latest Emscripten release found was 7.0.5.

---

## 4. Architecture

### 4.1 Layers

```
 engines/fluid, engines/circles        physics only; no drawing, no browser code
              |
 demos/<name>/demo.c                   adapter: scenes, tools, packing of layers
              |
 shared/demo.h                         the interface (section 5)
        /              \
 native/                web/js/        native viewer, or browser page and WebGL2
```

- **ARC-1.** Engines must not know about demos, and demos must not know about the browser.
- **ARC-2.** JavaScript must contain no physics. It handles time, input, drawing and page controls.
- **ARC-3.** Each demo must be its own WebAssembly file, loaded only when opened. This also avoids name clashes: both engines define `scene_load`.
- **ARC-4.** For the same reason, each demo must also be its own native program.
- **ARC-5.** Only one demo may run at a time, with one canvas and one WebGL context.

### 4.2 Repo layout

```
physics-lab/
  engines/
    fluid/                submodule, pinned to a tag
    circles/              submodule, pinned to a tag
  shared/
    demo.h                the interface
    rng.h                 one small seeded random generator
  demos/
    water/  circles/  pendulum/  ripple/  cloth/  optics/  destruction/
    quantum/  gravity/  boxes/  softbody/      (added by plan v2)
      demo.c              adapter, plus the solver for the new demos
      test.c              physics checks
      README.md           method, equations, test results
  native/                 raylib viewer that draws any demo's layers
  web/
    index.html  css/  js/  shaders/  posters/  _headers
  results/                one JSON file per demo, written by the tests
  tests/                  circles input replays and stored screenshots (plan v2)
  tools/                  build helpers and the browser smoke test
  docs/                   this spec
  Makefile
  .github/workflows/
```

Compared with the plan, this adds `shared/`, `native/`, `results/` and `tools/`, and moves water and circles into `demos/` beside the others.

### 4.3 One frame

1. The browser calls the page's frame function.
2. JavaScript passes new pointer events to the demo.
3. JavaScript calls `demo_advance(elapsed, budget)`. The demo runs as many fixed steps as fit.
4. JavaScript calls `demo_frame()` and gets the layer list.
5. If the frame is marked unchanged, drawing is skipped.
6. Otherwise each layer is uploaded once and drawn.

### 4.4 Time

- **TIME-1.** Each demo must use its own fixed step and keep the leftover time between calls. The refresh rate must not change the physics.
- **TIME-2.** Elapsed time passed in is capped at 1/30 s. A longer stall slows the simulation instead of making it catch up. Both engines already work this way.
- **TIME-3.** A demo must stop stepping when it reaches the budget, and return the time it really simulated.
- **TIME-4.** Demos with steps of 1/60 s or longer must blend between the last two states. Without that, circles would judder on a 120 Hz screen. The native circle demo already does this.
- **TIME-5.** The page shows *speed*: simulated time divided by real time, averaged over one second.

### 4.5 Memory

- **MEM-1.** WebAssembly memory must be a fixed size, with growth off. JavaScript can then create its views once, and they stay valid.
- **MEM-2.** No allocation after `demo_init`. The fluid tests already count allocations while stepping; every demo must do the same.
- **MEM-3.** The build must print each demo's state size, and fail if it does not fit.
- **MEM-4.** Set the stack to 256 KB. Emscripten's default is 64 KB, and the fluid grid alone puts about 10 KB on it in one function.

---

## 5. The demo interface

### 5.1 Functions

These are the full contract between C and the page.

```c
int              demo_abi(void);
const char      *demo_info(void);
int              demo_init(uint32_t seed, int scene);
float            demo_advance(float seconds, float budget_ms);
void             demo_pointer(int id, float x, float y, int buttons);
void             demo_set_param(int id, float value);
float            demo_get_param(int id);
void             demo_action(int id);
const DemoFrame *demo_frame(void);
```

| Function | Rules |
|---|---|
| `demo_abi` | Returns the interface version, starting at 1. The page refuses a version it does not know. |
| `demo_info` | Returns fixed JSON text describing the demo (5.3). It must work before `demo_init`. |
| `demo_init` | Loads a scene from scratch. It also serves as reset, so it must be safe to call repeatedly. Returns 0 on failure. The same seed and scene must give the same start. |
| `demo_advance` | Runs fixed steps within the budget and returns the simulated seconds. |
| `demo_pointer` | Position in world units, y pointing up. `buttons` is 1 for primary, 2 for secondary, 0 for released. Called for each event, so a quick tap is never lost. |
| `demo_set_param` | Clamps the value to the allowed range. Ignores unknown IDs and values that are not finite. |
| `demo_get_param` | Returns the current value, so sliders can follow changes made by a scene. |
| `demo_action` | Runs a one-off action, such as "explode" or "clear". |
| `demo_frame` | Fills and returns the layer list for the current moment. The data stays valid until the next call into the demo. |

**IF-1.** The adapter works out presses, drags, releases and pointer speed from successive calls. The fluid's stir tool needs that speed.

**IF-2.** Tools that change the scene, such as pouring, must run once per `demo_advance`, not once per event. A mouse can send far more events than there are frames, and pouring checks every particle for each candidate spot.

### 5.2 Layers

A frame holds a "changed" flag, a small set of live numbers (particle count, energy and so on), and up to 8 layers. Each layer has a kind, an item count, a data pointer and, for fields, a width and height.

| Kind | Data per item | Used by |
|---|---|---|
| Points | x, y, radius, angle, value, style | Water, circles, pendulum bobs, cloth nodes |
| Lines | x0, y0, x1, y1, width, value, style | Walls, links, rods, light rays |
| Field | One number per grid cell | Ripple height, ripple walls |
| Triangles | x, y, value, style per corner | Boxes, prisms, lenses |

- All items are 32-bit floats, packed with no gaps.
- `value` runs from 0 to 1 and selects a colour from the demo's palette. `style` selects a material or look.
- **IF-3.** The adapter must pack only live items. The circle engine leaves empty slots when circles are removed, and the fluid keeps its walls in a separate range starting at slot 8,192. The page must never see either detail.
- **IF-4.** Each layer is uploaded once per frame and drawn with one instanced call.

### 5.3 Self-description

`demo_info` returns JSON with:

| Field | Contents |
|---|---|
| `name`, `summary` | Title and one plain sentence |
| `world` | Width and height in metres, or in grid cells for the ripple tank |
| `scenes` | ID and name of each scene |
| `params` | ID, name, unit, minimum, maximum, step, default, and whether changing it restarts the scene |
| `tools` | ID, name and hint. The selected tool is itself a parameter. |
| `actions` | ID and name |
| `metrics` | Name and unit of each live number in the frame |

A shared test must check that every listed parameter can be set and read back, every scene loads, and every action runs without breaking the simulation.

### 5.4 From the original interface

| Original | Now |
|---|---|
| `demo_init(seed)` | Same, plus a scene number |
| `demo_step(dt)` | `demo_advance(seconds, budget_ms)` |
| `demo_pointer(x, y, buttons)` | Same, plus a pointer ID |
| `demo_set_param(id, value)` | Unchanged |
| `demo_positions()` and `demo_count()` | `demo_frame()` |

---

## 6. Phase 0: freeze the engines

**Aim:** two public repos, each building and passing its tests from a fresh clone.

### 6.1 Circle engine

- **ENG-1.** Let the two running agents finish. No one else may edit, clean or unlock their worktrees.
- **ENG-2.** Each branch must be committed, moved onto current `main`, and pass `./check.sh` (normal and sanitized) before it merges.
- **ENG-3.** Merge the SIMD solver first, since it touches fewer files. Merge the wider radius range second.
- **ENG-4.** Look closely at these points, where the two branches meet:
  - Main's belt and force code must still work with the new solver.
  - The solver branch checks that `PE_MAX_CELLS` fits in 16 bits. After the range branch, the number to check is `PE_GRID_CELLS`.
  - Radius 0.05 to 2.0 m means a mass ratio of 1,600 to 1 at equal density. Add a test with a large circle resting on small ones, and record how far they overlap.
  - With 32,768 circles, no contacts may be dropped in the benchmark scenes.
- **ENG-5.** If the range branch cannot pass, release without it. Launch does not need it, though destruction does (10.5).
- **ENG-6.** Run the benchmarks and record the results in a new README. The water speeds are documented; the circle speeds are not.
- **ENG-7.** After both merges, remove the four worktrees and their branches, once each is confirmed merged.

### 6.2 Fluid engine

- **ENG-8.** Create the git repository. Check that `build/`, the `fluid` program and raylib's build output stay out of it.
- **ENG-9.** Run the full test suite, including the `sleep` check that has no log.
- **ENG-10.** Fetch raylib at the pinned 6.2 release when building the native demo, instead of storing 21 MB in the repo. The circle engine already does this.

### 6.3 Both engines

- **ENG-11.** Add a license once the owner picks one (section 14).
- **ENG-12.** Add CI that builds and tests a fresh clone on every push.
- **ENG-13.** Scan for secrets before the first push.
- **ENG-14.** Tag `v1.0` only after CI passes on that exact commit.

### 6.4 Changes the website needs (`v1.1`)

These come after `v1.0`, so they never hold up the freeze. They must be made in the engine repos, never as patches inside `physics-lab`.

| ID | Engine | Change | Reason |
|---|---|---|---|
| UP-1 | Fluid | Let the build set particle spacing and steps per frame | Quality levels (8.2) |
| UP-2 | Fluid | Describe scenes in metres instead of particle counts | Scenes keep their size at every quality level |
| UP-3 | Circles | Replace raylib's random numbers in `demo/scenes.c` with a seeded generator | Scenes can be reused on the web and repeat exactly |
| UP-4 | Circles | Let scenes take a world size and a circle count | A phone needs a smaller world (9.2) |
| UP-5 | Circles | Replace `hypotf` with a plain square root in `solver.c` and `interact.c` | Different C libraries may round `hypotf` differently, which would break the native-against-web hash check (12.3) |

With default settings, UP-1 and UP-2 must leave the fluid's results unchanged. UP-5 may change the circle hashes once, and the commit must say so.

**Phase 0 is done when**

- [ ] Both repos are on GitHub with a README and a license.
- [ ] CI passes from a fresh clone, and both commits are tagged `v1.0`.
- [ ] No unmerged work or leftover worktrees remain.
- [ ] Benchmark results are recorded for both engines.

---

## 7. Phase 1: one repo and a working skeleton

**Aim:** one simple demo running through every layer, from C to a private web link.

This phase can start now with the interface and the pendulum, because neither depends on the engines.

- **SKL-1.** Create the repo as laid out in 4.2, with both engines as submodules pinned to tags.
- **SKL-2.** Write `shared/demo.h` first. Everyone else builds against it.
- **SKL-3.** Build a single pendulum as the first demo. Section 10.1 extends it later.
- **SKL-4.** Build the native viewer, which draws any demo's layers with raylib.
- **SKL-5.** Build the web runtime: load, frame loop, pointer input, points and lines, sliders, pause, reset.
- **SKL-6.** Deploy to a private preview link and open it on a real phone.
- **SKL-7.** Write adapters for water and circles, and run both natively.

**Commands**

| Command | Does |
|---|---|
| `make native` | Builds one native program per demo |
| `make web` | Builds every WebAssembly file and the site into `dist/` |
| `make test` | Runs the physics tests natively |
| `make test-web` | Runs the same tests on the WebAssembly build, using Node |
| `make serve` | Serves `dist/` locally with the live site's headers |
| `make bench` | Times each demo natively and in Node |

**Build rules**

- **BLD-1.** Pin the Emscripten version in one file that both CI and developers use. Start with 7.0.5.
- **BLD-2.** Build with SIMD on. Emscripten accepts the engines' existing AVX2 and FMA code (`-msimd128 -mavx2 -mfma`), so no rewrite is needed. It splits each 8-wide operation into two 4-wide ones.
- **BLD-3.** Do not turn on relaxed SIMD for the circles. Its results may differ between machines, which would break exact repeatability. It may be tried for water, which makes no such promise.
- **BLD-4.** Never use `-ffast-math`. The circle engine forbids it.
- **BLD-5.** Output ES modules with no filesystem support and only the interface functions exported.
- **BLD-6.** Warnings are errors in `demos/` and `shared/`.

**Phase 1 is done when**

- [ ] The pendulum runs on a phone from the preview link.
- [ ] Water and circles run natively through the interface.
- [ ] The shared interface test passes for all three.
- [ ] CI builds and tests everything from a fresh clone.

---

## 8. Phase 2: water in the browser

### 8.1 The speed problem

The dam break uses 6,000 particles and 64 steps per frame. Natively that takes 10.2 ms, or about 27 ns per particle per step. That run uses 8-wide AVX2 on a fast laptop CPU. WebAssembly SIMD is 4-wide, so the browser will be slower.

**Assumption (estimate): 2 to 4 times slower than native on the same laptop.** At today's settings that is 20 to 41 ms per frame, well over the 16.7 ms available. The settings have to change for the web.

Larger particles help twice: there are fewer of them, and each step can be longer. Cost falls with the cube of the spacing, so doubling the spacing makes water about 8 times cheaper.

### 8.2 Quality levels

| Level | Spacing | Dam break particles | Steps per frame | Native cost | Browser, this laptop (estimate) | Default for |
|---|---|---|---|---|---|---|
| High | 0.04 m | 6,000 | 64 | 10.2 ms (measured) | 20 to 41 ms | Nobody; optional |
| Medium | 0.0533 m (8/150) | 3,375 | 48 | 4.4 ms (estimate) | 9 to 17 ms | Laptops |
| Low | 0.08 m | 1,500 | 32 | 1.3 ms (estimate) | 3 to 5 ms | Phones |

- These spacings are deliberate. Each one divides both tank sides exactly (200 × 112, 150 × 84 and 100 × 56 particles), so the walls still line up. A rounder figure such as 0.05 m would not.
- All three keep the same ratio of time step to spacing, so the stability margin does not change.
- **WAT-1.** Each level is its own WebAssembly file, because spacing is fixed at compile time.
- **WAT-2.** Start at Medium with a mouse and at Low with a touch screen.
- **WAT-3.** If speed stays below 0.95 for 2 seconds, drop one level, restart the scene and say so. Never move up automatically. The visitor can choose any level.

### 8.3 Measure first

- **WAT-4.** Before any drawing code, compile the existing `bench/bench.c` with Emscripten and run it in Node. Record the time per frame at all three levels.
- **WAT-5.** Then time the same build in a browser on the laptop and on the phone.
- **WAT-6.** Use the results to choose the defaults, then update the table above.

| If Medium takes this long on the laptop | Then |
|---|---|
| Up to 11 ms | Continue as planned |
| 11 to 15 ms | Add a level at 0.064 m (125 × 70 particles, 40 steps) and make it the laptop default |
| Over 15 ms | Make Low the default everywhere, and profile before drawing anything |

A second option is to lower the simulated speed of sound from 70 m/s. That allows longer steps but makes the water more compressible: at 45 m/s, by about 2.4 times. Use it only if larger particles are not enough, and repeat every accuracy test.

### 8.4 Drawing

**Step 1: dots.** Draw one instanced quad per particle, coloured by speed or pressure with the native palette. This proves the data path.

**Step 2: smooth water.** Port the native method:

1. Draw each particle as a soft blob, added together, into a half-resolution 16-bit float texture. Red holds water, green holds water times speed, blue holds walls.
2. A full-screen shader turns that texture into a surface with depth colour, a bright rim and foam.
3. Draw the walls on top, unblurred.

| ID | Requirement |
|---|---|
| DRW-1 | Convert the shader from desktop GLSL 3.30 to GLSL ES 3.00. |
| DRW-2 | Pass the texture size in. The native shader has 1280 × 720 written into it. |
| DRW-3 | Copy the native mirroring of particles near the tank sides, so water meets the glass with no gap. The adapter does this. |
| DRW-4 | Turn on `EXT_color_buffer_float`, or `EXT_color_buffer_half_float` if that is missing. If neither works, or the texture fails its check, show dots. The native version falls back the same way. |
| DRW-5 | Cap the drawing size at 1280 pixels wide on phones. The shader reads the texture 25 times per pixel, which is heavy on a high-density screen. |
| DRW-6 | Rebuild all GPU resources if the browser drops the WebGL context. |

### 8.5 Controls

| Item | Details |
|---|---|
| Scenes | Dam break (default), falling drop, empty tank |
| Tools | Pour, push, stir, draw wall, erase wall |
| Sliders | Brush size 0.12 to 1.0 m, gravity tilt −60° to 60°, viscosity 0.01 to 0.5 |
| Buttons | Clear, slow motion, water or dots |
| Live numbers | Particles, physics time, speed |

- **WAT-7.** Default to *push* on the web. The native default is *pour*, but pushing gives an instant reaction to a first touch.
- **WAT-8.** Turn sleeping on, so still water uses almost no battery. When the fluid is asleep and no pointer is down, mark the frame unchanged.

### 8.6 Touch

- **TCH-1.** The canvas takes all touches, so dragging moves water and does not scroll the page.
- **TCH-2.** The canvas must therefore never fill the whole phone screen. Limit it to 65% of the height, so there is always somewhere to scroll.
- **TCH-3.** Keep following a finger that slides off the canvas. Treat a cancelled touch as a release.
- **TCH-4.** The engine has one tool position, so water uses the first finger only.

### 8.7 Accuracy at each level

The 2.6% dam-front result belongs to High. Coarser water will score differently.

- **WAT-9.** Run the dam front, still tank and dam break checks at all three levels.
- **WAT-10.** The page must show the result for the level being shown. It must also say that time is aligned at one point, as in the original paper.

**Phase 2 is done when**

- [ ] Medium runs the dam break on the laptop for 30 seconds with 95% of frames within 16.7 ms and speed at 0.98 or higher.
- [ ] Low does the same on the owner's phone.
- [ ] Pouring, pushing and wall drawing work by touch.
- [ ] A 120 Hz screen and a 60 Hz screen show the same motion.
- [ ] Dots and smooth water both work, and dots appear if smooth water cannot.
- [ ] The accuracy checks pass on the WebAssembly build at every level.

---

## 9. Phase 3: launch

### 9.1 Page

From top to bottom:

1. **Hero:** the water, already moving, with one line of text and a hint such as "Drag to push the water".
2. **Controls:** tool buttons, scene picker, pause, reset, and sliders behind a "More" button on phones.
3. **Demo picker:** a card with a still image for each live demo. No "coming soon" cards.
4. **About this demo:** a short explanation, the measured result, and a source link.
5. **Footer:** GitHub, contact, license.

| ID | Requirement |
|---|---|
| WEB-1 | Plain HTML, CSS and ES modules, with no framework and no bundler. |
| WEB-2 | Each demo has its own link, such as `#circles`. The back button must work. |
| WEB-3 | The page builds sliders and buttons from `demo_info`. |
| WEB-4 | Switching demos stops the old one and frees its memory and GPU resources. |
| WEB-5 | Pause when the tab is hidden or the canvas is off screen. Resume without a jump in time. |
| WEB-6 | Space pauses, `R` resets, and `.` steps one frame while paused, but not while a slider or button has focus. |
| WEB-7 | Every control works by keyboard, with a visible focus ring and a text label. |
| WEB-8 | If the visitor's system asks for reduced motion, start paused on a still image with a play button. |
| WEB-9 | If WebGL2 or WebAssembly SIMD is missing, show a short video of the demo and a plain explanation. |
| WEB-10 | Every asset comes from the same site. This keeps the page private and makes threads possible later. |
| WEB-11 | Include a title, a description and a preview image, so the link looks right on LinkedIn. |

### 9.2 Circle demo

A direct copy of the native demo would not work on a phone. Its world is 60 m wide, so on a 390-pixel screen a circle would be about 1 pixel in radius.

| | Laptop | Phone |
|---|---|---|
| World | 60 × 40 m | 15 × 10 m |
| Circle radius on screen | About 2 to 4 px at 1,200 px wide | About 2.6 to 5.2 px at 390 px wide |
| Circle count | Set by measurement, up to 10,000 | Set by measurement; at most about 850 fit |

- **CIR-1.** Launch with four scenes: funnel and pegs (default), ropes and bridge, attraction, and belts and motors. The 10,000-circle pile is optional and for laptops only.
- **CIR-2.** Tools are hand, wall, rope and erase, reused from `demo/controls.c`. Actions are explode and drop circles.
- **CIR-3.** Sliders are gravity strength and direction, bounce and friction.
- **CIR-4.** For touch, if no circle is directly under the finger, pick the nearest one within 22 CSS pixels.
- **CIR-5.** Colour by material, speed or pressure.
- **CIR-6.** Set each scene's count so the physics takes at most 8 ms per frame on the target device.

### 9.3 Size and loading

| Item | Target |
|---|---|
| Page, styles, scripts and hero demo, compressed | 300 KB or less |
| Any other demo, compressed | 150 KB or less |
| First moving water, laptop on broadband | Within 1.5 s |
| First moving water, mid-range phone on 4G | Within 3 s |

A still image shows until the first frame is ready. CI fails if a size limit is passed.

### 9.4 Hosting

- **HST-1.** Use Cloudflare Workers Static Assets. The migration guide says static file requests are free and `_headers` works. If the owner prefers Pages, the site itself does not change.
- **HST-2.** Build in GitHub Actions and upload the finished folder. Cloudflare then never needs Emscripten.
- **HST-3.** Every pull request gets a preview link. Only `main` goes live.
- **HST-4.** Go live only if every test passed on that commit.
- **HST-5.** Put a content hash in the name of each script and WebAssembly file, and let browsers cache those for a year. The HTML must always be checked for updates.
- **HST-6.** Set a content security policy that allows only this site, plus `'wasm-unsafe-eval'`, which WebAssembly needs.
- **HST-7.** The site sends the cross-origin isolation headers (`Cross-Origin-Opener-Policy: same-origin`, `Cross-Origin-Embedder-Policy: require-corp`) from `web/_headers`, because the `water-high-mt` variant uses WebAssembly threads (decided 30 December 2026, plan v2 B4). Everything the page loads must come from the same origin; the page uses the threaded variant only when `crossOriginIsolated` is true.
- **HST-8.** Keep the Cloudflare token as a GitHub secret, limited to this project's deployments.
- **HST-9.** Test a rollback once before launch.

**Phase 3 is done when**

- [ ] The public link works on Chrome, Firefox and Safari, and on a real Android phone and a real iPhone.
- [ ] Both demos meet their speed targets.
- [ ] Someone who has not seen the page uses it for a minute without help.
- [ ] The README has a screenshot and the live link.

**Launch here, before starting any new demo.** Pendulum work that is already finished can go live straight after.

---

## 10. Phase 4: new demos

Every new demo follows the same rules:

- **NEW-1.** It must have a native physics test before it gets a page.
- **NEW-2.** It must be live before the next one starts.
- **NEW-3.** Its physics must take at most 8 ms per frame on the laptop and 12 ms on the phone (target).
- **NEW-4.** Its README must give the equations, the method, the test results and the known limits.

The tolerances below are starting targets. If a correct method cannot meet one, change the target and write down why. Never loosen one just to make a test pass.

### 10.1 Pendulums

**What people see.** A double pendulum drawing a glowing trail. Then many copies, started a tiny angle apart, that move as one before they scatter.

**Method**

- Angles and angular speeds in double precision, stepped with fourth-order Runge–Kutta at 1/960 s.
- The many-copies scene uses 1/480 s, with 500 copies by default and up to 2,000 if measurement allows.
- Damping is a slider that starts at zero.

**Scenes:** one pendulum, one double pendulum, many double pendulums.
**Controls:** drag a bob to set the start, lengths, masses, gravity, damping, starting difference, number of copies.

**Checks**

| Check | Reference | Tolerance |
|---|---|---|
| Energy with no damping, double pendulum released from 120° on both arms, 60 s | Constant | Drift under 0.01% |
| Period released from 90° | Exact: 1.18034 times the small-swing period | 0.01% |
| Small swings of an equal double pendulum | ω² = (g/L)(2 ± √2) | 0.1% |
| Halving the time step | Error falls about 16 times | Between 12 and 20 |

- Divide energy drift by a fixed scale, (m₁+m₂)·g·L₁ + m₂·g·L₂. Total energy can be close to zero, so dividing by it would give meaningless percentages.
- **Do not** promise that native and web runs match over time. The motion is chaotic, and sine and cosine may round differently on each platform.

**Headline result:** energy drift over 60 seconds.

### 10.2 Ripple tank

**What people see.** Waves spreading from a finger, passing through two slits and making bands.

**Method**

- The 2D wave equation on a 512 × 288 grid, stepped with the standard second-order scheme.
- Wave speed is 0.5 cells per step. The stability limit is 1/√2, about 0.707.
- Six steps per frame, so a wave crosses the tank in just under 3 seconds.
- The edges absorb waves with a first-order Mur boundary, so the tank seems endless; the 24 cells next to them are plain water hidden from view. (A damped sponge band was tried first and reflected more than it absorbed.) Waves meeting an edge at 45° still come back with about 17% of their height. Walls inside the tank reflect.
- Wavelengths below 12 cells are not allowed. At 12 cells the grid makes waves travel up to 0.9% too slowly.

**Scenes:** open water, two slits, one slit, two sources, a curved mirror.
**Controls:** tap to make a drop, draw and erase walls, wavelength, slit gap, slit width, damping.
**Drawing:** upload the grid as one float texture and shade it by height and slope. Smooth between cells in the shader, since float textures may not support automatic smoothing.

**The two-slit check.** The textbook spacing, λL/d, assumes the screen is far away. This tank is too small for that. Instead, bright bands sit where the distances to the two slits differ by a whole number of wavelengths:

√(L² + (y + d/2)²) − √(L² + (y − d/2)²) = mλ

With λ = 12, d = 64 and L = 256 cells:

| Band | Exact position | Textbook formula | Textbook error |
|---|---|---|---|
| First | 49.2 cells | 48 cells | 2.5% |
| Second | 104.2 cells | 96 cells | 7.9% |

Both bands fit inside the tank, clear of the absorbing edges.

**Checks**

| Check | Reference | Tolerance |
|---|---|---|
| Bright bands 1 and 2, on both sides | Exact positions above | 5% |
| Wave speed along the grid | Set speed | 1% |
| Energy in a closed tank with no damping | Constant | 0.5% |
| Wave reflected by the absorbing edge | None | Under 2% of the incoming height |

*Note (30 December 2026, first test run):* the band positions are checked against the path difference counted in the grid's own wavelengths (the phase along each path from the scheme's exact dispersion relation, by stationary phase), not the continuum formula above. Waves leaving the slits at an angle are slightly longer on the grid than along it, which puts the bands 4.3% and 3.6% further out than the formula: 51.4 and 108.0 cells instead of 49.2 and 104.2. Against the formula, band 1 sat at the 5% limit or past it on one side because of the grid, not the solver; the 12-cell wave-speed check already uses the exact dispersion relation for the same reason. The test still prints the error against the formula. The tolerance stays 5%. The absorbing edge is a first-order Mur boundary with the 24-cell band left as plain, hidden water: a damping band reflected more than it absorbed (it failed the 2% check), and Higdon's second-order boundary was unstable next to walls. See `demos/ripple/README.md`.

**Headline result:** measured band position against the exact one.

### 10.3 Tearing cloth

**What people see.** A hanging sheet to pull, cut and tear, with circles to throw at it.

**Method**

- Build on the circle engine's links, which already support ropes and a breaking force.
- Use a sheet of 40 × 25 nodes. It needs 1,935 links along the threads, 1,872 diagonal links and 40 pins: 3,847 in total, which fits the engine's limit of 4,096. A 40 × 40 sheet would not fit.
- Thread links are ropes, which only pull. Diagonals are soft springs.
- Space nodes 0.25 m apart with a radius of 0.1 m, so neighbours do not touch.
- Draw the links as lines first. Filled triangles are optional, and one must vanish when any of its links breaks.

**Try it before committing.** Build the sheet natively and let it hang. If the threads stretch more than 5%, write a separate cloth solver (XPBD) with small substeps. The interface and page stay the same.

**Scenes:** curtain, flag in wind, a net that catches falling circles.
**Controls:** pull, cut, throw a circle, strength, wind, gravity.

**Checks**

| Check | Reference | Tolerance |
|---|---|---|
| Shape of a hanging chain | Catenary curve | 1% of the span |
| Tension at the top of a hanging chain | Weight below it | 5% |
| Load that breaks one link | Its set breaking force | 5% |
| Longest thread in a hanging sheet | Its rest length | 5% stretch |

**Headline result:** hanging chain against the catenary.

### 10.4 Optics

**What people see.** Beams of light bending through glass. White light spreads into colours in a prism.

**Method**

- Trace rays exactly through lines, arcs and circles. There is no time step.
- At each surface, split the light into reflected and refracted parts using the Fresnel equations. Stop a ray when it is below 0.5% of its starting strength, or after 32 surfaces.
- For colour, use n = A + B/λ² with A = 1.5046 and B = 0.0042 µm², which is close to common BK7 glass. Trace 32 wavelengths for white light.
- Recalculate only when something moves, and mark the frame unchanged otherwise. An idle page then costs almost nothing.

**Scenes:** prism, lens, glass block, total internal reflection.
**Controls:** move and turn the light and the glass, refractive index, number of rays, white or single-colour light.

**Checks.** Testing Snell's law with code built on Snell's law proves little. The tests must measure angles from the traced lines, and also check results that follow from the law without being written into the code.

| Check | Reference | Tolerance |
|---|---|---|
| Refraction angle, 0° to 89° | Snell's law | 0.001° |
| Start of total internal reflection, n = 1.5168 | 41.2° | 0.01° of the exact value |
| Smallest bend through a 60° prism, n = 1.5168 | 38.6° | 0.01° of the exact value |
| Focus of a thin lens, rays near the axis | Lensmaker's equation | 1% |
| Reflected plus refracted light | 100% | 0.0001% |

**Headline result:** smallest prism bend against theory.

### 10.5 Destruction

Do this last. Build the small version first, then decide whether the full one is worth it.

**Small version: bonded circles**

- Build walls and towers from circles packed in a triangular pattern, joined by breakable links.
- Hit them with a large wrecking ball. This needs the wider radius range (ENG-5).
- Each circle needs about 3 links, so today's limit allows about 1,300 circles.
- Colour links by how close they are to breaking.

| Check | Reference | Tolerance |
|---|---|---|
| A bonded tower standing for 60 s | Stays up; no links break | Exact |
| Load needed to pull a bonded strip apart | Sum of the links across it, each multiplied by the cosine of its angle to the pull | 10% |
| Momentum through a collision with gravity off | Constant | 0.1% |

**Full version: boxes.** This is its own project with its own spec. Each stage must pass before the next begins.

| Stage | Adds | Must pass |
|---|---|---|
| D1 | One box, collisions with walls | On a slope, it slides only when tan(angle) is above the friction value |
| D2 | Box against box | Momentum is conserved; no deep overlap |
| D3 | Stacks | Ten boxes stand for 60 s, then sleep |
| D4 | Breakable joints | A joint breaks within 5% of its set load |
| D5 | Pre-cut pieces | Total mass is unchanged after breaking |

**Decide after the small version is live.** Build the full one only if it would add something visitors can see and the owner wants to show rigid-body work.

---

## 11. Phase 5: polish

- **POL-1.** Give each demo a source link, an explanation of about 100 words, and its headline result.
- **POL-2.** Profile on the laptop and phone, and list the slowest step of each demo.
- **POL-3.** Improve speed only where a target is missed, in this order:
  1. Reduce work: fewer particles, or skip unchanged frames.
  2. Improve SIMD.
  3. Move physics to a background worker, so it cannot block the page.
  4. Add threads. They need COOP and COEP headers and careful testing.
- **POL-4.** Record a 30-second video: 10 s of water, 8 s of circles, 8 s of the best new demo, 4 s of the link. Capture it at 60 fps from the live site. It must work without sound.
- **POL-5.** Bring the READMEs of all three repos to the owner's usual README standard. Set each repo's description and topics.
- **POL-6.** Optional: privacy-friendly visit counts with no cookies. Ask the owner first.

**Phase 5 is done when** every live demo has its explanation, source and measured result, all speed targets are met or the miss is written down, and the video is in the README.

---

## 12. Testing

### 12.1 Levels

| Level | Checks | Runs |
|---|---|---|
| Engine tests | Each engine's own suite | In its own repo, on every push |
| Interface test | Every demo: scenes load, parameters work, no allocation, no invalid numbers after random input | Native and WebAssembly, every push |
| Physics tests | The checks in this spec | Native and WebAssembly, every push |
| Browser smoke test | Page loads, canvas is not blank, no console errors, each demo opens and closes | Headless browser, every push |
| Screenshot test (plan v2) | Each demo after a fixed number of steps matches a stored image within a tolerance | Headless browser, every push |
| Replay test (plan v2) | Recorded circles input gives the recorded state hash, natively and in WebAssembly | Part of the physics tests |
| Device check | Speed, touch, appearance | By hand, before each release |

### 12.2 Results file

Each physics test writes its name, measured value, reference, error, tolerance, pass or fail, build type and commit. One entry per demo is marked as the headline. The page reads that entry, so **no accuracy number is ever typed by hand**.

### 12.3 Native against web for circles

Run the same circle scene natively and in WebAssembly, then compare `pe_hash()` after 3,600 steps. If they match, the site can claim: *"Your browser computes exactly the same result as the native engine, bit for bit."*

- This should be possible: the engine turns off fused multiply-add, and after UP-5 its physics uses only basic arithmetic and square roots.
- Use a scene without sine or cosine in its setup, because those may round differently.
- It is a bonus and does not block launch. Make the claim only if the test passes.

### 12.4 Measuring speed

- Use the dam break for water and the default scene for circles. Let each run for 30 seconds after a 5-second warm-up.
- Record the device, browser, median and 95th-percentile frame time, physics time, and speed.
- Speed must be reported with every frame rate, because water can look smooth while running slowly.
- Use a phone at normal temperature with battery saver off. Then repeat once after 5 minutes of running, to catch slowdown from heat.

---

## 13. Risks

| Risk | Likelihood | Effect | Response |
|---|---|---|---|
| Water is too slow in the browser | High | Phase 2 stalls | Measure first (8.3); use quality levels |
| Water is too slow on phones | High | Poor first impression | Use the Low level; drop levels automatically |
| The two circle branches conflict | High | Phase 0 slips | Merge one at a time; release without the range work if needed |
| Smooth water fails on some phones | Medium | Plain look | Fall back to dots |
| Coarse water is less accurate | Medium | Weaker claim | Show the result for the level in use |
| Cloth stretches too much | Medium | Extra solver work | Test natively first; XPBD is the fallback |
| Destruction takes over | High | Nothing else ships | Do it last; small version first; separate spec |
| The interface changes after several demos use it | Medium | Rework | Prove it on pendulum, water and circles before Phase 4 |
| Hosting advice changes again | Low | Small move | The site is a plain folder that any host can serve |

---

## 14. Decisions for the owner

| # | Decision | Recommendation | Needed by |
|---|---|---|---|
| 1 | License for all three repos | MIT: short, well known, and suits a portfolio | Phase 0 push |
| 2 | Repo names and visibility | Public, under `TanKaizokuO`, named in your usual `Name-What_It_Is` style | Phase 0 push |
| 3 | Hosting | Workers Static Assets instead of Pages | Phase 1 preview |
| 4 | Web address | The free `workers.dev` address at first; a custom domain can come later | Phase 3 |
| 5 | Which phone sets the speed target | Your own, plus one borrowed iPhone for Safari | Phase 2 |
| 6 | Full destruction engine | Decide after the small version is live | Phase 4.5 |

**Choices already made in this spec**, which you can overrule: no JavaScript framework, a pendulum as the first test demo, three water levels, *push* as the default water tool, and engine changes made in the engine repos.

---

## 15. Work order

```
 Phase 0: engines -----> v1.0 -----> v1.1 (6.4)
                          |            |
 Phase 1: interface, pendulum, page    |
                          |            |
                      adapters <-------+
                          |
 Phase 2:   water: measure, dots, smooth water, touch
                          |
 Phase 3:   circles page, hosting ----> LAUNCH
                          |
 Phase 4:   pendulums > ripples > cloth > optics > small destruction
                          |
 Phase 5:   polish and video
```

**Can start now, side by side**

| Task | Depends on | Must not touch |
|---|---|---|
| Finish the circle branches | Nothing; already running | The fluid engine |
| Put the fluid engine under git, run its tests, push | Decisions 1 and 2 | The circle engine |
| Write `shared/demo.h` | Nothing | Either engine |
| Pendulum solver and tests | `shared/demo.h` | Either engine |
| Time the fluid benchmark in WebAssembly | Emscripten installed; UP-1 and UP-2 for the lower levels | Fluid physics |

**Rules for agents**

- One task, one branch, one pull request. Name the requirement IDs it covers.
- Never edit inside `engines/`. Change the engine repo, tag it, then update the pin.
- `shared/demo.h` has one owner at a time. Changing it means updating every demo in the same pull request.
- Report measured numbers with the device and the command used. Never copy an estimate from this spec as a result.
- If a "done when" item cannot be met, stop and report it. Do not weaken it.

---

## Sources

- Local: `fluid_simulation/` (README, source, tests, saved logs) and `2D_physics_engine/` (source, tests, demo, both open worktrees).
- [Emscripten: SIMD](https://emscripten.org/docs/porting/simd.html), [settings](https://emscripten.org/docs/tools_reference/settings_reference.html), [threads](https://emscripten.org/docs/porting/pthreads.html), [releases](https://github.com/emscripten-core/emsdk/tags)
- Cloudflare: [Pages direct upload, which recommends Workers](https://developers.cloudflare.com/pages/get-started/direct-upload/), [moving from Pages to Workers](https://developers.cloudflare.com/workers/static-assets/migration-guides/migrate-from-pages/), [custom headers](https://developers.cloudflare.com/pages/configuration/headers/)
- MDN: [EXT_color_buffer_float](https://developer.mozilla.org/en-US/docs/Web/API/EXT_color_buffer_float), [EXT_color_buffer_half_float](https://developer.mozilla.org/en-US/docs/Web/API/EXT_color_buffer_half_float)
- J. C. Martin and W. J. Moyce, *Phil. Trans. R. Soc. A* 244 (1952), as cited in the fluid engine's tests.
