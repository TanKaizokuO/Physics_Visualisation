/**
 * @file Loading one demo module and talking to it.
 *
 * A demo is an Emscripten ES module (see CLAUDE.md, "WebAssembly modules")
 * whose default export is the factory `createDemo`. This file imports it,
 * checks the interface version, parses its self-description, and wraps the
 * nine C functions of shared/demo.h in a small class. The worker uses the
 * same loading code, and RemoteDemo in remote.js shares DemoCore below.
 */
import { DEMO_ABI, FrameReader } from './abi.js';

/** Every demo starts from this seed, so a reset repeats the same start. */
export const SEED = 1;

/** Raised when a module cannot be used; `kind` says why, for the message. */
export class DemoLoadError extends Error {
    /**
     * @param {string} message
     * @param {'network'|'abi'|'info'|'init'} kind
     */
    constructor(message, kind) {
        super(message);
        this.name = 'DemoLoadError';
        this.kind = kind;
    }
}

/**
 * @typedef {object} ParamInfo
 * @property {number} id
 * @property {string} name
 * @property {'range'|'choice'|'toggle'} kind
 * @property {string} [unit]
 * @property {number} [min]
 * @property {number} [max]
 * @property {number} [step]
 * @property {number} default
 * @property {boolean} [restart]   changing it restarts the scene
 * @property {number} [touch]      default on touch screens
 * @property {string[]} [options]  choice only
 * @property {boolean} overlay     toggle shown under "Inside view" (since version 2)
 */

/**
 * One chart's text, from the info's "charts" list; DemoChart.info indexes it.
 * @typedef {object} ChartInfo
 * @property {string} title
 * @property {string} x        x-axis label
 * @property {string} y        y-axis label
 * @property {string[]} series names of series 0 (measured) and 1 (reference)
 */

/**
 * An equation card: plain Unicode text and the metrics shown live with it.
 * @typedef {object} EquationInfo
 * @property {string} text
 * @property {number[]} metrics  indexes into the info's "metrics"
 */

/**
 * Pointer keyframes the page plays while the visitor is idle.
 * @typedef {object} AutoplayInfo
 * @property {number} loop_s  length of one loop, seconds
 * @property {{t: number, x: number, y: number, b: number}[]} keys  t never decreases
 */

/**
 * The parsed demo_info JSON (format in shared/demo.h), with every list
 * present, so the page never has to check.
 * @typedef {object} DemoInfo
 * @property {number} abi
 * @property {string} id
 * @property {string} name
 * @property {string} summary
 * @property {string} hint
 * @property {string} about
 * @property {{x0: number, y0: number, x1: number, y1: number}} world
 * @property {{id: number, name: string, laptop_only: boolean}[]} scenes
 *   laptop_only: hidden on touch-primary devices (the circles' big pile)
 * @property {ParamInfo[]} params
 * @property {number} tool_param  -1 if the demo has no tools
 * @property {{id: number, name: string, hint?: string}[]} tools
 * @property {{id: number, name: string}[]} actions
 * @property {{name: string, unit?: string}[]} metrics
 * @property {ChartInfo[]} charts         [] when the demo has none
 * @property {EquationInfo[]} equations   [] when the demo has none
 * @property {AutoplayInfo | null} autoplay
 */

/**
 * What every demo has, wherever its module runs: the parsed description, the
 * scene and seed, and the parameter list. Demo (below) runs the module on the
 * page's thread; RemoteDemo, in web/js/remote.js, runs it in a worker.
 */
export class DemoCore {
    /**
     * @param {number} abi        what demo_abi() returned
     * @param {() => string} infoText  reads the demo_info() JSON
     * @throws {DemoLoadError}
     */
    constructor(abi, infoText) {
        if (abi !== DEMO_ABI) {
            throw new DemoLoadError(
                `This demo uses interface version ${abi}; this page understands version ${DEMO_ABI}.`, 'abi');
        }
        let raw;
        try {
            raw = JSON.parse(infoText());
        } catch (err) {
            throw new DemoLoadError(`The demo's description is not valid JSON: ${errorText(err)}`, 'info');
        }
        /** @type {DemoInfo} */
        this.info = normalizeInfo(raw);
        this.scene = this.info.scenes.length ? this.info.scenes[0].id : 0;
        /** Seed for every init; a share link may choose another. */
        this.seed = SEED;
        /** @type {Map<number, ParamInfo>} */
        this.paramById = new Map(this.info.params.map((p) => [p.id, p]));
    }

    /** True when the module runs in a worker (RemoteDemo). */
    get remote() {
        return false;
    }

    /**
     * Set every parameter that has a "touch" default. Call before the first
     * init on touch-primary devices, so restart parameters take effect too.
     */
    applyTouchDefaults() {
        for (const p of this.info.params) {
            if (typeof p.touch === 'number' && Number.isFinite(p.touch)) this.setParam(p.id, p.touch);
        }
    }

