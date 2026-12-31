/**
 * @file The page: routing, switching demos, and the glue between the loop,
 * the renderer, pointer input and the controls.
 *
 * Module map:
 *   manifest.js   which demos exist and where their files are
 *   runtime.js    load one Emscripten module; wrap the nine C functions
 *   remote.js     the same, with the module in a Web Worker: worker.js
 *   abi.js        read DemoFrame/DemoLayer out of wasm memory
 *   loop.js       requestAnimationFrame loop, time cap, budget, speed
 *   input.js      pointer events -> demo_pointer, in world units
 *   render/       WebGL2 renderer for any frame, plus smooth water
 *   ui.js         controls built from demo_info, about panel
 *   landing.js    the landing page: cards, totals (no WebAssembly)
 *   theme.js      light or dark, set before the first paint (classic script)
 *   results.js    the measured headline result from results/*.json
 *   support.js    WebAssembly SIMD check for the fallback
 *   proof.js      "Live proof" strip: charts (drawn by charts.js), equation cards
 *   bitcheck.js   hash metrics and the bit-for-bit badge
 *   autoplay.js   idle autoplay with a ghost hand
 *   tilt.js       tilt to pour (DeviceOrientation -> gravity parameter)
 *   sound.js      optional impact sounds (WebAudio)
 *   share.js      share links: scene, seed and settings in the hash
 */
import { DEMOS, findDemo } from './manifest.js';
import { DemoLoadError, SEED } from './runtime.js';
import { loadDemo, workerMode } from './remote.js';
import { FrameLoop } from './loop.js';
import { PointerInput } from './input.js';
import { Renderer } from './render/renderer.js';
import { Controls, renderAbout, renderResult, demoIdFromHash, SLOW_SPEED, h } from './ui.js';
import { bufferSize, isValidView } from './viewport.js';
import { missingFeatures } from './support.js';
import { ProofPanel } from './proof.js';
import { BitCheck, hashHex } from './bitcheck.js';
import { Autoplay } from './autoplay.js';
import { Tilt, tiltPossible } from './tilt.js';
import { ImpactSound } from './sound.js';
import { parseHash, shareUrl, copyText } from './share.js';
import { buildLanding } from './landing.js';

/** @param {string} id */
const $ = (id) => /** @type {HTMLElement} */ (document.getElementById(id));

const els = {
    bench: /** @type {HTMLElement} */ ($('stage').parentElement),
    stage: $('stage'),
    canvas: /** @type {HTMLCanvasElement} */ ($('view')),
    poster: /** @type {HTMLImageElement} */ ($('poster')),
    paused: $('paused-label'),
    drawer: $('drawer'),
    more: /** @type {HTMLButtonElement} */ ($('btn-more')),
    close: /** @type {HTMLButtonElement} */ ($('btn-close')),
    ledeText: $('lede-text'),
    hint: $('hint'),
    status: $('status'),
    play: /** @type {HTMLButtonElement} */ ($('play')),
    fallback: $('fallback'),
    fallbackTitle: $('fallback-title'),
    fallbackText: $('fallback-text'),
    retry: /** @type {HTMLButtonElement} */ ($('retry')),
    notice: $('notice'),
    panel: $('panel'),
    pause: /** @type {HTMLButtonElement} */ ($('btn-pause')),
    reset: /** @type {HTMLButtonElement} */ ($('btn-reset')),
    step: /** @type {HTMLButtonElement} */ ($('btn-step')),
    ghost: $('ghost'),
    bitcheck: $('bitcheck'),
    share: /** @type {HTMLButtonElement} */ ($('btn-share')),
    sound: /** @type {HTMLButtonElement} */ ($('btn-sound')),
    tilt: /** @type {HTMLButtonElement} */ ($('btn-tilt')),
};

const aboutEls = {
    title: $('about-name'),
    body: $('about-body'),
    source: /** @type {HTMLAnchorElement} */ ($('about-source')),
    result: $('result'),
};

const resultEls = {
    result: $('result'),
    readout: $('headline'),
    checksFold: /** @type {HTMLDetailsElement} */ ($('checks-fold')),
    checksTitle: $('checks-title'),
    checksSub: $('checks-sub'),
    checks: $('checks'),
};
const proofFold = /** @type {HTMLDetailsElement} */ ($('proof'));

/** Touch-primary device: phone defaults, touch parameter values, smaller buffer. */
const touchScreen = matchMedia('(pointer: coarse)').matches;
/** Where the physics runs: a worker unless ?worker=0; see remote.js. */
const WORKER_MODE = workerMode();
/**
 * Threaded modules (manifest variants with "threads": true) need
 * SharedArrayBuffer, which only a cross-origin isolated page has, and cores
 * to spare for their pthreads.
 */
const threadsOk = globalThis.crossOriginIsolated === true && typeof SharedArrayBuffer === 'function' &&
    (navigator.hardwareConcurrency || 0) >= 4;
const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');

const state = {
    /** @type {import('./manifest.js').DemoEntry | null} */
    entry: null,
    /** @type {string | null} quality level shown, for demos with variants */
    variant: null,
    /** @type {import('./manifest.js').DemoVariant[]} the levels offered for this demo */
    variants: [],
    /** The level was picked by the page, not the visitor; only then may it drop (WAT-3). */
    variantAuto: true,
    /** @type {import('./runtime.js').Demo | import('./remote.js').RemoteDemo | null} */
    demo: null,
    /** Bumped on every open(), so a slow load that finishes late is dropped. */
    token: 0,
    /** @type {{id: number, dots: number} | null} the water "Look" parameter */
    look: null,
    /** World rectangle on screen, for mapping pointers. */
    view: new Float32Array([0, 0, 1, 1]),
    slowWindows: 0,
    stageVisible: true,
    /** The visitor has touched the canvas once; the hint then stays out of the way. */
    pressed: false,
    /** Under reduced motion, hold on the poster until the visitor presses Play (WEB-8). */
    motionHold: reducedMotion.matches,
    /** @type {AbortController | null} */
    resultAbort: null,
    /** @type {(() => void) | null} */
    retry: null,
    /** The "no smooth water here" notice has been shown once. */
    toldNoWater: false,
};

