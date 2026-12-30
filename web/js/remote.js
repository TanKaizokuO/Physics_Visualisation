/**
 * @file The page's side of the physics worker (plan v2 B3).
 *
 * RemoteDemo has the methods of Demo, from runtime.js, but its module runs in
 * a Web Worker, web/js/worker.js, so a slow step never holds up drawing, input
 * or the controls. The frame loop in loop.js drives it with request() and
 * take() instead of advance() and frame(): each frame comes back as a copy
 * laid out like wasm memory, which the usual FrameReader decodes, so the
 * renderer, charts and readouts read it exactly as they read the module.
 *
 * Calls that change the demo (pointer, setParam, action, init) are posted at
 * once and reach the module in order. Calls that read it answer from here:
 * init() says whether the scene exists (the only way demo_init can fail,
 * shared/demo.h), and getParam() returns the values that came with the last
 * frame, or the value just set until the worker has seen it. whenSynced()
 * runs code once the worker has caught up, for values a scene sets itself.
 *
 * loadDemo() picks where a demo runs: in the worker when the browser has
 * module workers, on the page otherwise or when the worker does not start.
 * ?worker=0 in the page address forces the page, ?worker=1 the worker.
 */
import { DemoCore, Demo, DemoLoadError, errorText } from './runtime.js';
import { FrameReader } from './abi.js';

/** The worker must say it runs within this time, or the page runs the demo itself. */
const START_MS = 8000;
/** And load the module within this time (a safety net: a browser that cannot
 * start a threaded module's pthreads inside a worker may never answer). */
const LOAD_MS = 30000;
/** Buffers kept to hand back to the worker in transfer mode. */
const SPARE_MAX = 3;

/**
 * Where demos run, from the page address: 'main' (?worker=0), 'worker'
 * (?worker=1, no fallback) or 'auto' (the worker if it starts).
 * @param {string} [search]
 * @returns {'main' | 'worker' | 'auto'}
 */
export function workerMode(search = location.search) {
    const v = new URLSearchParams(search).get('worker');
    return v === '0' ? 'main' : v === '1' ? 'worker' : 'auto';
}

/**
 * Load a demo in the worker or on the page.
 * @param {string} moduleUrl  page-relative, as in the manifest
 * @param {string} wasmUrl
 * @param {'main' | 'worker' | 'auto'} mode
 * @returns {Promise<Demo | RemoteDemo>}
 * @throws {DemoLoadError}
 */
export async function loadDemo(moduleUrl, wasmUrl, mode) {
    if (mode !== 'main') {
        if (typeof Worker === 'function') {
            try {
                return await RemoteDemo.load(moduleUrl, wasmUrl);
            } catch (err) {
                // A module the page cannot use fails the same way on the page.
                const final = err instanceof DemoLoadError && (err.kind === 'abi' || err.kind === 'info');
                if (mode === 'worker' || final) throw err;
                console.warn(`Physics worker: ${errorText(err)} Running the demo on the page instead.`);
            }
        } else if (mode === 'worker') {
            throw new DemoLoadError('This browser has no Web Workers (?worker=1).', 'network');
        }
    }
    return Demo.load(moduleUrl, wasmUrl);
}

/**
 * Wait for one kind of message from a worker that is starting.
 * @param {Worker} worker
 * @param {string} kind
 * @param {number} timeoutMs  0 for none
 * @returns {Promise<any>}
 */