    /** The first scene, the one autoplay and the bit-for-bit check use. */
    get firstScene() {
        return this.info.scenes.length ? this.info.scenes[0].id : 0;
    }

    /** Reload the current scene. */
    reset() {
        return this.init(this.scene);
    }

    /**
     * Run `fn` once the module has seen every call made so far, so values a
     * scene sets (its tool, say) can be read with getParam. Here at once; a
     * RemoteDemo waits for the worker's answer.
     * @param {() => void} fn
     */
    whenSynced(fn) {
        fn();
    }

    // Subclasses provide init(scene) -> boolean, setParam, getParam, pointer,
    // action and dispose, with the meanings of shared/demo.h.
}

/**
 * One running instance of a demo module, on the page's own thread.
 *
 * Dropping the last reference to it (and to `module`) frees its WebAssembly
 * memory; dispose() makes sure this object holds none (WEB-4).
 */
export class Demo extends DemoCore {
    /**
     * Import a module and instantiate it.
     * @param {string} moduleUrl  path of the .mjs, relative to the page
     * @param {string} wasmUrl    path of the .wasm, relative to the page
     * @returns {Promise<Demo>}
     * @throws {DemoLoadError}
     */
    static async load(moduleUrl, wasmUrl) {
        // import() resolves relative to *this* file, so make both URLs absolute
        // against the page first. The manifest's paths are page-relative.
        const module = await instantiate(new URL(moduleUrl, document.baseURI).href,
            new URL(wasmUrl, document.baseURI).href, moduleUrl, wasmUrl);
        return new Demo(module);
    }

    /**
     * @param {any} module  the instantiated Emscripten module
     * @throws {DemoLoadError}
     */
    constructor(module) {
        super(module._demo_abi(), () => module.UTF8ToString(module._demo_info()));
        this.module = module;
        // Memory never grows (MEM-1), so these views stay valid.
        this.reader = new FrameReader(heapBuffer(module));
    }

    /**
     * Load a scene from scratch (also the reset).
     * @param {number} scene
     * @returns {boolean}
     */
    init(scene) {
        const ok = this.module._demo_init(this.seed >>> 0, scene | 0) !== 0;
        if (ok) this.scene = scene | 0;
        return ok;
    }

    /**
     * @param {number} seconds    simulated time wanted, capped at 1/30 s
     * @param {number} budgetMs   wall time allowed
     * @returns {number} simulated seconds
     */
    advance(seconds, budgetMs) {
        return this.module._demo_advance(seconds, budgetMs);
    }

    /**
     * @param {number} id       0 = mouse or first finger
     * @param {number} x        world units
     * @param {number} y        world units, y up
     * @param {number} buttons  DEMO_BUTTON_*
     */
    pointer(id, x, y, buttons) {
        this.module._demo_pointer(id, x, y, buttons);
    }

    /** @param {number} id @param {number} value */
    setParam(id, value) {
        this.module._demo_set_param(id, value);
    }

    /** @param {number} id @returns {number} NaN if unknown */
    getParam(id) {
        return this.module._demo_get_param(id);
    }

    /** @param {number} id */
    action(id) {
        this.module._demo_action(id);
    }

    /**
     * The frame for this moment. Draw it before the next call into the demo.
     * @returns {import('./abi.js').FrameView}
     */
    frame() {
        return this.reader.read(this.module._demo_frame());
    }

    /** Drop the module so its memory can be collected. */
    dispose() {
        this.module = null;
        this.reader = null;
    }
}

/**
 * Import an Emscripten module and instantiate it: on the page, or in the
 * worker, web/js/worker.js, which shares this code.
 * @param {string} moduleHref  absolute URL of the .mjs
 * @param {string} wasmHref    absolute URL of the .wasm
 * @param {string} [moduleName]  for messages
 * @param {string} [wasmName]
 * @returns {Promise<any>} the module
 * @throws {DemoLoadError}
 */
export async function instantiate(moduleHref, wasmHref, moduleName = moduleHref, wasmName = wasmHref) {
    let factory;
    try {
        const ns = await import(moduleHref);
        factory = ns.default;
    } catch (err) {
        throw new DemoLoadError(`Could not load ${moduleName}: ${errorText(err)}`, 'network');
    }
    if (typeof factory !== 'function') {
        throw new DemoLoadError(`${moduleName} has no default export createDemo`, 'network');
    }
    try {
        return await factory({
            // The site builder renames the .wasm with a content hash, so
            // never let Emscripten guess its location.
            locateFile: (path) => (path.endsWith('.wasm') ? wasmHref : new URL(path, moduleHref).href),
        });
    } catch (err) {
        throw new DemoLoadError(`Could not start ${wasmName}: ${errorText(err)}`, 'network');
    }
}

