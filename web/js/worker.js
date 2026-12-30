/**
 * @file The physics in a Web Worker (plan v2 B3).
 *
 * The page starts this module worker from web/js/remote.js. It imports one demo's
 * Emscripten module and makes the calls of shared/demo.h for the page. Each
 * frame request advances the demo by the time the page measured (or not at
 * all, to show an edit while paused), then copies the frame out of wasm
 * memory, laid out the same way by copyFrame of abi.js, followed by every
 * parameter's value, and sends that copy back. The page draws it while this
 * worker computes the next one.
 *
 * Frames travel in ArrayBuffers that are transferred, not copied, and that
 * the page hands back once it has drawn something newer (a pool of a few).
 * When the page is cross-origin isolated they go in two SharedArrayBuffers
 * instead: each request names the one the page is not holding.
 *
 * Messages are handled strictly in order, so pointer events, settings,
 * actions, scene loads and frame requests reach the demo in exactly the order
 * the page made them. Every message counts towards `seen`, which each frame
 * carries back, so the page knows which of its calls that frame reflects.
 *
 * Nothing here simulates anything (ARC-2): it only calls the module and
 * copies what the module returns. A threaded module (water-high-mt) runs here
 * too; Emscripten starts its pthreads as workers of this worker.
 */
import { FrameReader, copyFrame, frameCopyFloats } from './abi.js';
import { instantiate, heapBuffer, errorText } from './runtime.js';

/** Buffers kept for reuse in transfer mode. */
const POOL_MAX = 3;

/** @type {any} the Emscripten module */
let mod = null;
/** @type {FrameReader | null} reads frames out of the module's memory */
let reader = null;
/** Every parameter id in demo_info, in order; values follow each frame in this order. */
let paramIds = [];
/** Messages handled, the 'load' included. */
let seen = 0;
/** The page's number for the last scene load; every frame carries it. */
let epoch = 0;
/** The last scene that loaded, or -1. */
let scene = -1;
/** Frames go in SharedArrayBuffers (the page is cross-origin isolated). */
let shared = false;
/** After an error nothing more is done; the page ends this worker. */
let failed = false;
/** @type {ArrayBuffer[]} transfer mode: buffers the page handed back */
const pool = [];
/** @type {({buf: SharedArrayBuffer, f32: Float32Array, i32: Int32Array} | null)[]} shared mode */
const slots = [null, null];
/** @type {any[] | null} messages that arrive while the module loads */
let queue = null;

self.onmessage = (e) => {
    if (queue) queue.push(e.data);
    else handle(e.data);
};
self.addEventListener('error', (e) => {
    e.preventDefault();
    fail(e.error || e.message);
});
self.addEventListener('unhandledrejection', (e) => {
    e.preventDefault();
    fail(e.reason);
});

/** @param {any} msg */
function handle(msg) {
    if (failed) return;
    seen++;
    try {
        switch (msg.k) {
        case 'load': load(msg); break;
        case 'init': init(msg); break;
        case 'ptr': mod._demo_pointer(msg.id, msg.x, msg.y, msg.b); break;
        case 'set': mod._demo_set_param(msg.id, msg.v); break;
        case 'act': mod._demo_action(msg.id); break;
        case 'frame': frame(msg); break;
        default: break;
        }
    } catch (err) {
        fail(err);
    }
}

/** @param {unknown} err */
function fail(err) {
    if (failed) return;
    failed = true;
    const stack = err instanceof Error && err.stack ? err.stack : '';
    self.postMessage({ k: 'error', message: errorText(err), stack });
}

/**
 * Import and start the module; the page waits for the answer before it sends
 * anything else, but anything that comes early waits its turn.
 * @param {{module: string, wasm: string, moduleName: string, wasmName: string, shared: boolean}} msg
 */