function answer(worker, kind, timeoutMs) {
    return new Promise((resolve, reject) => {
        let timer = 0;
        const done = () => {
            clearTimeout(timer);
            worker.removeEventListener('message', onMessage);
            worker.removeEventListener('error', onError);
            worker.removeEventListener('messageerror', onError);
        };
        const onMessage = (e) => {
            const msg = e.data;
            if (!msg || typeof msg !== 'object') return;
            if (msg.k === kind) {
                done();
                resolve(msg);
            } else if (msg.k === 'failed' || msg.k === 'error') {
                done();
                reject(msg.k === 'failed' ? new DemoLoadError(msg.message, msg.kind) : new Error(msg.message));
            }
        };
        const onError = (e) => {
            // A module worker the browser cannot run (no module workers, a
            // script that did not arrive) ends here.
            if (e.preventDefault) e.preventDefault();
            done();
            reject(new Error(`The worker did not start${e.message ? `: ${e.message}` : '.'}`));
        };
        worker.addEventListener('message', onMessage);
        worker.addEventListener('error', onError);
        worker.addEventListener('messageerror', onError);
        if (timeoutMs > 0) {
            timer = window.setTimeout(() => {
                done();
                reject(new Error(`The worker did not answer within ${timeoutMs / 1000} s.`));
            }, timeoutMs);
        }
    });
}

/**
 * One frame as the worker sent it.
 * @typedef {object} RemoteResult
 * @property {import('./abi.js').FrameView} frame  decoded by take()
 * @property {number} sim       simulated seconds (0 if it did not advance)
 * @property {number} wall      real seconds the request stood for
 * @property {boolean} metered  counts towards the speed readout
 * @property {boolean} force    draw it even if the frame says nothing changed
 * @property {number} ms        worker time for the advance and the copy
 */

/**
 * A demo whose module runs in web/js/worker.js.
 */
export class RemoteDemo extends DemoCore {
    /**
     * Start a worker and load the module in it.
     * @param {string} moduleUrl  page-relative
     * @param {string} wasmUrl
     * @returns {Promise<RemoteDemo>}
     */
    static async load(moduleUrl, wasmUrl) {
        const moduleHref = new URL(moduleUrl, document.baseURI).href;
        const wasmHref = new URL(wasmUrl, document.baseURI).href;
        const shared = globalThis.crossOriginIsolated === true && typeof SharedArrayBuffer === 'function';
        // Not named "em-pthread...": Emscripten would take it for one of its pthreads.
        const worker = new Worker(new URL('./worker.js', import.meta.url), { type: 'module', name: 'physics' });
        try {
            await answer(worker, 'alive', START_MS);
            worker.postMessage({ k: 'load', module: moduleHref, wasm: wasmHref, moduleName: moduleUrl, wasmName: wasmUrl, shared });
            const msg = await answer(worker, 'loaded', LOAD_MS);
            return new RemoteDemo(worker, msg);
        } catch (err) {
            worker.terminate();
            throw err;
        }
    }

    /**
     * @param {Worker} worker
     * @param {{abi: number, info: string, ids: number[], values: number[], shared: boolean}} msg  its 'loaded' answer
     * @throws {DemoLoadError}
     */
    constructor(worker, msg) {
        super(msg.abi, () => msg.info);
        this.worker = worker;
        /** Frames come in SharedArrayBuffers rather than transferred ones. */
        this.shared = msg.shared === true;
        /** Messages posted, the 'load' included; the worker counts the same way. */
        this.sent = 1;
        /** Messages the worker had handled when it made the last frame. */
        this.seen = 1;
        /** Bumped by every init; frames from before the last init are dropped. */
        this.epoch = 0;
        /** Number of the last message that may change a parameter. */
        this.lastWrite = 0;
        /** @type {Map<number, number>} parameter id -> index in `values` */
        this.paramIndex = new Map(msg.ids.map((id, i) => [id, i]));
        /** Every parameter's value; float32, as demo_get_param returns them. */
        this.values = Float32Array.from(msg.values);
        /** A frame request is out. */
        this.busy = false;
        /** Something was posted since the last frame request. */
        this.dirty = true;
        /** @type {(RemoteResult & {views: any}) | null} arrived, not yet taken */
        this.pending = null;
        /** @type {(RemoteResult & {views: any}) | null} taken last; kept for redraws */
        this.current = null;
        /** @type {{wall: number, metered: boolean, force: boolean}} the request that is out */
        this.asked = { wall: 0, metered: false, force: false };
        /** @type {ArrayBuffer[]} transfer mode: buffers to hand back */
        this.spare = [];
        /** @type {({buf: SharedArrayBuffer, f32: Float32Array, i32: Int32Array} | null)[]} shared mode */
        this.slots = [null, null];
        /** @type {FrameReader | null} */
        this.reader = null;
        /** @type {{at: number, fn: () => void}[]} */
        this.waiters = [];
        /** @type {(() => void) | null} a frame arrived (set by the loop) */
        this.onResult = null;
        /** @type {((err: Error) => void) | null} the worker failed (set by the page) */
        this.onError = null;
        /** @type {((scene: number) => void) | null} a scene did not load; `scene` runs instead */
        this.onSceneFailed = null;
        this.dead = false;
        worker.onmessage = (e) => this.receive(e.data);
        worker.onerror = (e) => {
            e.preventDefault();
            this.die(new Error(`The physics worker failed: ${e.message || 'unknown error'}`));
        };
        worker.onmessageerror = () => this.die(new Error('The physics worker sent a message that could not be read.'));
    }

