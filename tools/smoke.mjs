#!/usr/bin/env node
// smoke.mjs: a headless-Chrome smoke test of the built site (Node 22 built-ins only).
//
// For every demo in web/js/manifest.js (and each quality level of a demo that
// has several), on a laptop viewport (1440 x 900, mouse) and a phone viewport
// (390 x 844, touch, 2x pixels), it:
//   - loads the page and waits until the demo draws (poster hidden, no status);
//   - collects console errors, uncaught exceptions and failed requests;
//   - checks that the canvas is not blank (decodes a screenshot of it and
//     checks it is not one colour) and whether it moves;
//   - checks that the controls were built and the page does not scroll sideways;
//   - drags on the canvas with the mouse (laptop) or a finger (phone);
//   - on the laptop: tries every tool, every action and every scene (once
//     per demo, not per quality level);
//   - saves screenshots in build/shots/ (<case>.png, <case>-phone.png, ...).
//
// It drives Chrome over the DevTools protocol with the global WebSocket, and
// serves dist/ with tools/serve.mjs on a free port unless --url is given.
//
// Usage: node tools/smoke.mjs [--dist dist] [--url http://127.0.0.1:8090/]
//          [--out build/shots] [--chrome google-chrome] [--only water,circles]
//          [--viewports laptop,phone] [--run 2000] [--gpu] [--no-sandbox]
// Exit status: 0 if every case passed, 1 if any failed, 2 on a setup error.

import { spawn } from 'node:child_process';
import { mkdir, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import process from 'node:process';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';
import zlib from 'node:zlib';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '..');

const { values: opt } = parseArgs({
    options: {
        dist: { type: 'string', default: 'dist' },
        url: { type: 'string' },
        out: { type: 'string', default: 'build/shots' },
        manifest: { type: 'string', default: 'web/js/manifest.js' },
        chrome: { type: 'string', default: process.env.CHROME || 'google-chrome' },
        only: { type: 'string' },
        viewports: { type: 'string', default: 'laptop,phone' },
        run: { type: 'string', default: '2000' },
        timeout: { type: 'string', default: '30000' },
        gpu: { type: 'boolean', default: false },
        'no-sandbox': { type: 'boolean', default: !!process.env.CI },
        'no-explore': { type: 'boolean', default: false },
    },
});

const RUN_MS = Number(opt.run);
const LOAD_TIMEOUT = Number(opt.timeout);
const OUT = path.resolve(opt.out);

const VIEWPORTS = {
    laptop: { name: 'laptop', width: 1440, height: 900, dpr: 1, mobile: false, touch: false, suffix: '' },
    phone: { name: 'phone', width: 390, height: 844, dpr: 2, mobile: true, touch: true, suffix: '-phone' },
};

const delay = (ms) => new Promise((r) => setTimeout(r, ms));

/* ---- PNG decoding (8-bit, non-interlaced: what Chrome writes) ------------- */