/* ---- Renderer and feature checks ---------------------------------------- */

/** @type {Renderer | null} */
let renderer = null;
try {
    renderer = new Renderer(els.canvas, {
        // Smooth water may have become unavailable with the new context.
        onRestored: () => updateLook(),
    });
} catch (err) {
    console.error(err);
}

/** Whether the browser can make a WebGL2 context at all (vs. a shader failure). */
function webgl2Exists() {
    try {
        return !!els.canvas.getContext('webgl2');
    } catch {
        return false;
    }
}

const missing = missingFeatures(renderer !== null || webgl2Exists());
/** Why the live demo cannot run here, or null. */
const unsupported = missing
    ? {
        title: 'This browser cannot run the live demo.',
        text: `It needs ${missing}, which this browser does not provide. Current Chrome, Edge, ` +
            'Firefox and Safari (16.4 or newer) all have both. Here is a still of the demo instead.',
    }
    : renderer === null
        ? {
            title: 'The graphics driver could not start the renderer.',
            text: 'WebGL 2 is present but refused the drawing code. Updating the browser or the ' +
                'graphics driver usually fixes this. Here is a still of the demo instead.',
        }
        : null;

/* ---- Loop, input, controls ---------------------------------------------- */

const loop = new FrameLoop({
    draw(frame) {
        if (isValidView(frame.view)) state.view.set(frame.view);
        return renderer ? renderer.draw(frame) : false;
    },
    stats(frame, speed) {
        controls.stats(frame, speed);
        if (bitcheck.counting) showCheckProgress();
    },
    window: onSpeedWindow,
    before(now) {
        autoplay.tick(now);
    },
    cap() {
        return bitcheck.cap();
    },
    peek(frame) {
        bitcheck.frame(frame);
    },
    after(frame, now, running) {
        proof.frame(frame, now, running);
        sound.frame(frame, now, running);
    },
    fail(err) {
        if (state.demo && state.entry) demoFailed(state.demo, state.entry, {}, err);
    },
});
loop.onFirstDraw = () => {
    if (!loop.isPausedBy('motion')) els.poster.classList.add('is-hidden');
};

const input = new PointerInput(els.canvas, {
    view: () => state.view,
    onPress() {
        bitcheck.touched();
        // The canvas takes no focus, and pointerdown is cancelled; drop the
        // focus from the last control used, so Space and R reach the page again.
        const active = document.activeElement;
        if (active instanceof HTMLElement && active !== document.body && inControl(active)) active.blur();
        if (!state.pressed) {
            state.pressed = true;
            hideHint();
        }
    },
    onEvent() {
        // While paused, show what a drag did without starting the clock.
        if (!loop.running) loop.requestDraw();
    },
});

const controls = new Controls({
    tools: $('ctl-tools'),
    toolsMore: $('ctl-tools-more'),
    knobs: $('ctl-knobs'),
    scene: $('ctl-scene'),
    quality: $('ctl-quality'),
    actions: $('ctl-actions'),
    params: $('ctl-params'),
    inside: $('ctl-inside'),
    more: els.more,
    readouts: $('readouts'),
}, {
    scene: (id) => loadScene(id),
    variant(id) {
        if (!state.entry) return;
        open(state.entry, { variant: id, auto: false, carry: captureState() });
    },
    param(p, value, committed) {
        // Inside view toggles change only the picture, never the run.
        if (!p.overlay) bitcheck.touched();
        // "restart" parameters apply at the next demo_init.
        if (p.restart && committed) restartScene();
        if (state.look && p.id === state.look.id) updateLook();
        if (!loop.running) loop.requestDraw();
    },
    tool(t) {
        bitcheck.touched();
        showHint(t.hint || (state.demo ? state.demo.info.hint : ''));
    },
    action() {
        bitcheck.touched();
        if (!loop.running) loop.requestDraw();
    },
});

/* ---- Live proof, bit-for-bit check, autoplay, tilt, sound ----------------- */

const proof = new ProofPanel({
    root: proofFold,
    charts: $('charts'),
    mini: $('mini'),
    miniPlot: $('mini-plot'),
    eqRoot: /** @type {HTMLDetailsElement} */ ($('equations-fold')),
    eqSub: $('equations-sub'),
    equations: $('equations'),
}, () => {
    // Even while running: the stage may scroll away in the same moment, and a
    // requested draw survives the pause that follows.
    if (state.demo) loop.requestDraw();
});

const bitcheck = new BitCheck(() => renderCheck());

const autoplay = new Autoplay({
    ghost: els.ghost,
    canvas: els.canvas,
    view: () => state.view,
    allowed: autoplayAllowed,
    onPress: () => bitcheck.touched(),
});

const sound = new ImpactSound();

const tilt = new Tilt(onTilt, (why) => {
    stopTilt(true);
    notice(why);
});

/**
 * While tilt steers: the parameter, its value before, when the slider last
 * followed, and the timer that moves it to the latest value.
 * @type {{param: import('./runtime.js').ParamInfo, before: number, synced: number, timer: number} | null}
 */
let tiltState = null;

buildLanding(DEMOS);

/* ---- Views and tabs ------------------------------------------------------ */

const tabs = /** @type {HTMLAnchorElement[]} */ ([...document.querySelectorAll('#tabs [role="tab"]')]);

/**
 * Show the landing page (id null) or a demo's page, and mark its tab.
 * @param {string | null} id
 */