    get remote() {
        return true;
    }

    /** True once a frame has been taken (there is something to redraw). */
    get hasFrame() {
        return this.current !== null;
    }

    /** @private @returns {number} the message's number */
    post(msg, transfer) {
        if (this.dead) return this.sent;
        this.worker.postMessage(msg, transfer || []);
        return ++this.sent;
    }

    /**
     * Load a scene from scratch (also the reset). demo_init fails only for a
     * scene it does not have, so that is answered here at once.
     * @param {number} scene
     * @returns {boolean}
     */
    init(scene) {
        scene |= 0;
        const scenes = this.info.scenes;
        if (scenes.length && !scenes.some((s) => s.id === scene)) return false;
        this.epoch++;
        this.lastWrite = this.post({ k: 'init', seed: this.seed >>> 0, scene, epoch: this.epoch });
        this.dirty = true;
        this.scene = scene;
        return true;
    }

    /** @param {number} id @param {number} x @param {number} y @param {number} buttons */
    pointer(id, x, y, buttons) {
        this.post({ k: 'ptr', id, x, y, b: buttons });
        this.dirty = true;
    }

    /** @param {number} id @param {number} value */
    setParam(id, value) {
        const i = this.paramIndex.get(id);
        if (i !== undefined && Number.isFinite(value)) {
            // Until the worker answers, the value just set (within its range).
            const p = this.paramById.get(id);
            this.values[i] = p && p.kind === 'range' ? Math.min(p.max, Math.max(p.min, value)) : value;
        }
        this.lastWrite = this.post({ k: 'set', id, v: value });
        this.dirty = true;
    }

    /** @param {number} id @returns {number} NaN if unknown */
    getParam(id) {
        const i = this.paramIndex.get(id);
        return i === undefined ? NaN : this.values[i];
    }

    /** @param {number} id */
    action(id) {
        this.lastWrite = this.post({ k: 'act', id });
        this.dirty = true;
    }

    /** @param {() => void} fn  run once the worker has seen every call made so far */
    whenSynced(fn) {
        if (this.seen >= this.sent) fn();
        else this.waiters.push({ at: this.sent, fn });
    }

    /**
     * Ask the worker for the next frame. One request is out at a time, and
     * only after the last frame was taken; returns false otherwise.
     * @param {boolean} advance   advance by `seconds` first
     * @param {number} seconds
     * @param {number} budgetMs
     * @param {number} wall       real seconds this request stands for
     * @param {boolean} metered   count it in the speed readout
     * @param {boolean} force     draw its frame even if unchanged
     * @returns {boolean}
     */
    request(advance, seconds, budgetMs, wall, metered, force) {
        if (this.busy || this.pending || this.dead) return false;
        const msg = { k: 'frame', adv: advance, s: seconds, budget: budgetMs, slot: -1, give: null };
        let transfer;
        if (this.shared) {
            msg.slot = this.current && this.current.slot === 0 ? 1 : 0;
        } else if (this.spare.length) {
            transfer = this.spare.splice(0);
            msg.give = transfer;
        }
        this.post(msg, transfer);
        this.busy = true;
        this.dirty = false;
        this.asked = { wall, metered, force };
        return true;
    }