/** @param {Buffer} buf @returns {{width: number, height: number, data: Buffer}} RGBA */
function decodePng(buf) {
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

/**
 * Colour statistics of an image: how many distinct colours (5 bits per
 * channel), how much of it the most common colour covers, and its spread.
 */
function imageStats(img) {
    const counts = new Map();
    const n = img.width * img.height;
    let sum = 0, sum2 = 0;
    for (let i = 0; i < n; i++) {
        const o = i * 4;
        const r = img.data[o], g = img.data[o + 1], b = img.data[o + 2];
        const key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
        counts.set(key, (counts.get(key) || 0) + 1);
        const l = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        sum += l;
        sum2 += l * l;
    }
    let top = 0;
    for (const c of counts.values()) top = Math.max(top, c);
    const mean = sum / n;
    return {
        colours: counts.size,
        dominant: n ? top / n : 1,
        lumaMean: Math.round(mean),
        lumaStd: Math.round(Math.sqrt(Math.max(0, sum2 / n - mean * mean)) * 10) / 10,
    };
}

/** A canvas showing only one colour (or nearly so) is blank. */
function isBlank(stats) {
    return stats.colours < 3 || stats.dominant > 0.995;
}

/** Fraction of pixels that changed by more than a little between two images. */
function changedFraction(a, b) {
    if (a.width !== b.width || a.height !== b.height) return 1;
    const n = a.width * a.height;
    let changed = 0;
    for (let i = 0; i < n; i++) {
        const o = i * 4;
        if (Math.abs(a.data[o] - b.data[o]) > 8 || Math.abs(a.data[o + 1] - b.data[o + 1]) > 8 ||
            Math.abs(a.data[o + 2] - b.data[o + 2]) > 8) changed++;
    }
    return changed / n;
}

/* ---- DevTools protocol ------------------------------------------------------ */

class Cdp {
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

function freePort() {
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
function waitForLine(stream, re, ms, what) {
    return new Promise((resolve, reject) => {
        let buf = '';
        const timer = setTimeout(() => {
            stream.off('data', onData);
            reject(new Error(`${what} did not start in ${ms} ms:\n${buf.slice(-2000)}`));
        }, ms);
        function onData(chunk) {
            buf += chunk.toString();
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

async function startServer(dist) {
    const port = await freePort();
    const child = spawn(process.execPath, [path.join(here, 'serve.mjs'), dist, '--port', String(port)], {
        cwd: repo, stdio: ['ignore', 'pipe', 'pipe'],
    });
    const ready = waitForLine(child.stdout, /serve: .* at (http:\/\/\S+)/, 10000, 'tools/serve.mjs');
    // Keep reading, so the request log never fills the pipe.
    child.stderr.on('data', (d) => process.stderr.write(`serve: ${d}`));
    const m = await ready;
    child.stdout.resume();
    return { child, url: m[1] };
}

async function startChrome() {
    const profile = await mkdtemp(path.join(os.tmpdir(), 'smoke-chrome-'));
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
        '--window-size=1440,900',
    ];
    // Software WebGL 2 (SwiftShader), so the result does not depend on the GPU.
    if (!opt.gpu) args.push('--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist');
    else args.push(...(process.env.SMOKE_GPU_FLAGS || '--enable-gpu --ignore-gpu-blocklist --use-angle=vulkan --enable-features=Vulkan').split(/\s+/).filter(Boolean));
    if (opt['no-sandbox']) args.push('--no-sandbox');
    args.push('about:blank');
    const child = spawn(opt.chrome, args, { stdio: ['ignore', 'ignore', 'pipe'] });
    const spawned = new Promise((_, reject) => child.on('error', (e) => reject(new Error(`cannot start ${opt.chrome}: ${e.message}`))));
    const m = await Promise.race([
        waitForLine(child.stderr, /DevTools listening on (ws:\/\/\S+)/, 20000, opt.chrome),
        spawned,
    ]);
    child.stderr.resume();
    return { child, profile, ws: m[1] };
}

/* ---- One page ------------------------------------------------------------------ */

/**
 * Wait inside the page until `cond` (a function source) returns something
 * truthy. A condition that throws counts as not yet (the page may still be
 * building); it never ends the wait early.
 */
function waitExpr(cond, ms) {
    return `new Promise((res) => {
        const t0 = performance.now();
        const f = () => {
            let v;
            try { v = (${cond})(); } catch (e) { v = ''; }
            if (v) res(v);
            else if (performance.now() - t0 > ${ms}) res('');
            else setTimeout(f, 50);
        };
        f();
    })`;
}

// Only our page counts: right after Page.navigate the old about:blank document
// may still answer.
const READY = `() => {
    const $ = (id) => document.getElementById(id);
    if (!location.protocol.startsWith('http') || !$('fallback')) return '';
    if (!$('fallback').hidden) return 'fallback';
    return $('poster').classList.contains('is-hidden') && $('status').hidden ? 'ready' : '';
}`;

const SNAPSHOT = `(() => {
    const $ = (id) => document.getElementById(id);
    const c = $('view');
    const r = c.getBoundingClientRect();
    const texts = (sel) => [...document.querySelectorAll(sel)].map((e) => e.textContent.trim());
    return {
        fallback: $('fallback').hidden ? null : ($('fallback-title').textContent + ' ' + $('fallback-text').textContent),
        status: $('status').hidden ? '' : $('status').textContent,
        poster: !$('poster').classList.contains('is-hidden'),
        canvas: { x: r.left, y: r.top, w: r.width, h: r.height, bw: c.width, bh: c.height },
        tools: texts('#ctl-tools button'),
        scenes: [...document.querySelectorAll('#ctl-scene-select option')].map((o) => ({ value: o.value, name: o.textContent })),
        actions: texts('#ctl-actions button'),
        params: document.querySelectorAll('#ctl-params .param').length,
        quality: [...document.querySelectorAll('#ctl-quality button')].map((b) => b.textContent + (b.getAttribute('aria-pressed') === 'true' ? '*' : '')),
        readouts: [...document.querySelectorAll('#readouts .readout')].map((e) => e.querySelector('dt').textContent + ' ' + e.querySelector('dd').textContent),
        notice: $('notice').classList.contains('is-visible') ? $('notice').textContent : '',
        coarse: matchMedia('(pointer: coarse)').matches,
        hidden: document.hidden,
        scrollWidth: document.documentElement.scrollWidth,
        innerWidth: innerWidth,
        innerHeight: innerHeight,
        title: document.title,
    };
})()`;

class Page {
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
        cdp.listeners.set(sessionId, (method, params) => this.onEvent(method, params));
    }

    send(method, params = {}, timeoutMs = 60000) {
        return this.cdp.send(method, params, this.sessionId, timeoutMs);
    }

    onEvent(method, params) {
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
            this.add('error', `exception: ${(d.exception && d.exception.description) || d.text}${where}`);
        } else if (method === 'Runtime.consoleAPICalled') {
            const text = params.args.map((a) => a.value !== undefined ? String(a.value) : (a.description || a.type)).join(' ');
            if (params.type === 'error' || params.type === 'assert') this.add('error', `console.${params.type}: ${text}`);
            else if (params.type === 'warning') this.add('warning', `console.warn: ${text}`);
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

    async evaluate(expression, awaitPromise = false) {
        let r;
        for (let attempt = 0; ; attempt++) {
            try {
                r = await this.send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise });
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
        return this.evaluate(waitExpr(cond, ms), true);
    }

    snapshot() {
        return this.evaluate(SNAPSHOT);
    }

    /** @param {{x: number, y: number, width: number, height: number}} [clip] CSS pixels */
    async screenshot(clip) {
        const params = { format: 'png' };
        if (clip) params.clip = { ...clip, scale: 1 };
        const r = await this.send('Page.captureScreenshot', params);
        return Buffer.from(r.data, 'base64');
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

/* ---- One case ------------------------------------------------------------------- */

/**
 * @param {Cdp} cdp
 * @param {string} baseUrl
 * @param {{name: string, hash: string, quality?: string}} tc
 * @param {typeof VIEWPORTS.laptop} vp
 */
async function runCase(cdp, baseUrl, tc, vp) {
    const label = `${tc.name}${vp.suffix}`;
    const result = {
        case: tc.name, viewport: vp.name, ok: false, blank: null, moving: null, fps: null, stats: null,
        failures: /** @type {string[]} */ ([]), problems: [], snapshot: null, shots: [], explored: [], sceneHints: {},
    };
    const { targetId } = await cdp.send('Target.createTarget', { url: 'about:blank' });
    const { sessionId } = await cdp.send('Target.attachToTarget', { targetId, flatten: true });
    const page = new Page(cdp, sessionId, targetId);
    const shotPath = (suffix) => path.join(OUT, `${label}${suffix}.png`);
    const save = async (suffix, png) => {
        const file = shotPath(suffix);
        await writeFile(file, png);
        result.shots.push(path.relative(repo, file));
    };
    try {
        await page.send('Runtime.enable');
        await page.send('Log.enable');
        await page.send('Network.enable');
        await page.send('Page.enable');
        await page.send('Emulation.setDeviceMetricsOverride', {
            width: vp.width, height: vp.height, deviceScaleFactor: vp.dpr, mobile: vp.mobile,
        });
        if (vp.touch) await page.send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
        await page.send('Emulation.setFocusEmulationEnabled', { enabled: true });
        await page.send('Page.bringToFront');

        const url = new URL(baseUrl);
        url.hash = tc.hash;
        const nav = await page.send('Page.navigate', { url: url.href });
        if (nav.errorText) throw new Error(`navigation failed: ${nav.errorText}`);
        let state = await page.waitFor(READY, LOAD_TIMEOUT);

        if (state === 'ready' && tc.quality) {
            page.step = `quality ${tc.quality}`;
            const clicked = await page.evaluate(`(() => {
                const b = [...document.querySelectorAll('#ctl-quality button')].find((x) => x.textContent.trim() === ${JSON.stringify(tc.quality)});
                if (!b) return false;
                b.click();
                return true;
            })()`);
            if (!clicked) result.failures.push(`no quality button "${tc.quality}"`);
            state = await page.waitFor(`() => {
                const on = [...document.querySelectorAll('#ctl-quality button')].find((x) => x.getAttribute('aria-pressed') === 'true');
                if (!on || on.textContent.trim() !== ${JSON.stringify(tc.quality)}) return '';
                return (${READY})();
            }`, LOAD_TIMEOUT);
        }
        page.step = 'run';
        if (state !== 'ready') {
            const snap = await page.snapshot();
            result.snapshot = snap;
            // Was the page drawing at all? A tab in the background gets no animation frames.
            snap.visibility = await page.evaluate('document.visibilityState');
            // main.js removes "no-js" as it starts: if it is still there, the page's
            // scripts never ran (a module that never arrived, for instance).
            snap.scriptsRan = await page.evaluate(`!document.documentElement.classList.contains('no-js')`);
            snap.readyState = await page.evaluate(`(() => {
                const n = performance.getEntriesByType('navigation')[0];
                return document.readyState + (n ? ' interactive ' + Math.round(n.domInteractive) + ' dcl ' + Math.round(n.domContentLoadedEventStart) : '') +
                    ' css ' + performance.getEntriesByType('resource').filter((e) => /\\.css/.test(e.name)).length;
            })()`);
            snap.resources = await page.evaluate(`performance.getEntriesByType('resource')
                .filter((e) => /\\/(demos|js)\\//.test(e.name))
                .map((e) => e.name.replace(/^.*\\//, '') + ' ' + Math.round(e.duration) + 'ms')`);
            snap.frames = await page.evaluate(`new Promise((res) => {
                let n = 0;
                requestAnimationFrame(function f() { n++; requestAnimationFrame(f); });
                setTimeout(() => res(n), 500);
            })`, true);
            result.failures.push(state === 'fallback' ? `fallback shown: ${snap.fallback}`
                : `not ready after ${LOAD_TIMEOUT} ms (status "${snap.status}", ${snap.visibility}, ${snap.frames} frames in 0.5 s; ` +
                  `scripts ran: ${snap.scriptsRan}; document: ${snap.readyState}; fetched: ${snap.resources.join(', ') || 'no scripts'}; ` +
                  `unfinished: ${[...page.inflight.values()].map((r) => `${r.url.replace(/^.*\//, '')} ${r.status} ${Date.now() - r.t} ms`).join(', ') || 'none'})`);
            await save('', await page.screenshot());
            return result;
        }

        await delay(RUN_MS);
        // A demo that cannot keep real time drops to a lower quality level and
        // loads again (WAT-3), a few seconds in. Wait until the page has been
        // ready for a while without reloading.
        for (let k = 0; k < 3; k++) {
            if (await page.evaluate(`(${READY})()`) === 'ready') {
                if (!tc.quality && k === 0 && (await page.evaluate(`document.querySelector('#ctl-quality .tag') !== null`))) {
                    // The level was chosen automatically and may still drop: give it time.
                    await delay(3500);
                    if (await page.evaluate(`(${READY})()`) === 'ready') break;
                } else {
                    break;
                }
            }
            result.problems.push({ step: 'run', kind: 'warning', text: 'the page loaded the demo again (automatic quality drop)' });
            if ((await page.waitFor(READY, LOAD_TIMEOUT)) !== 'ready') {
                result.failures.push('not ready after reloading');
                break;
            }
            await delay(RUN_MS);
        }
        // Animation frames per second over one second: SwiftShader is slow, so this
        // explains a low speed readout.
        result.fps = await page.evaluate(`new Promise((res) => {
            let n = 0;
            const t0 = performance.now();
            const f = () => { n++; if (performance.now() - t0 < 1000) requestAnimationFrame(f); else res(n); };
            requestAnimationFrame(f);
        })`, true);
        let snap = await page.snapshot();
        result.snapshot = snap;
        const c = snap.canvas;
        const clip = { x: c.x, y: c.y, width: Math.min(c.w, snap.innerWidth - c.x), height: Math.min(c.h, snap.innerHeight - c.y) };

        // The whole viewport, for the layout; the canvas alone, for the pixels.
        await save('', await page.screenshot());
        const a = decodePng(await page.screenshot(clip));
        result.stats = imageStats(a);
        result.blank = isBlank(result.stats);
        await delay(400);
        const b = decodePng(await page.screenshot(clip));
        result.moving = Math.round(changedFraction(a, b) * 1000) / 10;

        if (result.blank) result.failures.push(`blank canvas (${result.stats.colours} colours, dominant ${(result.stats.dominant * 100).toFixed(1)}%)`);
        if (snap.poster) result.failures.push('poster still shown');
        if (!snap.readouts.length) result.failures.push('no readouts built');
        if (snap.scrollWidth > snap.innerWidth + 1) result.failures.push(`page scrolls sideways (${snap.scrollWidth} > ${snap.innerWidth})`);
        if (c.w < 50 || c.h < 50) result.failures.push(`canvas too small (${c.w} x ${c.h})`);
        if (vp.touch && !snap.coarse) result.problems.push({ step: 'run', kind: 'warning', text: 'touch emulation did not give (pointer: coarse)' });

        // Drag through the middle of the visible canvas.
        const yMid = clip.y + clip.height * 0.55;
        const x0 = clip.x + clip.width * 0.3, x1 = clip.x + clip.width * 0.7;
        page.step = 'drag';
        if (vp.touch) {
            await page.touchDrag(x0, yMid, x1, yMid - clip.height * 0.1);
            await page.touchExtra(clip.x + clip.width * 0.5, clip.y + clip.height * 0.4);
        } else {
            await page.mouseDrag(x0, yMid, x1, yMid - clip.height * 0.1);
        }
        await delay(600);
        const after = imageStats(decodePng(await page.screenshot(clip)));
        if (isBlank(after)) result.failures.push('blank canvas after the drag');
        await save('-drag', await page.screenshot());

        // Laptop: every tool, action and scene (catches traps in rarely used code).
        // Once per demo: its quality levels share all of that code.
        if (!vp.touch && !tc.quality && !opt['no-explore']) {
            for (let i = 0; i < snap.tools.length; i++) {
                page.step = `tool ${snap.tools[i]}`;
                await page.evaluate(`document.querySelectorAll('#ctl-tools button')[${i}].click()`);
                await page.mouseDrag(x1, yMid - clip.height * 0.2, x0, yMid + clip.height * 0.1, 10);
                await delay(250);
                result.explored.push(page.step);
            }
            for (let i = 0; i < snap.actions.length; i++) {
                page.step = `action ${snap.actions[i]}`;
                await page.evaluate(`document.querySelectorAll('#ctl-actions button')[${i}].click()`);
                await delay(250);
                result.explored.push(page.step);
            }
            for (const s of snap.scenes) {
                page.step = `scene ${s.name}`;
                await page.evaluate(`(() => {
                    const sel = document.getElementById('ctl-scene-select');
                    sel.value = ${JSON.stringify(s.value)};
                    sel.dispatchEvent(new Event('change'));
                })()`);
                await delay(900);
                // The hint over the canvas after the change: the scene's own
                // tool may differ (Empty tank selects Pour), and its hint should show.
                result.sceneHints[s.name] = await page.evaluate(`(() => {
                    const h = document.getElementById('hint');
                    return (h.classList.contains('is-hidden') ? '(hidden) ' : '') + h.textContent;
                })()`);
                const png = await page.screenshot(clip);
                const st = imageStats(decodePng(png));
                if (isBlank(st)) result.failures.push(`blank canvas in scene "${s.name}"`);
                await save(`-scene${s.value}`, png);
                await page.mouseDrag(x0, yMid, x1, yMid, 8);
                await delay(200);
                result.explored.push(page.step);
            }
            page.step = 'end';
            snap = await page.snapshot();
            if (snap.fallback) result.failures.push(`fallback shown after exploring: ${snap.fallback}`);
        }
        return result;
    } catch (err) {
        result.failures.push(`harness: ${err.message}`);
        return result;
    } finally {
        result.problems.push(...page.problems);
        const errors = result.problems.filter((p) => p.kind === 'error');
        if (errors.length) result.failures.push(`${errors.length} console error(s)`);
        result.ok = result.failures.length === 0;
        cdp.listeners.delete(sessionId);
        await cdp.send('Target.closeTarget', { targetId }).catch(() => {});
    }
}

/** Full-page screenshots of the default demo, for the layout below the stage. */
async function fullPage(cdp, baseUrl, vp) {
    const { targetId } = await cdp.send('Target.createTarget', { url: 'about:blank' });
    const { sessionId } = await cdp.send('Target.attachToTarget', { targetId, flatten: true });
    const page = new Page(cdp, sessionId, targetId);
    try {
        await page.send('Page.enable');
        await page.send('Emulation.setDeviceMetricsOverride', {
            width: vp.width, height: vp.height, deviceScaleFactor: 1, mobile: vp.mobile,
        });
        if (vp.touch) await page.send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
        await page.send('Page.navigate', { url: baseUrl });
        await page.waitFor(READY, LOAD_TIMEOUT);
        await delay(1000);
        const m = await page.send('Page.getLayoutMetrics');
        const size = m.cssContentSize || m.contentSize;
        const r = await page.send('Page.captureScreenshot', {
            format: 'png', captureBeyondViewport: true,
            clip: { x: 0, y: 0, width: vp.width, height: Math.min(size.height, 6000), scale: 1 },
        });
        const file = path.join(OUT, `page-${vp.name}.png`);
        await writeFile(file, Buffer.from(r.data, 'base64'));
        return path.relative(repo, file);
    } finally {
        cdp.listeners.delete(sessionId);
        await cdp.send('Target.closeTarget', { targetId }).catch(() => {});
    }
}

/* ---- Main ------------------------------------------------------------------------ */

async function main() {
    // As a data: URL, so Node needs no package.json to read it as a module.
    const manifestSrc = await readFile(path.resolve(repo, opt.manifest), 'utf8');
    const { DEMOS } = await import(`data:text/javascript;base64,${Buffer.from(manifestSrc).toString('base64')}`);
    /** @type {{name: string, hash: string, quality?: string}[]} */
    let cases = [];
    for (const d of DEMOS) {
        cases.push({ name: d.id, hash: d.id });
        for (const v of d.variants || []) cases.push({ name: `${d.id}-${v.id}`, hash: d.id, quality: v.label });
    }
    if (opt.only) {
        const want = new Set(opt.only.split(',').map((s) => s.trim()));
        cases = cases.filter((c) => want.has(c.name) || want.has(c.hash));
    }
    // A name from VIEWPORTS, or WxH[@dpr][t] for another size (t: touch).
    const viewports = opt.viewports.split(',').map((v) => {
        v = v.trim();
        if (VIEWPORTS[v]) return VIEWPORTS[v];
        const m = v.match(/^(\d+)x(\d+)(?:@([\d.]+))?(t?)$/);
        if (!m) throw new Error(`unknown viewport "${v}"`);
        const touch = m[4] === 't';
        return { name: v, width: Number(m[1]), height: Number(m[2]), dpr: Number(m[3] || 1), mobile: touch, touch, suffix: `-${v}` };
    });
    await mkdir(OUT, { recursive: true });

    let server = null;
    let baseUrl = opt.url;
    if (!baseUrl) {
        server = await startServer(path.resolve(repo, opt.dist));
        baseUrl = server.url;
    }
    const chrome = await startChrome();
    const cdp = new Cdp(chrome.ws);
    await cdp.open();

    const results = [];
    let fatal = null;
    try {
        const ver = await cdp.send('Browser.getVersion');
        console.log(`smoke: ${ver.product} at ${baseUrl} (${opt.gpu ? 'GPU' : 'SwiftShader'})`);
        for (const vp of viewports) {
            for (const tc of cases) {
                const r = await runCase(cdp, baseUrl, tc, vp);
                results.push(r);
                const st = r.stats ? `${r.stats.colours} colours, top ${(r.stats.dominant * 100).toFixed(1)}%` : '-';
                const errs = r.problems.filter((p) => p.kind === 'error').length;
                const warns = r.problems.filter((p) => p.kind === 'warning').length;
                console.log(`${r.ok ? 'ok  ' : 'FAIL'} ${(r.case + ' ' + vp.name).padEnd(22)} errors ${errs}, warnings ${warns}, ` +
                    `blank ${r.blank}, moving ${r.moving}%, ${r.fps} fps, ${st}` +
                    (r.snapshot ? `, readouts [${r.snapshot.readouts.join('; ')}]` : ''));
                for (const f of r.failures) console.log(`       - ${f}`);
                for (const p of r.problems) console.log(`       ${p.kind === 'error' ? '!' : '~'} [${p.step}] ${p.text}`);
            }
            if (!opt.only) {
                try {
                    console.log(`       full page: ${await fullPage(cdp, baseUrl, vp)}`);
                } catch (err) {
                    console.log(`       full page (${vp.name}) failed: ${err.message}`);
                }
            }
        }
    } catch (err) {
        fatal = err;
    } finally {
        cdp.close();
        chrome.child.kill('SIGTERM');
        if (server) server.child.kill('SIGTERM');
        await new Promise((r) => {
            if (chrome.child.exitCode !== null) r(undefined);
            else {
                chrome.child.once('exit', () => r(undefined));
                setTimeout(() => { chrome.child.kill('SIGKILL'); r(undefined); }, 3000);
            }
        });
        await rm(chrome.profile, { recursive: true, force: true }).catch(() => {});
    }
    await writeFile(path.join(OUT, 'smoke.json'), JSON.stringify(results, null, 2) + '\n');
    if (fatal) throw fatal;
    const failed = results.filter((r) => !r.ok);
    console.log(`smoke: ${results.length - failed.length} of ${results.length} passed; screenshots in ${path.relative(repo, OUT)}/`);
    return failed.length ? 1 : 0;
}

main().then((code) => process.exit(code), (err) => {
    console.error(`smoke: ${err.stack || err.message}`);
    process.exit(2);
});
