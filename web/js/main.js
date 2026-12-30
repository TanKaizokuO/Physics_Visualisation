/**
 * @file The page: routing, switching demos, and the glue between the loop,
 * the renderer, pointer input and the controls.
 *
 * Module map:
 *   manifest.js   which demos exist and where their files are
 *   runtime.js    load one Emscripten module; wrap the nine C functions
 *   abi.js        read DemoFrame/DemoLayer out of wasm memory
 *   loop.js       requestAnimationFrame loop, time cap, budget, speed
 *   input.js      pointer events -> demo_pointer, in world units
 *   render/       WebGL2 renderer for any frame, plus smooth water
 *   ui.js         controls built from demo_info, picker, about panel
 *   results.js    the measured headline result from results/*.json
 *   support.js    WebAssembly SIMD check for the fallback
 */
import { DEMOS, DEFAULT_DEMO, findDemo } from './manifest.js';
import { Demo, DemoLoadError } from './runtime.js';
import { FrameLoop } from './loop.js';
import { PointerInput } from './input.js';
import { Renderer } from './render/renderer.js';
import { Controls, buildPicker, renderAbout, renderResult, demoIdFromHash, SLOW_SPEED } from './ui.js';
import { bufferSize, isValidView } from './viewport.js';
import { missingFeatures } from './support.js';

/** @param {string} id */
const $ = (id) => /** @type {HTMLElement} */ (document.getElementById(id));

const els = {
    stage: $('stage'),
    canvas: /** @type {HTMLCanvasElement} */ ($('view')),
    poster: /** @type {HTMLImageElement} */ ($('poster')),
    ledeName: $('lede-name'),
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
};

const aboutEls = {
    title: $('about-name'),
    body: $('about-body'),
    source: /** @type {HTMLAnchorElement} */ ($('about-source')),
    result: $('result'),
};

/** Touch-primary device: phone defaults, touch parameter values, smaller buffer. */
const touchScreen = matchMedia('(pointer: coarse)').matches;
const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');

const state = {
    /** @type {import('./manifest.js').DemoEntry | null} */
    entry: null,
    /** @type {string | null} quality level shown, for demos with variants */
    variant: null,
    /** The level was picked by the page, not the visitor; only then may it drop (WAT-3). */
    variantAuto: true,
    /** @type {Demo | null} */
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

document.documentElement.classList.remove('no-js');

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
    },
    window: onSpeedWindow,
});
loop.onFirstDraw = () => {
    if (!loop.isPausedBy('motion')) els.poster.classList.add('is-hidden');
};