function showView(id) {
    document.documentElement.dataset.view = id === null ? 'home' : 'demo';
    $('main').dataset.demo = id || 'all';
    $('main').setAttribute('aria-labelledby', `tab-${id || 'all'}`);
    $('skip').setAttribute('href', id === null ? '#main' : '#panel');
    $('skip').textContent = id === null ? 'Skip to content' : 'Skip to the controls';
    for (const tab of tabs) {
        const on = tab.id === `tab-${id || 'all'}`;
        tab.setAttribute('aria-selected', String(on));
        tab.tabIndex = on ? 0 : -1;
        // Keep the current tab in sight on a narrow screen, without moving the page.
        if (on) {
            const strip = tab.parentElement;
            const left = tab.offsetLeft - (strip.clientWidth - tab.offsetWidth) / 2;
            strip.scrollLeft = Math.max(0, left);
        }
    }
}

// The skip link moves the focus without a new history entry, so Back still
// goes where the visitor came from.
$('skip').addEventListener('click', (e) => {
    e.preventDefault();
    const target = $($('skip').getAttribute('href').slice(1));
    target.focus({ preventScroll: true });
    target.scrollIntoView();
});

// Arrow keys move between tabs; Enter (a link's own) or Space opens one, so
// moving along the strip does not start every demo on the way.
$('tabs').addEventListener('keydown', (e) => {
    const i = tabs.indexOf(/** @type {HTMLAnchorElement} */ (e.target));
    if (i < 0) return;
    const n = tabs.length;
    const to = e.key === 'ArrowRight' ? (i + 1) % n : e.key === 'ArrowLeft' ? (i + n - 1) % n
        : e.key === 'Home' ? 0 : e.key === 'End' ? n - 1 : -1;
    if (e.key === ' ') {
        e.preventDefault();
        tabs[i].click();
    } else if (to >= 0) {
        e.preventDefault();
        tabs[to].focus();
    }
});

/* ---- Opening a demo ------------------------------------------------------ */

/**
 * @typedef {object} OpenOptions
 * @property {string} [variant]  quality level; default depends on the device
 * @property {boolean} [auto]    the page chose the level (may drop it later)
 * @property {{scene: number, seed: number, params: Map<number, number>} | null} [carry]
 *   scene and parameter values to keep, when only the level changes
 * @property {import('./share.js').LinkState | null} [link]
 *   settings from a share link
 */

/**
 * Stop whatever runs, then load and start a demo.
 * @param {import('./manifest.js').DemoEntry} entry
 * @param {OpenOptions} [opts]
 */
async function open(entry, opts = {}) {
    const token = ++state.token;
    // A change of quality level is made inside "More": keep it open then.
    if (state.entry !== entry) setDrawer(false);
    teardown();
    // The same demo again: its automatic or chosen change of quality level.
    const again = state.entry === entry;
    state.entry = entry;
    showView(entry.id);
    resizeCanvas();
    $('demo-title').textContent = entry.title;
    document.title = `${entry.title} · Physics Visualisation`;
    // A demo may arrive before its poster: then the stage stays dark.
    if (entry.poster) els.poster.src = entry.poster;
    else els.poster.removeAttribute('src');
    els.poster.classList.toggle('is-hidden', !entry.poster);
    // Keep the longer summary while it reloads, so the page does not move.
    if (!again) els.ledeText.textContent = entry.blurb;
    els.canvas.setAttribute('aria-label', `Live simulation: ${entry.title}`);
    // If the manifest knows the world's shape, take it now, so the stage does
    // not change height when the module arrives.
    if (typeof entry.aspect === 'number') setAspect(entry.aspect);
    setHint('');
    hideFallback();
    renderAbout(aboutEls, entry, null);

    // Which files: one pair, or one of several quality levels (WAT-1, WAT-2).
    let moduleUrl = entry.module || '';
    let wasmUrl = entry.wasm || '';
    let variantId;
    state.variants = offeredVariants(entry);
    if (state.variants.length) {
        const wanted = opts.variant ||
            (entry.defaultVariant && (touchScreen ? entry.defaultVariant.touch : entry.defaultVariant.mouse));
        const v = state.variants.find((x) => x.id === wanted) || state.variants[0];
        variantId = v.id;
        moduleUrl = v.module;
        wasmUrl = v.wasm;
    }
    state.variant = variantId || null;
    state.variantAuto = opts.auto !== false;
    loadResult(entry, variantId);

    if (unsupported) {
        setStatus('');
        showFallback(unsupported.title, unsupported.text, null);
        return;
    }

    setStatus('Loading…');
    els.bench.classList.add('is-loading');
    let demo;
    try {
        demo = await loadDemo(moduleUrl, wasmUrl, WORKER_MODE);
    } catch (err) {
        if (token === state.token) showLoadError(err, entry, opts);
        return;
    }
    if (token !== state.token) {
        demo.dispose(); // the visitor already moved on
        return;
    }

    let started = false;
    try {
        // Touch defaults first, so "restart" parameters take effect at init.
        if (touchScreen) demo.applyTouchDefaults();
        let scene = demo.scene;
        if (opts.carry) {
            for (const [id, v] of opts.carry.params) demo.setParam(id, v);
            scene = opts.carry.scene;
            demo.seed = opts.carry.seed;
        } else if (opts.link) {
            scene = applyLinkSettings(demo, opts.link);
        }
        started = demo.init(scene);
        if (!started) {
            const first = demo.info.scenes.length ? demo.info.scenes[0].id : 0;
            started = scene !== first && demo.init(first);
        }
    } catch (err) {
        // A trap in the module (out of bounds, stack overflow ...) must not
        // leave the page on "Loading…" for ever.
        console.error(err);
    }
    if (!started) {
        demo.dispose();
        showLoadError(new DemoLoadError('The demo could not load its first scene.', 'init'), entry, opts);
        return;
    }

    state.demo = demo;
    const info = demo.info;
    const w = info.world;
    state.view.set([w.x0, w.y0, w.x1, w.y1]);
    if (renderer) renderer.setDefaultView(w);
    // The manifest's shape wins: a demo may show less than its whole world.
    if (typeof entry.aspect !== 'number') setAspect((w.x1 - w.x0) / (w.y1 - w.y0));

    els.ledeText.textContent = info.summary || entry.blurb;
    els.canvas.setAttribute('aria-label', `Live simulation: ${info.name || entry.title}. ${info.hint}`);
    setHint(toolHint(demo) || info.hint);
    renderAbout(aboutEls, entry, info, (id) => {
        if (state.demo !== demo) return;
        loadScene(id);
        controls.sync();
        els.stage.scrollIntoView({ behavior: reducedMotion.matches ? 'auto' : 'smooth', block: 'start' });
    });
    controls.build(demo, {
        variants: state.variants, variant: state.variant || undefined, auto: state.variantAuto,
        touch: touchScreen,
    });
    state.look = findLook(info);
    updateLook();
    input.attach(demo);
    bitcheck.attach(demo, entry.id);
    bitcheck.started();
    proof.attach(info);
    sound.attach(info);
    autoplay.attach(demo);
    updateExtras();
    setTransportEnabled(true);
    els.bench.classList.remove('is-loading');
    setStatus('');
    state.slowWindows = 0;
    // Where the physics runs, for tests and bug reports: page, worker, or a
    // worker that shares its frames (cross-origin isolated). Set once the
    // demo runs and the stage has its final shape; removed when it stops.
    document.documentElement.dataset.physics = !demo.remote ? 'page' : demo.shared ? 'worker-shared' : 'worker';
    if (demo.remote) {
        demo.onError = (err) => demoFailed(demo, entry, opts, err);
        demo.onSceneFailed = () => {
            if (state.demo !== demo) return;
            notice('That scene could not be loaded.');
            afterRestart();
        };
        // What the first scene set itself (its tool, say) arrives with the
        // worker's first frame: show it then.
        demo.whenSynced(() => {
            if (state.demo !== demo) return;
            bitcheck.confirm();
            controls.sync();
            updateLook();
            const hint = toolHint(demo) || info.hint;
            if (hint !== els.hint.textContent) setHint(hint);
        });
    }

    if (state.motionHold) {
        loop.pause('motion');
        els.play.hidden = false;
    }
    updatePauseButton();
    loop.attach(demo);
}