/** The module's memory (it never grows, MEM-1). @param {any} module */
export function heapBuffer(module) {
    return (module.HEAPU8 || module.HEAPF32).buffer;
}

/** @param {unknown} err */
export function errorText(err) {
    return err instanceof Error ? err.message : String(err);
}

const num = (v, d) => (typeof v === 'number' && Number.isFinite(v) ? v : d);
const str = (v, d = '') => (typeof v === 'string' ? v : d);
const list = (v) => (Array.isArray(v) ? v : []);

/**
 * Fill in defaults so the UI can trust every field. Unknown keys are kept.
 * @param {any} raw
 * @returns {DemoInfo}
 */
export function normalizeInfo(raw) {
    if (!raw || typeof raw !== 'object') throw new DemoLoadError('The demo description is empty.', 'info');
    const w = raw.world && typeof raw.world === 'object' ? raw.world : {};
    const world = { x0: num(w.x0, 0), y0: num(w.y0, 0), x1: num(w.x1, 1), y1: num(w.y1, 1) };
    if (!(world.x1 > world.x0 && world.y1 > world.y0)) Object.assign(world, { x0: 0, y0: 0, x1: 1, y1: 1 });

    const params = list(raw.params)
        .filter((p) => p && Number.isInteger(p.id) && ['range', 'choice', 'toggle'].includes(p.kind))
        .map((p) => {
            /** @type {ParamInfo} */
            const q = { ...p, name: str(p.name, `Parameter ${p.id}`), default: num(p.default, 0) };
            if (p.kind === 'range') {
                q.min = num(p.min, 0);
                q.max = num(p.max, 1);
                q.step = num(p.step, (q.max - q.min) / 100) || 0.01;
                q.unit = str(p.unit);
            } else if (p.kind === 'choice') {
                q.options = list(p.options).map((o) => String(o));
            }
            q.restart = p.restart === true;
            q.overlay = p.overlay === true && p.kind === 'toggle';
            return q;
        });
    const metrics = list(raw.metrics).map((m) => ({ name: str(m && m.name, ''), unit: str(m && m.unit) }));

    return {
        ...raw,
        abi: num(raw.abi, 0),
        id: str(raw.id),
        name: str(raw.name, 'Demo'),
        summary: str(raw.summary),
        hint: str(raw.hint),
        about: str(raw.about),
        world,
        scenes: list(raw.scenes).filter((s) => s && Number.isInteger(s.id)).map((s) => ({
            id: s.id, name: str(s.name, `Scene ${s.id}`), laptop_only: s.laptop_only === true,
        })),
        params,
        tool_param: Number.isInteger(raw.tool_param) ? raw.tool_param : -1,
        tools: list(raw.tools).filter((t) => t && Number.isInteger(t.id)).map((t) => ({ id: t.id, name: str(t.name, `Tool ${t.id}`), hint: str(t.hint) })),
        actions: list(raw.actions).filter((a) => a && Number.isInteger(a.id)).map((a) => ({ id: a.id, name: str(a.name, `Action ${a.id}`) })),
        metrics,
        charts: list(raw.charts).slice(0, 16).map((c, i) => ({
            title: str(c && c.title, `Chart ${i + 1}`),
            x: str(c && c.x),
            y: str(c && c.y),
            series: list(c && c.series).slice(0, 2).map((n) => String(n)),
        })),
        equations: list(raw.equations).slice(0, 8)
            .filter((e) => e && (typeof e.text === 'string' || typeof e.tex === 'string'))
            .map((e) => ({
                text: str(e.text, str(e.tex)),
                metrics: list(e.metrics).filter((m) => Number.isInteger(m) && m >= 0 && m < metrics.length),
            })),
        autoplay: normalizeAutoplay(raw.autoplay),
    };
}

/**
 * The autoplay script, or null when there is none worth playing: keys with
 * finite numbers, at most 64, in time order, and a loop at least as long as
 * the last key.
 * @param {any} raw
 * @returns {AutoplayInfo | null}
 */
function normalizeAutoplay(raw) {
    if (!raw || typeof raw !== 'object') return null;
    const keys = list(raw.keys)
        .filter((k) => k && [k.t, k.x, k.y].every((v) => typeof v === 'number' && Number.isFinite(v)))
        .slice(0, 64)
        .map((k) => ({ t: Math.max(0, k.t), x: k.x, y: k.y, b: k.b === 1 || k.b === 2 ? k.b : 0 }));
    // "Never decreasing": a stable sort keeps keys with equal times in order.
    keys.sort((a, b) => a.t - b.t);
    if (keys.length < 2) return null;
    const last = keys[keys.length - 1].t;
    const loop = num(raw.loop_s, last);
    return { loop_s: Math.max(loop, last, 0.5), keys };
}