async function load(msg) {
    queue = [];
    shared = msg.shared === true && typeof SharedArrayBuffer === 'function';
    try {
        mod = await instantiate(msg.module, msg.wasm, msg.moduleName, msg.wasmName);
        reader = new FrameReader(heapBuffer(mod));
        const abi = mod._demo_abi();
        const info = mod.UTF8ToString(mod._demo_info());
        paramIds = paramIdsOf(info);
        const values = paramIds.map((id) => mod._demo_get_param(id));
        self.postMessage({ k: 'loaded', abi, info, ids: paramIds, values, shared });
    } catch (err) {
        failed = true;
        self.postMessage({ k: 'failed', kind: (err && err.kind) || 'network', message: errorText(err) });
    }
    const waiting = queue;
    queue = null;
    for (const m of waiting) handle(m);
}

/** Integer ids of the "params" list of demo_info; [] if it cannot be read. @param {string} info */
function paramIdsOf(info) {
    try {
        const raw = JSON.parse(info);
        return (Array.isArray(raw.params) ? raw.params : [])
            .map((p) => p && p.id)
            .filter((id) => Number.isInteger(id));
    } catch {
        return [];
    }
}

/**
 * Load a scene. If the module refuses it, do what the page does on its own
 * thread: reload the scene that ran before, and say so.
 * @param {{seed: number, scene: number, epoch: number}} msg
 */
function init(msg) {
    epoch = msg.epoch;
    const want = msg.scene | 0;
    if (mod._demo_init(msg.seed >>> 0, want) !== 0) {
        scene = want;
        return;
    }
    const back = scene >= 0 && scene !== want && mod._demo_init(msg.seed >>> 0, scene) !== 0 ? scene : -1;
    self.postMessage({ k: 'initfail', scene: want, back, epoch });
}

/** Room for `bytes` and some growth, in whole 64 KB pages. @param {number} bytes */
function roomFor(bytes) {
    return Math.ceil((bytes * 1.25 + 4096) / 65536) * 65536;
}

/**
 * Advance (if asked), read the frame, copy it and send it.
 * @param {{adv: boolean, s: number, budget: number, slot: number, give: ArrayBuffer[] | null}} msg
 */
function frame(msg) {
    const t0 = performance.now();
    if (msg.give) {
        for (const b of msg.give) if (pool.length < POOL_MAX) pool.push(b);
    }
    const sim = msg.adv ? mod._demo_advance(msg.s, msg.budget) : 0;
    const ptr = mod._demo_frame();
    const fr = reader.read(ptr);
    const floats = frameCopyFloats(fr) + paramIds.length;
    const bytes = floats * 4;

    const reply = { k: 'frame', epoch, seen, sim, adv: msg.adv, ms: 0, pOff: 0, slot: -1, sab: null, buf: null };
    let f32, i32, transfer;
    if (shared) {
        // The page holds the other slot; this one is free until it answers.
        const k = msg.slot === 1 ? 1 : 0;
        let s = slots[k];
        if (!s || s.buf.byteLength < bytes) {
            const buf = new SharedArrayBuffer(roomFor(bytes));
            s = slots[k] = { buf, f32: new Float32Array(buf), i32: new Int32Array(buf) };
            reply.sab = buf;
        }
        f32 = s.f32;
        i32 = s.i32;
        reply.slot = k;
    } else {
        let buf = null;
        while (pool.length && !buf) {
            const b = pool.pop();
            if (b.byteLength >= bytes) buf = b; // too small ones are dropped
        }
        if (!buf) buf = new ArrayBuffer(roomFor(bytes));
        f32 = new Float32Array(buf);
        i32 = new Int32Array(buf);
        reply.buf = buf;
        transfer = [buf];
    }
    // Copy the frame first: its data is valid only until the next call into the demo.
    const pos = copyFrame(reader, ptr, fr, f32, i32);
    for (let i = 0; i < paramIds.length; i++) f32[pos + i] = mod._demo_get_param(paramIds[i]);
    reply.pOff = pos;
    reply.ms = performance.now() - t0;
    self.postMessage(reply, transfer || []);
}

self.postMessage({ k: 'alive' });