/**
 * The stage takes the world's shape, within limits; CSSOM writes are allowed
 * by the CSP.
 * @param {number} aspect  width / height
 */
function setAspect(aspect) {
    if (!(aspect > 0)) return;
    els.stage.style.setProperty('--aspect', String(Math.min(2.4, Math.max(1, aspect))));
}

/** Stop the current demo and drop every reference to it (WEB-4). */
function teardown() {
    loop.detach();
    delete document.documentElement.dataset.physics;
    input.attach(null);
    autoplay.attach(null);
    stopTilt(false);
    bitcheck.attach(null, '');
    proof.attach(null);
    sound.attach(null);
    controls.clear();
    if (state.demo) {
        state.demo.dispose();
        state.demo = null;
    }
    if (renderer) {
        renderer.releaseDemoResources();
        renderer.forceDots = false;
    }
    state.look = null;
    if (state.resultAbort) {
        state.resultAbort.abort();
        state.resultAbort = null;
    }
    // A new demo starts running, unless reduced motion holds it.
    loop.resume('user');
    loop.resume('motion');
    els.play.hidden = true;
    els.paused.hidden = true;
    setTransportEnabled(false);
}

/**
 * @param {import('./manifest.js').DemoEntry} entry
 * @param {string | undefined} variantId
 */
function loadResult(entry, variantId) {
    if (state.resultAbort) state.resultAbort.abort();
    const ac = new AbortController();
    state.resultAbort = ac;
    renderResult(resultEls, entry, variantId, ac.signal).catch((err) => {
        if (!ac.signal.aborted) console.warn('results:', err);
    });
}

/** @param {unknown} err @param {import('./manifest.js').DemoEntry} entry @param {OpenOptions} opts */
function showLoadError(err, entry, opts) {
    console.error(err);
    setStatus('');
    const text = err instanceof DemoLoadError && (err.kind === 'abi' || err.kind === 'init')
        ? err.message
        : 'Its files could not be fetched or started. The connection may have dropped.';
    showFallback('This demo could not be loaded.', text, () => open(entry, opts));
}

/**
 * The running demo failed: a trap in its module, or its worker died. Show the
 * error panel with a way to start it again.
 * @param {object} demo
 * @param {import('./manifest.js').DemoEntry} entry
 * @param {OpenOptions} opts
 * @param {unknown} err
 */
function demoFailed(demo, entry, opts, err) {
    if (state.demo !== demo) return;
    teardown();
    if (err instanceof DemoLoadError) {
        showLoadError(err, entry, opts);
        return;
    }
    console.error(err);
    setStatus('');
    showFallback('This demo stopped.',
        'The simulation hit an error and could not go on. Starting it again usually works.',
        () => open(entry, opts));
}

/**
 * The quality levels to offer. A threaded variant ("threads": true) is used
 * only where threads can run (threadsOk); there it takes the place of the
 * level it speeds up (named by "base", or its id without "-mt", or the same
 * label), keeping that level's id and label, so links and results still match.
 * @param {import('./manifest.js').DemoEntry} entry
 * @returns {import('./manifest.js').DemoVariant[]}
 */
function offeredVariants(entry) {
    const all = entry.variants || [];
    /** @type {any[]} */
    const out = all.filter((v) => !(/** @type {any} */ (v)).threads);
    if (!threadsOk) return out;
    for (const t of /** @type {any[]} */ (all)) {
        if (!t.threads) continue;
        const base = typeof t.base === 'string' ? t.base : t.id.replace(/-mt$/, '');
        const i = out.findIndex((v) => v.id === base || v.label === t.label);
        if (i >= 0) out[i] = { ...out[i], module: t.module, wasm: t.wasm, threads: true };
        else out.push(t);
    }
    return out;
}

/** Scene and parameter values, so a change of quality level keeps them. */
function captureState() {
    const demo = state.demo;
    if (!demo) return null;
    const params = new Map();
    for (const p of demo.info.params) {
        const v = demo.getParam(p.id);
        if (Number.isFinite(v)) params.set(p.id, v);
    }
    return { scene: demo.scene, seed: demo.seed, params };
}

