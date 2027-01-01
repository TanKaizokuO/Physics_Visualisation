// cdp.mjs: what tools/smoke.mjs and tools/screenshots.mjs share (Node 22 built-ins only):
// PNG decoding and encoding, a DevTools-protocol client over the global WebSocket, starting
// tools/serve.mjs and headless Chrome (with tools/reaper.mjs to stop both if this process dies),
// and one page (tab) with its console problems.

import { spawn } from 'node:child_process';
import { mkdtemp, rm } from 'node:fs/promises';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import process from 'node:process';
import { fileURLToPath } from 'node:url';
import zlib from 'node:zlib';

const here = path.dirname(fileURLToPath(import.meta.url));
export const repo = path.resolve(here, '..');

export const delay = (ms) => new Promise((r) => setTimeout(r, ms));

/* ---- PNG ---------------------------------------------------------------------- */

/**
 * Decode an 8-bit, non-interlaced PNG (what Chrome and encodePng write).
 * @param {Buffer} buf
 * @returns {{width: number, height: number, data: Buffer}} RGBA
 */
export function decodePng(buf) {
    if (buf.readUInt32BE(0) !== 0x89504e47) throw new Error('not a PNG');
    let pos = 8;
    let width = 0, height = 0, depth = 0, ctype = 0, interlace = 0;
    const idat = [];
    while (pos < buf.length) {
        const len = buf.readUInt32BE(pos);
        const type = buf.toString('ascii', pos + 4, pos + 8);
        const data = buf.subarray(pos + 8, pos + 8 + len);
        if (type === 'IHDR') {
            width = data.readUInt32BE(0);
            height = data.readUInt32BE(4);
            depth = data[8];
            ctype = data[9];
            interlace = data[12];
        } else if (type === 'IDAT') {
            idat.push(data);
        } else if (type === 'IEND') {
            break;
        }
        pos += 12 + len;
    }
    const channels = { 0: 1, 2: 3, 4: 2, 6: 4 }[ctype];
    if (depth !== 8 || interlace !== 0 || !channels) {
        throw new Error(`PNG kind not handled: depth ${depth}, colour type ${ctype}, interlace ${interlace}`);
    }
    const raw = zlib.inflateSync(Buffer.concat(idat));
    const stride = width * channels;
    const out = Buffer.alloc(width * height * 4);
    let prev = Buffer.alloc(stride);
    let cur = Buffer.alloc(stride);
    let p = 0;
    for (let y = 0; y < height; y++) {
        const filter = raw[p++];
        for (let i = 0; i < stride; i++) {
            const x = raw[p++];
            const a = i >= channels ? cur[i - channels] : 0;
            const b = prev[i];
            const c = i >= channels ? prev[i - channels] : 0;
            let v = x;
            if (filter === 1) v = x + a;
            else if (filter === 2) v = x + b;
            else if (filter === 3) v = x + ((a + b) >> 1);
            else if (filter === 4) {
                const pa = Math.abs(b - c), pb = Math.abs(a - c), pc = Math.abs(a + b - 2 * c);
                v = x + (pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
            }
            cur[i] = v & 255;
        }
        for (let x = 0; x < width; x++) {
            const o = (y * width + x) * 4;
            const s = x * channels;
            if (channels >= 3) {
                out[o] = cur[s]; out[o + 1] = cur[s + 1]; out[o + 2] = cur[s + 2];
                out[o + 3] = channels === 4 ? cur[s + 3] : 255;
            } else {
                out[o] = out[o + 1] = out[o + 2] = cur[s];
                out[o + 3] = channels === 2 ? cur[s + 1] : 255;
            }
        }
        [prev, cur] = [cur, prev];
    }
    return { width, height, data: out };
}

const CRC_TABLE = (() => {
    const t = new Uint32Array(256);
    for (let n = 0; n < 256; n++) {
        let c = n;
        for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
        t[n] = c >>> 0;
    }
    return t;
})();

function crc32(buf) {
    let c = 0xffffffff;
    for (let i = 0; i < buf.length; i++) c = CRC_TABLE[(c ^ buf[i]) & 255] ^ (c >>> 8);
    return (c ^ 0xffffffff) >>> 0;
}

function chunk(type, data) {
    const len = Buffer.alloc(4);
    len.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
    const crc = Buffer.alloc(4);
    crc.writeUInt32BE(crc32(body));
    return Buffer.concat([len, body, crc]);
}

/**
 * Encode an RGBA image as an 8-bit RGB PNG (alpha is dropped: canvases here are opaque),
 * choosing each row's filter by the smallest sum of absolute values, as libpng does.
 * @param {{width: number, height: number, data: Buffer | Uint8Array}} img RGBA
 * @returns {Buffer}
 */
export function encodePng(img) {
    const { width, height } = img;
    const stride = width * 3;
    const rows = Buffer.alloc((stride + 1) * height);
    let prev = Buffer.alloc(stride);
    let cur = Buffer.alloc(stride);
    const cand = [0, 1, 2, 3, 4].map(() => Buffer.alloc(stride));
    for (let y = 0; y < height; y++) {
        for (let x = 0; x < width; x++) {
            const s = (y * width + x) * 4;
            cur[x * 3] = img.data[s]; cur[x * 3 + 1] = img.data[s + 1]; cur[x * 3 + 2] = img.data[s + 2];
        }
        let best = 0, bestSum = Infinity;
        for (let f = 0; f < 5; f++) {
            const o = cand[f];
            let sum = 0;
            for (let i = 0; i < stride; i++) {
                const a = i >= 3 ? cur[i - 3] : 0, b = prev[i], c = i >= 3 ? prev[i - 3] : 0;
                let pred = 0;
                if (f === 1) pred = a;
                else if (f === 2) pred = b;
                else if (f === 3) pred = (a + b) >> 1;
                else if (f === 4) {
                    const pa = Math.abs(b - c), pb = Math.abs(a - c), pc = Math.abs(a + b - 2 * c);
                    pred = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                }
                const v = (cur[i] - pred) & 255;
                o[i] = v;
                sum += v < 128 ? v : 256 - v;
            }
            if (sum < bestSum) { bestSum = sum; best = f; }
        }
        rows[y * (stride + 1)] = best;
        cand[best].copy(rows, y * (stride + 1) + 1);
        [prev, cur] = [cur, prev];
    }
    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(width, 0);
    ihdr.writeUInt32BE(height, 4);
    ihdr[8] = 8; // bit depth
    ihdr[9] = 2; // colour type: RGB
    return Buffer.concat([
        Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
        chunk('IHDR', ihdr),
        chunk('IDAT', zlib.deflateSync(rows, { level: 9 })),
        chunk('IEND', Buffer.alloc(0)),
    ]);
}

/* ---- DevTools protocol ------------------------------------------------------ */

export class Cdp {
    /** @param {string} url */
    constructor(url) {
        this.ws = new WebSocket(url);
        this.nextId = 1;
        /** @type {Map<number, {resolve: Function, reject: Function, method: string, timer: any}>} */
        this.pending = new Map();
        /** @type {Map<string, (method: string, params: any) => void>} sessionId -> listener */
        this.listeners = new Map();
        this.ws.addEventListener('message', (ev) => this.onMessage(ev.data));
    }

    open() {
        return new Promise((resolve, reject) => {
            this.ws.addEventListener('open', () => resolve(undefined), { once: true });
            this.ws.addEventListener('error', () => reject(new Error('DevTools websocket failed')), { once: true });
        });
    }

    onMessage(text) {
        const msg = JSON.parse(String(text));
        if (msg.id) {
            const p = this.pending.get(msg.id);
            if (!p) return;
            this.pending.delete(msg.id);
            clearTimeout(p.timer);
            if (msg.error) p.reject(new Error(`${p.method}: ${msg.error.message}`));
            else p.resolve(msg.result);
            return;
        }
        const fn = this.listeners.get(msg.sessionId || '');
        if (fn) fn(msg.method, msg.params);
    }

    /**
     * @param {string} method
     * @param {object} [params]
     * @param {string} [sessionId]
     * @returns {Promise<any>}
     */
    send(method, params = {}, sessionId = undefined, timeoutMs = 60000) {
        const id = this.nextId++;
        const body = { id, method, params };
        if (sessionId) body.sessionId = sessionId;
        return new Promise((resolve, reject) => {
            const timer = setTimeout(() => {
                this.pending.delete(id);
                reject(new Error(`${method}: no answer in ${timeoutMs} ms`));
            }, timeoutMs);
            this.pending.set(id, { resolve, reject, method, timer });
            this.ws.send(JSON.stringify(body));
        });
    }

    close() {
        try { this.ws.close(); } catch { /* already closed */ }
    }
}

/* ---- Server and browser ------------------------------------------------------- */

export function freePort() {
    return new Promise((resolve, reject) => {
        const s = net.createServer();
        s.unref();
        s.on('error', reject);
        s.listen(0, '127.0.0.1', () => {
            const { port } = /** @type {net.AddressInfo} */ (s.address());
            s.close(() => resolve(port));
        });
    });
}

/**
 * Wait for a line matching `re` on a child's stream.
 * @param {import('node:stream').Readable} stream
 * @param {RegExp} re
 * @param {number} ms
 * @param {string} what
 */
export function waitForLine(stream, re, ms, what) {
    return new Promise((resolve, reject) => {
        let buf = '';
        const timer = setTimeout(() => {
            stream.off('data', onData);
            reject(new Error(`${what} did not start in ${ms} ms:\n${buf.slice(-2000)}`));
        }, ms);
        function onData(chunkData) {
            buf += chunkData.toString();
            const m = buf.match(re);
            if (m) {
                clearTimeout(timer);
                stream.off('data', onData);
                resolve(m);
            }
        }
        stream.on('data', onData);
    });
}

/* ---- Cleanup if this process dies ------------------------------------------------ */

/** @type {import('node:child_process').ChildProcess | null} */
let reaper = null;

/**
 * Tell tools/reaper.mjs about a process to kill (and a folder to remove) if this process ends
 * without stopping it, or that it was stopped. The reaper is started once, in its own process
 * group, and notices our end when its stdin pipe closes, so even SIGKILL is covered.
 * @param {{add: {pid: number, group?: boolean, dir?: string}} | {del: number}} msg
 */
function guard(msg) {
    if (!reaper) {
        reaper = spawn(process.execPath, [path.join(here, 'reaper.mjs')], { detached: true, stdio: ['pipe', 'ignore', 'inherit'] });
        reaper.on('error', () => {});
        reaper.stdin.on('error', () => {});
        // Neither the reaper nor its pipe keeps this process alive.
        reaper.unref();
        reaper.stdin.unref();
    }
    reaper.stdin.write(`${JSON.stringify(msg)}\n`);
}

/** Serve a folder with tools/serve.mjs on a free port. @param {string} dist */
export async function startServer(dist) {
    const port = await freePort();
    const child = spawn(process.execPath, [path.join(here, 'serve.mjs'), dist, '--port', String(port)], {
        cwd: repo, stdio: ['ignore', 'pipe', 'pipe'],
    });
    if (child.pid) {
        guard({ add: { pid: child.pid } });
        child.once('exit', () => guard({ del: child.pid }));
    }
    const ready = waitForLine(child.stdout, /serve: .* at (http:\/\/\S+)/, 10000, 'tools/serve.mjs');
    // Keep reading, so the request log never fills the pipe.
    child.stderr.on('data', (d) => process.stderr.write(`serve: ${d}`));
    const m = await ready;
    child.stdout.resume();
    return { child, url: m[1] };
}

/**
 * Start headless Chrome with a fresh profile.
 * @param {{chrome: string, gpu?: boolean, noSandbox?: boolean, width?: number, height?: number}} o
 */
export async function startChrome(o) {
    const profile = await mkdtemp(path.join(os.tmpdir(), 'cdp-chrome-'));
    const args = [
        '--headless=new',
        '--remote-debugging-port=0',
        `--user-data-dir=${profile}`,
        '--no-first-run',
        '--no-default-browser-check',
        '--disable-extensions',
        '--disable-background-networking',
        '--disable-component-update',
        '--disable-sync',
        '--disable-background-timer-throttling',
        '--disable-backgrounding-occluded-windows',
        '--disable-renderer-backgrounding',
        '--mute-audio',
        '--hide-scrollbars',
        `--window-size=${o.width || 1440},${o.height || 900}`,
    ];
    // Software WebGL 2 (SwiftShader), so the result does not depend on the GPU.
    if (!o.gpu) args.push('--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist');
    else args.push(...(process.env.SMOKE_GPU_FLAGS || '--enable-gpu --ignore-gpu-blocklist --use-angle=vulkan --enable-features=Vulkan').split(/\s+/).filter(Boolean));
    if (o.noSandbox) args.push('--no-sandbox');
    args.push('about:blank');
    // Its own process group, so stopChrome and the reaper can stop every Chrome process at once.
    const child = spawn(o.chrome, args, { stdio: ['ignore', 'ignore', 'pipe'], detached: true });
    if (child.pid) guard({ add: { pid: child.pid, group: true, dir: profile } });
    const spawned = new Promise((_, reject) => child.on('error', (e) => reject(new Error(`cannot start ${o.chrome}: ${e.message}`))));
    const m = await Promise.race([
        waitForLine(child.stderr, /DevTools listening on (ws:\/\/\S+)/, 20000, o.chrome),
        spawned,
    ]);
    child.stderr.resume();
    return { child, profile, ws: m[1] };
}

/** Send a signal to Chrome's whole process group (the browser, GPU and renderer processes). */
function signalChrome(chrome, sig) {
    try { process.kill(-chrome.child.pid, sig); } catch { /* already gone */ }
}

/** Stop Chrome (and wait for it), then remove its profile. */
export async function stopChrome(chrome) {
    signalChrome(chrome, 'SIGTERM');
    await new Promise((r) => {
        if (chrome.child.exitCode !== null || chrome.child.signalCode !== null) r(undefined);
        else {
            chrome.child.once('exit', () => r(undefined));
            setTimeout(() => r(undefined), 3000);
        }
    });
    // Whatever is left of the group (a child that outlived the browser, or a browser that hung).
    signalChrome(chrome, 'SIGKILL');
    await rm(chrome.profile, { recursive: true, force: true }).catch(() => {});
    guard({ del: chrome.child.pid });
}

/* ---- One page ------------------------------------------------------------------ */

/**
 * Wait inside the page until `cond` (a function source) returns something
 * truthy. A condition that throws counts as not yet (the page may still be
 * building); it never ends the wait early.
 */
export function waitExpr(cond, ms) {
    // cond is evaluated once, so it may be a closure that keeps state between polls.
    return `new Promise((res) => {
        const t0 = performance.now();
        const cond = (${cond});
        const f = () => {
            let v;
            try { v = cond(); } catch (e) { v = ''; }
            if (v) res(v);
            else if (performance.now() - t0 > ${ms}) res('');
            else setTimeout(f, 50);
        };
        f();
    })`;
}

export class Page {
    /** @param {Cdp} cdp @param {string} sessionId @param {string} targetId */
    constructor(cdp, sessionId, targetId) {
        this.cdp = cdp;
        this.sessionId = sessionId;
        this.targetId = targetId;
        /** @type {{step: string, kind: string, text: string}[]} */
        this.problems = [];
        this.step = 'load';
        /** @type {Map<string, {url: string, t: number, status: string}>} requests not finished yet */
        this.inflight = new Map();
        /** @type {((method: string, params: any) => void)[]} extra event listeners */
        this.extra = [];
        /** @type {Set<string>} sessions of the page's workers (watchWorkers) */
        this.workers = new Set();
        cdp.listeners.set(sessionId, (method, params) => this.onEvent(method, params));
    }

    /**
     * Collect the console errors and exceptions of the page's Web Workers too: the
     * physics may run in one. Call before navigating.
     */
    async watchWorkers() {
        await this.send('Target.setAutoAttach', { autoAttach: true, waitForDebuggerOnStart: false, flatten: true });
    }

    /** A new tab, attached. @param {Cdp} cdp */
    static async open(cdp) {
        const { targetId } = await cdp.send('Target.createTarget', { url: 'about:blank' });
        const { sessionId } = await cdp.send('Target.attachToTarget', { targetId, flatten: true });
        return new Page(cdp, sessionId, targetId);
    }

    async close() {
        this.cdp.listeners.delete(this.sessionId);
        for (const sid of this.workers) this.cdp.listeners.delete(sid);
        await this.cdp.send('Target.closeTarget', { targetId: this.targetId }).catch(() => {});
    }

    send(method, params = {}, timeoutMs = 60000) {
        return this.cdp.send(method, params, this.sessionId, timeoutMs);
    }

    /** @param {string} method @param {any} params @param {string} [from]  'worker' for a worker's events */
    onEvent(method, params, from = '') {
        if (!from) for (const fn of this.extra) fn(method, params);
        if (method === 'Target.attachedToTarget' && /worker/.test(params.targetInfo.type)) {
            const sid = params.sessionId;
            this.workers.add(sid);
            this.cdp.listeners.set(sid, (m, p) => {
                if (m === 'Runtime.exceptionThrown' || m === 'Runtime.consoleAPICalled') this.onEvent(m, p, 'worker');
            });
            this.cdp.send('Runtime.enable', {}, sid).catch(() => {});
            return;
        }
        if (method === 'Target.detachedFromTarget' && this.workers.has(params.sessionId)) {
            this.workers.delete(params.sessionId);
            this.cdp.listeners.delete(params.sessionId);
            return;
        }
        const pre = from ? `${from}: ` : '';
        if (method === 'Network.requestWillBeSent') {
            this.inflight.set(params.requestId, { url: params.request.url, t: Date.now(), status: 'sent' });
        } else if (method === 'Network.responseReceived') {
            const r = this.inflight.get(params.requestId);
            if (r) r.status = `response ${params.response.status}${params.response.fromDiskCache ? ' (disk cache)' : ''}`;
        } else if (method === 'Network.loadingFinished' || method === 'Network.loadingFailed') {
            this.inflight.delete(params.requestId);
        }
        if (method === 'Runtime.exceptionThrown') {
            const d = params.exceptionDetails;
            const where = d.url ? ` (${d.url.split('/').pop()}:${d.lineNumber + 1})` : '';
            this.add('error', `${pre}exception: ${(d.exception && d.exception.description) || d.text}${where}`);
        } else if (method === 'Runtime.consoleAPICalled') {
            const text = params.args.map((a) => a.value !== undefined ? String(a.value) : (a.description || a.type)).join(' ');
            if (params.type === 'error' || params.type === 'assert') this.add('error', `${pre}console.${params.type}: ${text}`);
            else if (params.type === 'warning') this.add('warning', `${pre}console.warn: ${text}`);
        } else if (method === 'Log.entryAdded') {
            const e = params.entry;
            const text = `${e.source}: ${e.text}${e.url ? ` (${e.url.replace(/^https?:\/\/[^/]+/, '')})` : ''}`;
            // A demo with no results file yet: the page says "Not measured yet".
            const missingResult = e.source === 'network' && /\/results\/[^/]+\.json/.test(e.url || '');
            if (e.level === 'error' && !missingResult) this.add('error', text);
            else if (e.level === 'error' || e.level === 'warning') this.add('warning', text);
        }
    }

    add(kind, text) {
        this.problems.push({ step: this.step, kind, text });
    }

    /** @param {string} expression @param {boolean} [awaitPromise] @param {number} [timeoutMs] */
    async evaluate(expression, awaitPromise = false, timeoutMs = 60000) {
        let r;
        for (let attempt = 0; ; attempt++) {
            try {
                r = await this.send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise, userGesture: true }, timeoutMs);
                break;
            } catch (err) {
                // The document it ran in was replaced by the navigation: run it again in the new one.
                if (attempt < 3 && /context was destroyed|Cannot find context|Inspected target navigated/i.test(err.message)) {
                    await delay(100);
                    continue;
                }
                throw err;
            }
        }
        if (r.exceptionDetails) {
            const d = r.exceptionDetails;
            throw new Error(`evaluate: ${(d.exception && d.exception.description) || d.text}`);
        }
        return r.result.value;
    }

    waitFor(cond, ms) {
        return this.evaluate(waitExpr(cond, ms), true, ms + 30000);
    }

    /** @param {{x: number, y: number, width: number, height: number}} [clip] CSS pixels */
    async screenshot(clip) {
        const params = { format: 'png' };
        if (clip) params.clip = { ...clip, scale: 1 };
        const r = await this.send('Page.captureScreenshot', params);
        return Buffer.from(r.data, 'base64');
    }

    async mouseMove(x, y) {
        await this.send('Input.dispatchMouseEvent', { type: 'mouseMoved', x, y });
    }

    async mouseDrag(x0, y0, x1, y1, steps = 14) {
        await this.send('Input.dispatchMouseEvent', { type: 'mouseMoved', x: x0, y: y0 });
        await this.send('Input.dispatchMouseEvent', { type: 'mousePressed', x: x0, y: y0, button: 'left', buttons: 1, clickCount: 1 });
        for (let i = 1; i <= steps; i++) {
            const t = i / steps;
            await this.send('Input.dispatchMouseEvent', {
                type: 'mouseMoved', x: x0 + (x1 - x0) * t, y: y0 + (y1 - y0) * t, button: 'left', buttons: 1,
            });
            await delay(16);
        }
        await this.send('Input.dispatchMouseEvent', { type: 'mouseReleased', x: x1, y: y1, button: 'left', buttons: 0, clickCount: 1 });
    }

    /** A mouse click at a point, as a visitor's. */
    async mouseClick(x, y) {
        await this.send('Input.dispatchMouseEvent', { type: 'mouseMoved', x, y });
        await this.send('Input.dispatchMouseEvent', { type: 'mousePressed', x, y, button: 'left', buttons: 1, clickCount: 1 });
        await this.send('Input.dispatchMouseEvent', { type: 'mouseReleased', x, y, button: 'left', buttons: 0, clickCount: 1 });
    }

    async touchTap(x, y) {
        await this.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x, y, id: 1 }] });
        await this.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
    }

    async touchDrag(x0, y0, x1, y1, steps = 14) {
        await this.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x: x0, y: y0, id: 1 }] });
        for (let i = 1; i <= steps; i++) {
            const t = i / steps;
            await this.send('Input.dispatchTouchEvent', {
                type: 'touchMove', touchPoints: [{ x: x0 + (x1 - x0) * t, y: y0 + (y1 - y0) * t, id: 1 }],
            });
            await delay(16);
        }
        await this.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
    }

    /** A quick tap, then a two-finger touch that moves (a pinch-like gesture). */
    async touchExtra(x, y) {
        await this.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x, y, id: 2 }] });
        await this.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
        await delay(30);
        await this.send('Input.dispatchTouchEvent', {
            type: 'touchStart', touchPoints: [{ x: x - 30, y, id: 3 }, { x: x + 30, y, id: 4 }],
        });
        for (let i = 1; i <= 6; i++) {
            await this.send('Input.dispatchTouchEvent', {
                type: 'touchMove', touchPoints: [{ x: x - 30 - 5 * i, y, id: 3 }, { x: x + 30 + 5 * i, y: y + 3 * i, id: 4 }],
            });
            await delay(16);
        }
        await this.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
    }
}

/**
 * The demos and their quality levels from a manifest file (web/js/manifest.js or the
 * built one), read as a data: URL so Node needs no package.json.
 * @param {string} file
 */
export async function readManifest(file) {
    const { readFile } = await import('node:fs/promises');
    const src = await readFile(file, 'utf8');
    return import(`data:text/javascript;base64,${Buffer.from(src).toString('base64')}`);
}