    /**
     * The frame that arrived since the last call, decoded, or null. It stays
     * readable until the next take().
     * @returns {RemoteResult | null}
     */
    take() {
        const res = this.pending;
        if (!res) return null;
        this.pending = null;
        if (res.epoch !== this.epoch) {
            // It arrived before the last scene load: never shown, never counted.
            this.release(res);
            return null;
        }
        if (this.current) this.release(this.current);
        this.current = res;
        res.frame = this.decode(res);
        return res;
    }

    /** The last frame taken, read again for a redraw, or null. */
    lastFrame() {
        return this.current ? this.decode(this.current) : null;
    }

    /** @private */
    decode(res) {
        const v = res.views;
        if (!this.reader) this.reader = new FrameReader(v.buf);
        this.reader.setBuffer(v.buf, v.f32, v.i32 || undefined);
        return this.reader.read(0);
    }

    /** @private Hand a frame's buffer back for reuse. */
    release(res) {
        if (res.buf && this.spare.length < SPARE_MAX) this.spare.push(res.buf);
        res.buf = null;
        res.views = null;
    }

    /** @private */
    receive(msg) {
        if (this.dead || !msg) return;
        if (msg.k === 'frame') this.gotFrame(msg);
        else if (msg.k === 'initfail') this.sceneFailed(msg);
        else if (msg.k === 'error') {
            const err = new Error(`The simulation stopped with an error: ${msg.message}`);
            if (msg.stack) err.stack = msg.stack;
            this.die(err);
        }
    }

    /** @private */
    gotFrame(msg) {
        this.busy = false;
        this.seen = msg.seen;
        let views;
        if (msg.slot >= 0) {
            if (msg.sab) {
                this.slots[msg.slot] = { buf: msg.sab, f32: new Float32Array(msg.sab), i32: new Int32Array(msg.sab) };
            }
            views = this.slots[msg.slot];
        } else {
            views = { buf: msg.buf, f32: new Float32Array(msg.buf), i32: null };
        }
        // The worker's values, unless a newer setParam is still on its way.
        if (views && msg.seen >= this.lastWrite) {
            this.values.set(views.f32.subarray(msg.pOff, msg.pOff + this.values.length));
        }
        /** @type {any} */
        const res = {
            frame: null, sim: msg.sim, wall: this.asked.wall, metered: this.asked.metered && msg.adv,
            force: this.asked.force, ms: msg.ms, slot: msg.slot, buf: msg.buf, views, epoch: msg.epoch,
        };
        if (!views || msg.epoch !== this.epoch) {
            // Made before the last scene load (or unreadable): never shown.
            this.release(res);
        } else {
            if (this.pending) this.release(this.pending);
            this.pending = res;
        }
        if (this.waiters.length) {
            const ready = this.waiters.filter((w) => w.at <= msg.seen);
            this.waiters = this.waiters.filter((w) => w.at > msg.seen);
            for (const w of ready) w.fn();
        }
        if (this.onResult) this.onResult();
    }

    /** @private The module refused a scene. */
    sceneFailed(msg) {
        if (msg.epoch !== this.epoch) return; // a later load has replaced it
        if (msg.back >= 0) {
            this.scene = msg.back;
            if (this.onSceneFailed) this.onSceneFailed(msg.back);
        } else {
            this.die(new DemoLoadError('The demo could not load its first scene.', 'init'));
        }
    }

    /** @private */
    die(err) {
        if (this.dead) return;
        this.dead = true;
        this.busy = false;
        this.worker.terminate();
        if (this.onError) this.onError(err);
        else console.error(err);
    }

    /** End the worker and drop everything it sent (WEB-4). */
    dispose() {
        this.dead = true;
        this.worker.terminate();
        this.onResult = null;
        this.onError = null;
        this.onSceneFailed = null;
        this.pending = null;
        this.current = null;
        this.spare = [];
        this.slots = [null, null];
        this.reader = null;
        this.waiters = [];
    }
}