/* ---- Scenes, reset, look -------------------------------------------------- */

/** @param {number} id */
function loadScene(id) {
    const demo = state.demo;
    if (!demo) return;
    if (!demo.init(id)) {
        notice('That scene could not be loaded.');
        demo.reset();
    }
    afterRestart();
}

function restartScene() {
    const demo = state.demo;
    if (demo && demo.reset()) afterRestart();
}

function afterRestart() {
    bitcheck.started();
    sound.restart();
    state.slowWindows = 0;
    loop.restartClock();
    loop.requestDraw();
    const demo = state.demo;
    if (!demo) return;
    // At once on this thread; with a worker, once it has loaded the scene,
    // so the values the scene set itself are known.
    demo.whenSynced(() => {
        if (state.demo !== demo) return;
        bitcheck.confirm();
        controls.sync();
        updateLook();
        // A scene may choose its own tool (Empty tank selects Pour): show that
        // tool's hint. When it changed, show it even after the first touch, for
        // a moment, as a tool change does.
        const hint = toolHint(demo) || demo.info.hint;
        if (hint !== els.hint.textContent) showHint(hint);
    });
}

/**
 * The water demo's "Look" choice; dots when it is set to its "Dots" option.
 * Found by name, so the page needs no demo-specific ids.
 * @param {import('./runtime.js').DemoInfo} info
 */
function findLook(info) {
    const p = info.params.find((q) => q.kind === 'choice' && q.name.trim().toLowerCase() === 'look');
    if (!p || !p.options) return null;
    const dots = p.options.findIndex((o) => /dots/i.test(o));
    return dots >= 0 ? { id: p.id, dots } : null;
}

function updateLook() {
    if (!renderer) return;
    const { look, demo } = state;
    // While the context is lost nothing is known about float targets; wait
    // for the restore, which calls this again.
    if (look && demo && !renderer.lost && !renderer.waterSupported &&
        Math.round(demo.getParam(look.id)) !== look.dots) {
        // No float render targets here (DRW-4): ask the demo for dots, so it
        // packs dot-sized particles and no blobs, and show the switch.
        demo.setParam(look.id, look.dots);
        controls.sync();
        if (!state.toldNoWater) {
            state.toldNoWater = true;
            notice('Smooth water is not available on this device, so the water is drawn as dots.');
        }
    }
    renderer.forceDots = !!(look && demo && Math.round(demo.getParam(look.id)) === look.dots);
    loop.requestDraw();
}

/** @param {import('./runtime.js').DemoCore} demo */
function toolHint(demo) {
    const { tool_param: tp, tools } = demo.info;
    if (tp < 0) return '';
    const id = Math.round(demo.getParam(tp));
    const t = tools.find((x) => x.id === id);
    return t && t.hint ? t.hint : '';
}

/* ---- Automatic quality (WAT-3) ------------------------------------------- */

/**
 * Called at the end of each one-second speed window. If the water cannot keep
 * real time for two windows in a row, drop one level and say so. Never step
 * up on its own, and never override a level the visitor picked.
 * @param {number} speed
 */
function onSpeedWindow(speed) {
    const entry = state.entry;
    if (!entry || !state.variants.length || !state.variantAuto || !state.demo) return;
    // The first window holds compilation and warm-up; it says nothing.
    if (loop.meter.windows <= 1) {
        state.slowWindows = 0;
        return;
    }
    state.slowWindows = speed < SLOW_SPEED ? state.slowWindows + 1 : 0;
    if (state.slowWindows < 2) return;
    state.slowWindows = 0;
    const i = state.variants.findIndex((v) => v.id === state.variant);
    if (i <= 0) return; // already the lowest level
    const from = state.variants[i];
    const to = state.variants[i - 1];
    open(entry, { variant: to.id, auto: true, carry: captureState() }).then(() => {
        if (state.entry === entry && state.variant === to.id) {
            notice(`Water switched to ${to.label} quality: ${from.label} could not keep up in real time ` +
                'on this device. To pick a level, open More and use Quality.');
        }
    });
}

/* ---- Pause, reset, step --------------------------------------------------- */

function userPaused() {
    return loop.isPausedBy('user') || loop.isPausedBy('motion');
}

function play() {
    state.motionHold = false;
    els.play.hidden = true;
    els.poster.classList.add('is-hidden');
    loop.resume('motion');
    loop.resume('user');
    updatePauseButton();
}

function togglePause() {
    if (!state.demo) return;
    if (userPaused()) play();
    else {
        loop.pause('user');
        updatePauseButton();
    }
}

function updatePauseButton() {
    const paused = userPaused();
    els.pause.classList.toggle('is-paused', paused);
    const text = els.pause.querySelector('.btn-text');
    if (text) text.textContent = paused ? 'Play' : 'Pause';
    els.step.disabled = !paused || !state.demo;
    // Held on the poster, the Play button says it already.
    els.paused.hidden = !state.demo || !loop.isPausedBy('user');
}

/** @param {boolean} on */
function setTransportEnabled(on) {
    els.pause.disabled = !on;
    els.reset.disabled = !on;
    els.share.disabled = !on;
    els.more.disabled = !on;
    if (!on) els.step.disabled = true;
    els.panel.classList.toggle('is-idle', !on);
}

els.pause.addEventListener('click', togglePause);
els.play.addEventListener('click', play);
els.reset.addEventListener('click', restartScene);
els.step.addEventListener('click', () => loop.step());
els.retry.addEventListener('click', () => { if (state.retry) state.retry(); });

/* ---- "More" and "All charts" ------------------------------------------------- */

/**
 * The panel behind "More": below the controls on a laptop, a sheet on a phone.
 * @param {boolean} open
 */
function setDrawer(open) {
    els.drawer.hidden = !open;
    els.more.setAttribute('aria-expanded', String(open));
}

function closeDrawer() {
    setDrawer(false);
    els.more.focus({ preventScroll: true });
}