const input = new PointerInput(els.canvas, {
    view: () => state.view,
    onPress() {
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
    scene: $('ctl-scene'),
    quality: $('ctl-quality'),
    actions: $('ctl-actions'),
    params: $('ctl-params'),
    more: /** @type {HTMLButtonElement} */ ($('btn-more')),
    readouts: $('readouts'),
}, {
    scene: (id) => loadScene(id),
    variant(id) {
        if (!state.entry) return;
        open(state.entry, { variant: id, auto: false, carry: captureState() });
    },
    param(p, value, committed) {
        // "restart" parameters apply at the next demo_init.
        if (p.restart && committed) restartScene();
        if (state.look && p.id === state.look.id) updateLook();
        if (!loop.running) loop.requestDraw();
    },
    tool(t) {
        showHint(t.hint || (state.demo ? state.demo.info.hint : ''));
    },
    action() {
        if (!loop.running) loop.requestDraw();
    },
});

const markCard = buildPicker($('cards'), DEMOS);

/* ---- Opening a demo ------------------------------------------------------ */

/**
 * @typedef {object} OpenOptions
 * @property {string} [variant]  quality level; default depends on the device
 * @property {boolean} [auto]    the page chose the level (may drop it later)
 * @property {{scene: number, params: Map<number, number>} | null} [carry]
 *   scene and parameter values to keep, when only the level changes
 */

/**
 * Stop whatever runs, then load and start a demo.
 * @param {import('./manifest.js').DemoEntry} entry
 * @param {OpenOptions} [opts]
 */
async function open(entry, opts = {}) {
    const token = ++state.token;
    teardown();
    state.entry = entry;
    markCard(entry.id);
    document.title = `${entry.title} · Physics Lab`;
    els.poster.src = entry.poster;
    els.poster.classList.remove('is-hidden');
    els.ledeName.textContent = entry.title;
    els.ledeText.textContent = entry.blurb;
    els.canvas.setAttribute('aria-label', `Live simulation: ${entry.title}`);
    setHint('');
    hideFallback();
    renderAbout(aboutEls, entry, null);

    // Which files: one pair, or one of several quality levels (WAT-1, WAT-2).
    let moduleUrl = entry.module || '';
    let wasmUrl = entry.wasm || '';
    let variantId;
    if (entry.variants && entry.variants.length) {
        const wanted = opts.variant ||
            (entry.defaultVariant && (touchScreen ? entry.defaultVariant.touch : entry.defaultVariant.mouse));
        const v = entry.variants.find((x) => x.id === wanted) || entry.variants[0];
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
    /** @type {Demo} */
    let demo;
    try {
        demo = await Demo.load(moduleUrl, wasmUrl);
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
    // The stage takes the world's shape; CSSOM writes are allowed by the CSP.
    const aspect = (w.x1 - w.x0) / (w.y1 - w.y0);
    els.stage.style.setProperty('--aspect', String(Math.min(2.4, Math.max(1, aspect))));

    els.ledeName.textContent = info.name || entry.title;
    els.ledeText.textContent = info.summary || entry.blurb;
    els.canvas.setAttribute('aria-label', `Live simulation: ${info.name || entry.title}. ${info.hint}`);
    setHint(toolHint(demo) || info.hint);
    renderAbout(aboutEls, entry, info);
    controls.build(demo, {
        variants: entry.variants, variant: state.variant || undefined, auto: state.variantAuto,
        touch: touchScreen,
    });
    state.look = findLook(info);
    updateLook();
    input.attach(demo);
    setTransportEnabled(true);
    setStatus('');
    state.slowWindows = 0;

    if (state.motionHold) {
        loop.pause('motion');
        els.play.hidden = false;
    }
    updatePauseButton();
    loop.attach(demo);
}

/** Stop the current demo and drop every reference to it (WEB-4). */
function teardown() {
    loop.detach();
    input.attach(null);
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
    renderResult(aboutEls.result, entry, variantId, ac.signal).catch((err) => {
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

/** Scene and parameter values, so a change of quality level keeps them. */
function captureState() {
    const demo = state.demo;
    if (!demo) return null;
    const params = new Map();
    for (const p of demo.info.params) {
        const v = demo.getParam(p.id);
        if (Number.isFinite(v)) params.set(p.id, v);
    }
    return { scene: demo.scene, params };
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
    controls.sync();
    updateLook();
    // A scene may choose its own tool (Empty tank selects Pour): show that
    // tool's hint. When it changed, show it even after the first touch, for
    // a moment, as a tool change does.
    const demo = state.demo;
    if (demo) {
        const hint = toolHint(demo) || demo.info.hint;
        if (hint !== els.hint.textContent) showHint(hint);
    }
    state.slowWindows = 0;
    loop.restartClock();
    loop.requestDraw();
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

/** @param {Demo} demo */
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
    if (!entry || !entry.variants || !state.variantAuto || !state.demo) return;
    // The first window holds compilation and warm-up; it says nothing.
    if (loop.meter.windows <= 1) {
        state.slowWindows = 0;
        return;
    }
    state.slowWindows = speed < SLOW_SPEED ? state.slowWindows + 1 : 0;
    if (state.slowWindows < 2) return;
    state.slowWindows = 0;
    const i = entry.variants.findIndex((v) => v.id === state.variant);
    if (i <= 0) return; // already the lowest level
    const from = entry.variants[i];
    const to = entry.variants[i - 1];
    open(entry, { variant: to.id, auto: true, carry: captureState() }).then(() => {
        if (state.entry === entry && state.variant === to.id) {
            notice(`Water switched to ${to.label} quality: ${from.label} could not keep up in real time ` +
                'on this device. You can pick any level under Quality.');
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
}

/** @param {boolean} on */
function setTransportEnabled(on) {
    els.pause.disabled = !on;
    els.reset.disabled = !on;
    if (!on) els.step.disabled = true;
    els.panel.classList.toggle('is-idle', !on);
}

els.pause.addEventListener('click', togglePause);
els.play.addEventListener('click', play);
els.reset.addEventListener('click', restartScene);
els.step.addEventListener('click', () => loop.step());
els.retry.addEventListener('click', () => { if (state.retry) state.retry(); });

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
    els.poster.classList.remove('is-hidden');
}

function hideFallback() {
    els.fallback.hidden = true;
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
 * Open the demo the hash names. In-page anchors (#about, #demos) keep the
 * current demo; an empty hash means the default one, so Back returns to it.
 */
function route() {
    const hash = location.hash;
    let id = demoIdFromHash(hash, DEMOS);
    if (id === null) {
        if (hash && hash !== '#' && state.entry) return;
        id = DEFAULT_DEMO;
    }
    if (state.entry && state.entry.id === id) return;
    const entry = findDemo(id);
    if (entry) open(entry);
}

window.addEventListener('hashchange', () => {
    const before = state.entry;
    route();
    if (state.entry !== before && !state.stageVisible) {
        els.stage.scrollIntoView({ behavior: reducedMotion.matches ? 'auto' : 'smooth', block: 'start' });
    }
});

setTransportEnabled(false);
resizeCanvas();
route();