els.more.addEventListener('click', () => {
    if (!els.drawer.hidden) {
        closeDrawer();
        return;
    }
    setDrawer(true);
    els.drawer.focus({ preventScroll: true });
    // Below the controls, bring the panel into view; as a sheet over the bottom
    // of the screen, bring the stage up so it shows above the sheet.
    const sheet = getComputedStyle(els.drawer).position === 'fixed';
    (sheet ? els.stage : els.drawer).scrollIntoView({
        block: sheet ? 'start' : 'nearest', behavior: reducedMotion.matches ? 'auto' : 'smooth',
    });
});
els.close.addEventListener('click', closeDrawer);
document.addEventListener('keydown', (e) => {
    if (e.key !== 'Escape' || e.defaultPrevented || els.drawer.hidden) return;
    e.preventDefault();
    closeDrawer();
});

// A click anywhere on the small chart opens every chart; the button is the keyboard's way.
$('mini').addEventListener('click', () => {
    proofFold.open = true;
    proofFold.querySelector('summary').focus({ preventScroll: true });
    proofFold.scrollIntoView({ block: 'nearest', behavior: reducedMotion.matches ? 'auto' : 'smooth' });
});

/* ---- Autoplay --------------------------------------------------------------- */

/**
 * Autoplay plays only in the first scene with the demo's own tool, while the
 * demo runs, never under reduced motion, never while tilt steers it, and
 * never while the bit-for-bit check waits for its step (a touch would change
 * the result it checks).
 */
function autoplayAllowed() {
    const demo = state.demo;
    if (!demo || reducedMotion.matches || state.motionHold || !loop.running) return false;
    if (demo.scene !== demo.firstScene || tiltState || bitcheck.pending) return false;
    const tp = demo.info.tool_param;
    if (tp >= 0) {
        const p = demo.paramById.get(tp);
        if (p && Math.round(demo.getParam(tp)) !== Math.round(p.default)) return false;
    }
    return true;
}

// Any real input stops autoplay before the event reaches the demo (capture
// phase), so the ghost lets go first and never mixes with the visitor's press.
const realInput = () => autoplay.input();
for (const type of ['pointerdown', 'keydown', 'wheel', 'touchstart']) {
    document.addEventListener(type, realInput, { capture: true, passive: true });
}
// A mouse moving over the canvas drives the demo's tool cursor (pointer 0).
els.stage.addEventListener('pointermove', (e) => {
    if (e.pointerType === 'mouse') realInput();
}, { capture: true, passive: true });
reducedMotion.addEventListener('change', () => {
    if (reducedMotion.matches) autoplay.stop();
});

/* ---- Bit-for-bit badge --------------------------------------------------------- */

/** @type {{text: HTMLElement, bar: HTMLElement} | null} the counting view's live parts */
let checkView = null;

const fmtInt = (n) => Math.round(n).toLocaleString('en-US');

function renderCheck() {
    const c = bitcheck;
    const el = els.bitcheck;
    checkView = null;
    if (c.state === 'off' || c.state === 'loading' || !c.ref || !c.group) {
        el.hidden = true;
        el.replaceChildren();
        return;
    }
    const ref = c.ref;
    const target = fmtInt(ref.steps);
    const pieces = c.group.count;
    const runButton = (label) => h('button', { type: 'button', class: 'btn btn--small', onclick: runCheck }, label);
    const kicker = h('p', { class: 'bitcheck-kicker' }, 'Bit-for-bit check');
    let parts;
    if (c.state === 'counting') {
        const text = h('span', { class: 'num' });
        const bar = h('span', { class: 'bitcheck-fill' });
        checkView = { text, bar };
        parts = [kicker,
            h('p', { class: 'bitcheck-text' }, 'Step ', text, ` of ${target}. Then the state hash is compared with the native engine's.`),
            h('span', { class: 'bitcheck-bar', 'aria-hidden': 'true' }, bar)];
    } else if (c.state === 'match') {
        parts = [
            h('p', { class: 'bitcheck-verdict' }, h('span', { class: 'badge badge--pass' }, 'Pass'),
                ' Same result as the native engine, bit for bit'),
            h('p', { class: 'bitcheck-text' }, `State hash after ${target} steps: `,
                h('span', { class: 'num' }, hashHex(c.got, pieces)),
                `, exactly what the native build computed${ref.commit ? ` (commit ${ref.commit.slice(0, 7)})` : ''}.`)];
    } else if (c.state === 'mismatch') {
        parts = [
            h('p', { class: 'bitcheck-verdict' }, h('span', { class: 'badge badge--fail' }, 'Fail'),
                ' Not the same as the native engine'),
            h('p', { class: 'bitcheck-text' }, `After ${target} steps this browser has `,
                h('span', { class: 'num' }, hashHex(c.got, pieces)), ', the native build ',
                h('span', { class: 'num' }, hashHex(ref.hash, pieces)),
                '. The engine is meant to repeat exactly, so this is a real difference worth reporting.'),
            runButton('Run it again')];
    } else if (c.state === 'missed') {
        parts = [kicker,
            h('p', { class: 'bitcheck-text' }, `The run went past step ${target} before its hash could be read.`),
            runButton('Run the check')];
    } else {
        parts = [kicker,
            h('p', { class: 'bitcheck-text' },
                `Compares the state after ${target} steps with the native engine's. `, c.reason),
            runButton('Run the check')];
    }
    el.replaceChildren(...parts);
    el.dataset.state = c.state;
    // A live region that is busy is not read out at every step; the verdict is.
    el.setAttribute('aria-busy', String(c.state === 'counting'));
    el.hidden = false;
    if (checkView) showCheckProgress();
}

function showCheckProgress() {
    const c = bitcheck;
    if (!checkView || !c.ref) return;
    const text = fmtInt(c.steps);
    if (checkView.text.textContent !== text) checkView.text.textContent = text;
    // CSSOM writes are allowed by the CSP.
    checkView.bar.style.setProperty('--fill', `${Math.min(100, (100 * c.steps) / c.ref.steps).toFixed(1)}%`);
}

/** Restart the first scene exactly as the native test does: default settings, seed 1. */
function runCheck() {
    const demo = state.demo;
    if (!demo) return;
    stopTilt(true);
    for (const p of demo.info.params) {
        if (!p.overlay) demo.setParam(p.id, p.default);
    }
    demo.seed = SEED;
    play();
    loadScene(demo.firstScene);
    const hint = toolHint(demo) || demo.info.hint;
    if (hint) showHint(hint);
}

/* ---- Share, sound, tilt ----------------------------------------------------------- */

/** Show the extra buttons a demo can use. */
function updateExtras() {
    const demo = state.demo;
    els.sound.hidden = !sound.available;
    setPressed(els.sound, sound.enabled, sound.enabled ? 'Sound on' : 'Sound off');
    const tp = demo ? tiltParamOf(demo.info) : null;
    els.tilt.hidden = !tp || !tiltPossible();
    if (tp) {
        const label = /tilt/i.test(tp.name) ? 'Tilt to pour' : 'Tilt to steer';
        setPressed(els.tilt, !!tiltState, label);
    }
}

/** @param {HTMLButtonElement} b @param {boolean} on @param {string} text */
function setPressed(b, on, text) {
    b.setAttribute('aria-pressed', String(on));
    const t = b.querySelector('.btn-text');
    if (t) t.textContent = text;
}

/**
 * The parameter tilt steers: a range in degrees named for tilt or gravity's
 * direction ("Gravity tilt" of the water, "Gravity direction" of the circles).
 * @param {import('./runtime.js').DemoInfo} info
 */
function tiltParamOf(info) {
    return info.params.find((p) => p.kind === 'range' && /°|deg/i.test(p.unit || '') &&
        /tilt|gravity direction/i.test(p.name)) || null;
}

/** @param {number} angle  degrees from straight down, smoothed */
function onTilt(angle) {
    const demo = state.demo;
    if (!demo || !tiltState) return;
    const p = tiltState.param;
    const v = Math.min(p.max, Math.max(p.min, angle));
    demo.setParam(p.id, v);
    bitcheck.touched();
    syncTiltSlider();
    if (!loop.running) loop.requestDraw();
}

/**
 * The slider follows the tilt at most every 150 ms (writing the DOM at every
 * reading is wasted work), and always ends on the latest value: a sensor that
 * stops changing sends nothing more, so a value held back here would stay
 * wrong on screen.
 */
function syncTiltSlider() {
    const ts = tiltState;
    if (!ts || ts.timer) return;
    const wait = ts.synced + 150 - performance.now();
    if (wait <= 0) {
        ts.synced = performance.now();
        controls.sync();
        return;
    }
    ts.timer = window.setTimeout(() => {
        ts.timer = 0;
        if (tiltState !== ts) return;
        ts.synced = performance.now();
        controls.sync();
    }, wait);
}

/** @param {boolean} restore  put the parameter back as it was before tilting */
function stopTilt(restore) {
    if (!tiltState) return;
    tilt.disable();
    clearTimeout(tiltState.timer);
    const demo = state.demo;
    if (restore && demo && Number.isFinite(tiltState.before)) {
        demo.setParam(tiltState.param.id, tiltState.before);
        controls.sync();
    }
    tiltState = null;
    updateExtras();
}

els.tilt.addEventListener('click', async () => {
    const demo = state.demo;
    if (!demo) return;
    if (tiltState) {
        stopTilt(true);
        return;
    }
    const param = tiltParamOf(demo.info);
    if (!param) return;
    // Permission must be asked inside the tap, before anything else awaits.
    const answer = await tilt.enable();
    if (state.demo !== demo) {
        tilt.disable();
        return;
    }
    if (answer !== 'ok') {
        notice(answer === 'denied'
            ? 'Tilt needs permission to read the motion sensors. You can allow it in the browser settings.'
            : 'This device cannot report its tilt.');
        return;
    }
    tiltState = { param, before: demo.getParam(param.id), synced: 0, timer: 0 };
    autoplay.stop();
    updateExtras();
});

els.sound.addEventListener('click', () => {
    sound.setEnabled(!sound.enabled);
    updateExtras();
});

els.share.addEventListener('click', async () => {
    const demo = state.demo, entry = state.entry;
    if (!demo || !entry) return;
    const url = shareUrl(demo, entry.id, { variant: state.variantAuto ? null : state.variant });
    // The address bar shows the link too; replaceState fires no hashchange.
    history.replaceState(null, '', url);
    const ok = await copyText(url);
    notice(ok ? 'Link copied. It opens this demo with this scene and these settings.'
        : 'The link is in the address bar: copy it from there.');
});

/* ---- Keyboard (WEB-6) ---------------------------------------------------- */

/** True if keys typed now belong to a focused control, not to the page. */
function inControl(target) {
    return target instanceof Element && !!target.closest(
        'input, select, textarea, button, a[href], summary, [contenteditable=""], [contenteditable="true"], ' +
        '[role="switch"], [role="slider"], [role="button"]');
}

document.addEventListener('keydown', (e) => {
    if (e.defaultPrevented || e.ctrlKey || e.metaKey || e.altKey) return;
    if (inControl(e.target) || !state.demo) return;
    if (e.key === ' ' || e.key === 'Spacebar') {
        // Space also scrolls the page; take it only while the demo is on screen.
        if (!state.stageVisible || e.repeat) return;
        e.preventDefault();
        togglePause();
    } else if (e.key === 'r' || e.key === 'R') {
        if (e.repeat) return;
        e.preventDefault();
        restartScene();
    } else if (e.key === '.') {
        if (loop.running || state.motionHold) return;
        e.preventDefault();
        loop.step();
    }
});

/* ---- Hint, status, notices, fallback --------------------------------------- */

let hintTimer = 0;

/** Set the hint over the canvas; shown until the first touch. @param {string} text */
function setHint(text) {
    clearTimeout(hintTimer);
    els.hint.textContent = text;
    els.hint.classList.toggle('is-hidden', !text || state.pressed);
}

/** Show a hint again for a moment (after a tool change). @param {string} text */
function showHint(text) {
    clearTimeout(hintTimer);
    els.hint.textContent = text;
    els.hint.classList.toggle('is-hidden', !text);
    if (text && state.pressed) hintTimer = window.setTimeout(hideHint, 3500);
}

function hideHint() {
    clearTimeout(hintTimer);
    els.hint.classList.add('is-hidden');
}

/** @param {string} text */
function setStatus(text) {
    els.status.textContent = text;
    els.status.hidden = !text;
}

let noticeTimer = 0;

/** A short message over the canvas that fades by itself. @param {string} text */
function notice(text) {
    clearTimeout(noticeTimer);
    els.notice.textContent = text;
    els.notice.classList.add('is-visible');
    noticeTimer = window.setTimeout(() => els.notice.classList.remove('is-visible'), 9000);
}

/**
 * @param {string} title
 * @param {string} text
 * @param {(() => void) | null} retry
 */
function showFallback(title, text, retry) {
    els.fallbackTitle.textContent = title;
    els.fallbackText.textContent = text;
    els.retry.hidden = !retry;
    state.retry = retry;
    els.fallback.hidden = false;
    els.bench.classList.remove('is-loading');
    els.bench.classList.add('is-unavailable');
    if (els.poster.getAttribute('src')) els.poster.classList.remove('is-hidden');
}

function hideFallback() {
    els.fallback.hidden = true;
    els.bench.classList.remove('is-unavailable');
    state.retry = null;
}

/* ---- Size, visibility ------------------------------------------------------ */

function resizeCanvas() {
    if (!renderer) return;
    const w = els.canvas.clientWidth;
    const h = els.canvas.clientHeight;
    if (w === 0 || h === 0) return;
    const size = bufferSize(w, h, window.devicePixelRatio || 1, touchScreen);
    if (renderer.setSize(size.width, size.height)) loop.requestDraw();
}

new ResizeObserver(resizeCanvas).observe(els.canvas);
// Zooming or moving to another screen changes the pixel ratio but not the CSS size.
window.addEventListener('resize', resizeCanvas);

// Pause while the tab is hidden or the canvas is scrolled away (WEB-5).
document.addEventListener('visibilitychange', () => {
    if (document.hidden) loop.pause('hidden');
    else loop.resume('hidden');
});
if (document.hidden) loop.pause('hidden');

new IntersectionObserver((entries) => {
    for (const en of entries) {
        state.stageVisible = en.isIntersecting;
        if (en.isIntersecting) loop.resume('offscreen');
        else loop.pause('offscreen');
    }
}, { threshold: 0 }).observe(els.stage);

/* ---- Routing (WEB-2) -------------------------------------------------------- */

/**
 * Open the demo the hash names. Anything else (empty, #demos, #about) is the
 * landing page, except an anchor inside the demo that is showing (#panel).
 */
function route() {
    const hash = location.hash;
    const id = demoIdFromHash(hash, DEMOS);
    const { link } = parseHash(hash);
    if (id === null) {
        const target = hash.length > 1 ? document.getElementById(hash.slice(1)) : null;
        if (state.entry && target && $('view-demo').contains(target)) return;
        openHome(target);
        return;
    }
    const entry = findDemo(id);
    if (!entry) return;
    if (state.entry && state.entry.id === id) {
        // The same demo with new settings: apply them without reloading it,
        // unless they ask for another quality level.
        if (!link || !state.demo) return;
        if (link.variant && state.variants.length && link.variant !== state.variant) {
            open(entry, { variant: link.variant, auto: false, link });
            return;
        }
        const demo = state.demo;
        for (const p of demo.info.params) {
            const d = touchScreen && typeof p.touch === 'number' ? p.touch : p.default;
            demo.setParam(p.id, d);
        }
        const scene = applyLinkSettings(demo, link);
        loadScene(scene);
        return;
    }
    const known = link && link.variant && offeredVariants(entry).some((v) => v.id === link.variant);
    open(entry, known ? { variant: link.variant, auto: false, link } : { link });
}

/**
 * Set a share link's parameters and seed on a demo; returns the scene to load.
 * @param {import('./runtime.js').DemoCore} demo
 * @param {import('./share.js').LinkState} link
 */
function applyLinkSettings(demo, link) {
    for (const [id, v] of link.params) {
        if (demo.paramById.has(id)) demo.setParam(id, v);
    }
    demo.seed = link.seed !== null ? link.seed : SEED;
    if (link.scene !== null && demo.info.scenes.some((s) => s.id === link.scene)) return link.scene;
    return demo.firstScene;
}

/** The title the page came with, for the landing page. */
const HOME_TITLE = document.title;

/**
 * Stop any demo and show the landing page, at its anchor if the hash names one.
 * @param {HTMLElement | null} target
 */
function openHome(target) {
    const left = state.entry !== null;
    if (left) {
        state.token++; // drop a load still on its way
        teardown();
        state.entry = null;
        state.variant = null;
        state.variants = [];
        setStatus('');
        hideFallback();
        setDrawer(false);
        els.notice.classList.remove('is-visible');
    }
    document.title = HOME_TITLE;
    showView(null);
    if (target) target.scrollIntoView();
    else if (left) window.scrollTo({ top: 0, behavior: 'instant' });
}

window.addEventListener('hashchange', () => {
    const before = state.entry;
    route();
    if (!state.entry || state.entry === before) return;
    // From the landing page the demo starts at the top; between demos, bring
    // the stage back if it is out of sight.
    if (!before) window.scrollTo({ top: 0, behavior: 'instant' });
    else if (!state.stageVisible) {
        els.stage.scrollIntoView({ behavior: reducedMotion.matches ? 'auto' : 'smooth', block: 'start' });
    }
});

setTransportEnabled(false);
resizeCanvas();
route();
