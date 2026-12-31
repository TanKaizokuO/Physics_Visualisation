#!/usr/bin/env node
// smoke.mjs: a headless-Chrome smoke test of the built site (Node 22 built-ins only).
//
// For every demo in web/js/manifest.js (and each quality level of a demo that
// has several), on a laptop viewport (1440 x 900, mouse) and a phone viewport
// (390 x 844, touch, 2x pixels), it:
//   - loads the page and waits until the demo draws (poster hidden, no status);
//   - collects console errors, uncaught exceptions and failed requests, the
//     physics Worker's included;
//   - checks that the canvas is not blank (decodes a screenshot of it and
//     checks it is not one colour) and whether it moves;
//   - checks that the controls were built and the page does not scroll sideways;
//   - checks that a hash readout shows all its hexadecimal digits (16 for 64 bits);
//   - drags on the canvas with the mouse (laptop) or a finger (phone);
//   - on the laptop: tries every tool, every action and every scene (once
//     per demo, not per quality level); checks that there is one "Inside view"
//     chip per overlay parameter of the demo's info and that each one toggles;
//     that the small chart shows without a click when the demo has charts, that
//     "All charts" opens every chart, that each has ink, and that the equations
//     fold shows when there are equations; that Escape closes "More"; and that the About panel's "See it
//     measured" links open their test scenes;
//   - saves screenshots in build/shots/ (<case>.png, <case>-phone.png, ...).
// The bare URL opens the landing page, checked once for each viewport: one card
// per demo with its result, the totals line, no WebAssembly fetched.
//   - checks where the physics runs (html[data-physics]): on the page with
//     ?worker=0, in a Worker otherwise;
// Then a few checks of their own (--extras, all by default):
//   bitcheck  circles on the laptop, untouched, reaches "Same result as the
//             native engine, bit for bit" (3,600 steps: a minute at full speed,
//             several on SwiftShader; it waits as long as the steps keep coming);
//   share     a share link round trip: settings changed through the controls,
//             "Share link", the link opened in a new tab gives the same settings;
//   ghost     the autoplay hand (#ghost) gets .is-on within 10 s, goes away when
//             the mouse moves, and never shows under prefers-reduced-motion;
//   tilt      on the phone, "Tilt to pour" follows a DeviceOrientation override.
// Everything is checked through the page (DOM, input events), never through
// its internals, so it holds whether physics runs on the main thread or in a
// Worker; and all of it runs once per mode in --query (by default twice: the
// page as it is, physics in a Worker, and with ?worker=0, physics on the page's
// thread). The demo's info (overlay parameters) is read by loading its built
// module in Node.
//
// It drives Chrome over the DevTools protocol (tools/cdp.mjs), and serves
// dist/ with tools/serve.mjs on a free port unless --url is given.
//
// Usage: node tools/smoke.mjs [--dist dist] [--url http://127.0.0.1:8090/]
//          [--out build/shots] [--chrome google-chrome] [--only water,circles]
//          [--viewports laptop,phone] [--run 2000] [--gpu] [--no-sandbox]
//          [--extras bitcheck,share,ghost,tilt | none] [--query default,worker=0]
// Exit status: 0 if every case passed, 1 if any failed, 2 on a setup error.

import { mkdir, readdir, writeFile } from 'node:fs/promises';
import path from 'node:path';
import process from 'node:process';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { Cdp, Page, decodePng, delay, readManifest, repo, startChrome, startServer, stopChrome } from './cdp.mjs';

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
        // Generous: a loaded CI runner (2 to 4 cores, SwiftShader) is slow, and a page that is
        // ready ends the wait at once.
        timeout: { type: 'string', default: '60000' },
        gpu: { type: 'boolean', default: false },
        'no-sandbox': { type: 'boolean', default: !!process.env.CI },
        'no-explore': { type: 'boolean', default: false },
        extras: { type: 'string', default: 'bitcheck,share,ghost,tilt' },
        // Query strings for the page, one run of everything per item; "default" is none.
        query: { type: 'string', default: 'default,worker=0' },
    },
});

const RUN_MS = Number(opt.run);
const LOAD_TIMEOUT = Number(opt.timeout);
const OUT = path.resolve(opt.out);
const DIST = path.resolve(repo, opt.dist);

const VIEWPORTS = {
    laptop: { name: 'laptop', width: 1440, height: 900, dpr: 1, mobile: false, touch: false, suffix: '' },
    phone: { name: 'phone', width: 390, height: 844, dpr: 2, mobile: true, touch: true, suffix: '-phone' },
};

/**
 * The mode being run: a query string for the page (from --query), the suffix of its
 * screenshots, and where the physics should run (html[data-physics]).
 * @type {{name: string, query: string, suffix: string, physics: RegExp}}
 */
let MODE = { name: 'default', query: '', suffix: '', physics: /^worker(-shared)?$/ };

/** @param {string} item  one item of --query */
function modeOf(item) {
    const query = item === 'default' ? '' : item.replace(/^\?/, '');
    const params = new URLSearchParams(query);
    return {
        name: query ? `?${query}` : 'default',
        query,
        suffix: query ? `-${query.replace(/[^a-z0-9]+/gi, '')}` : '',
        physics: params.get('worker') === '0' ? /^page$/ : /^worker(-shared)?$/,
    };
}

/** The base URL with the mode's query string. */
function withMode(baseUrl) {
    const u = new URL(baseUrl);
    if (MODE.query) u.search = `?${MODE.query}`;
    return u.href;
}

/**
 * The bit-for-bit check runs 3,600 steps. At 2 frames a second (SwiftShader on a loaded
 * machine) the page simulates 1/15 s a second (the 1/30 s cap per frame), so the run can
 * take 15 minutes; it is judged by the page at the exact step whatever the speed. The
 * check waits while the step count keeps rising and gives up when it stalls.
 */
const BITCHECK_STALL_MS = 60000;
const BITCHECK_LIMIT_MS = 30 * 60000;

/**
 * How long a demo at a level the page picked must run without loading again before it
 * counts as settled. main.js drops one level after two slow one-second speed windows in
 * a row, skipping the first window (WAT-3): about 3 s after the first frame, up to twice
 * that at 1 or 2 frames a second, as a window ends on the first frame after its second.
 */
const QUIET_MS = 10000;

/**
 * A "See it measured" link loads its scene and scrolls the stage into view, smoothly
 * unless reduced motion is asked for (main.js). The scroll moves only when a frame is
 * drawn: with cloth on SwiftShader at about one frame a second it began after 5 s and
 * ended, stage at the top, after 5.8 s (30 December 2026).
 */
const MEASURE_MS = 20000;

/* ---- Images ------------------------------------------------------------------ */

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

/** How long a newly picked scene has to show something. The 500 pendulums take
 *  about 6 s of simulated time to fan out, which SwiftShader runs slowly. */
const SCENE_FILL_MS = 90000;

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

/**
 * Pixels of a chart drawn in a series colour (charts.js: measured --accent,
 * second series, reference --warn), as opposed to the backing, grid and labels,
 * which are greys.
 */
function inkPixels(img) {
    const inks = [[0x63, 0xd0, 0xe6], [0xd6, 0x9c, 0xf2], [0xe8, 0xb0, 0x4a]];
    let n = 0;
    for (let i = 0; i < img.width * img.height; i++) {
        const o = i * 4;
        const r = img.data[o], g = img.data[o + 1], b = img.data[o + 2];
        if (Math.max(r, g, b) - Math.min(r, g, b) < 40) continue; // grey: grid, axes, text
        if (inks.some(([R, G, B]) => Math.abs(r - R) + Math.abs(g - G) + Math.abs(b - B) < 120)) n++;
    }
    return n;
}

/* ---- The demos' info, from their built modules ------------------------------------ */

/** @type {Map<string, any>} */
const infoCache = new Map();

/** The built manifest (module paths with content hashes) in dist/js/. */
async function builtManifest() {
    const files = await readdir(path.join(DIST, 'js'));
    const f = files.find((x) => /^manifest(\.[0-9a-f]+)?\.js$/.test(x));
    if (!f) throw new Error(`no manifest in ${path.join(DIST, 'js')}`);
    return readManifest(path.join(DIST, 'js', f));
}

/**
 * demo_info of a demo, parsed, from its built module run in Node.
 * @param {string} id  demo id
 */
async function demoInfo(id) {
    if (infoCache.has(id)) return infoCache.get(id);
    const { DEMOS } = await builtManifest();
    const d = DEMOS.find((x) => x.id === id);
    if (!d) throw new Error(`${id} is not in the built manifest`);
    const v = d.variants ? d.variants.find((x) => !x.threads) : null;
    const mod = v ? v.module : d.module, wasm = v ? v.wasm : d.wasm;
    const m = await import(pathToFileURL(path.join(DIST, mod)).href);
    const inst = await m.default({ locateFile: () => path.join(DIST, wasm), print: () => {}, printErr: () => {} });
    const info = JSON.parse(inst.UTF8ToString(inst._demo_info()));
    infoCache.set(id, info);
    return info;
}

/* ---- One page ------------------------------------------------------------------ */

// Only our page counts: right after Page.navigate the old about:blank document
// may still answer.
const READY = `() => {
    const $ = (id) => document.getElementById(id);
    if (!location.protocol.startsWith('http') || !$('fallback')) return '';
    if (!$('fallback').hidden) return 'fallback';
    // html[data-physics] is set once the demo runs and the stage has its final shape.
    if (!document.documentElement.dataset.physics) return '';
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
        tools: texts('#ctl-tools button, #ctl-tools-more button'),
        scenes: [...document.querySelectorAll('#ctl-scene-select option')].map((o) => ({ value: o.value, name: o.textContent })),
        actions: texts('#ctl-actions button'),
        params: document.querySelectorAll('#ctl-knobs .param, #ctl-params .param').length,
        quality: [...document.querySelectorAll('#ctl-quality button')].map((b) => b.textContent + (b.getAttribute('aria-pressed') === 'true' ? '*' : '')),
        readouts: [...document.querySelectorAll('#readouts .readout')].map((e) => e.querySelector('dt').textContent + ' ' + e.querySelector('dd').textContent),
        hashes: [...document.querySelectorAll('#readouts .readout--hash')].map((e) => ({ title: e.title, text: e.querySelector('dd').textContent })),
        notice: $('notice').classList.contains('is-visible') ? $('notice').textContent : '',
        coarse: matchMedia('(pointer: coarse)').matches,
        hidden: document.hidden,
        scrollWidth: document.documentElement.scrollWidth,
        innerWidth: innerWidth,
        innerHeight: innerHeight,
        title: document.title,
        physics: document.documentElement.dataset.physics || '',
    };
})()`;

/**
 * Open a tab with a viewport, optionally under reduced motion.
 * @param {Cdp} cdp
 * @param {typeof VIEWPORTS.laptop} vp
 * @param {{reducedMotion?: boolean}} [o]
 */
async function openTab(cdp, vp, o = {}) {
    const page = await Page.open(cdp);
    await page.send('Runtime.enable');
    await page.send('Log.enable');
    await page.send('Network.enable');
    await page.send('Page.enable');
    await page.watchWorkers();
    await page.send('Emulation.setDeviceMetricsOverride', {
        width: vp.width, height: vp.height, deviceScaleFactor: vp.dpr, mobile: vp.mobile,
    });
    if (vp.touch) await page.send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
    await page.send('Emulation.setFocusEmulationEnabled', { enabled: true });
    if (o.reducedMotion) {
        await page.send('Emulation.setEmulatedMedia', { features: [{ name: 'prefers-reduced-motion', value: 'reduce' }] });
    }
    await page.send('Page.bringToFront');
    return page;
}

/** @param {Page} page @param {string} href */
async function navigate(page, href) {
    const nav = await page.send('Page.navigate', { url: href });
    if (nav.errorText) throw new Error(`navigation failed: ${nav.errorText}`);
}

/** The centre of an element in CSS pixels, scrolled into view; null if it has no box. */
function centreOf(page, selector) {
    return page.evaluate(`(() => {
        const el = document.querySelector(${JSON.stringify(selector)});
        if (!el) return null;
        el.scrollIntoView({ block: 'center', behavior: 'instant' });
        const r = el.getBoundingClientRect();
        return r.width > 0 && r.height > 0 ? { x: r.left + r.width / 2, y: r.top + r.height / 2 } : null;
    })()`);
}

/**
 * A condition for page.waitFor: true once the element's box has not moved for ms.
 * @param {string} sel  CSS selector
 * @param {number} ms
 */
function stillExpr(sel, ms) {
    return `(() => {
        let last = '', since = 0;
        return () => {
            const el = document.querySelector(${JSON.stringify(sel)});
            if (!el) return false;
            const r = el.getBoundingClientRect();
            const key = [r.x, r.y, r.width, r.height].map(Math.round).join();
            const now = performance.now();
            if (key !== last) { last = key; since = now; return false; }
            return now - since >= ${ms};
        };
    })()`;
}

/**
 * Open the "More" panel with a click (a tap on a touch screen), as a visitor
 * does: the chips, "Share link" and "Tilt" are behind it.
 * @param {Page} page
 * @param {boolean} [touch]
 */
async function openMore(page, touch = false) {
    if (await page.evaluate(`!document.getElementById('drawer').hidden`)) return;
    const at = await centreOf(page, '#btn-more');
    if (!at) throw new Error('the "More" button has no box');
    if (touch) await page.touchTap(at.x, at.y);
    else await page.mouseClick(at.x, at.y);
    if (!await page.waitFor(`() => !document.getElementById('drawer').hidden &&
        document.getElementById('btn-more').getAttribute('aria-expanded') === 'true'`, 5000)) {
        throw new Error('"More" did not open');
    }
    // The panel scrolls itself into view, smoothly. A slow machine (CI) can
    // still be scrolling after a fixed delay, and a click then lands beside its
    // target, so wait until the panel's box holds still for 300 ms.
    if (!await page.waitFor(stillExpr('#drawer', 300), 10000)) {
        throw new Error('"More" kept moving for 10 s');
    }
}

/* ---- Checks of one loaded demo --------------------------------------------------- */

/** Hash readouts show every digit: "64-bit hash" means 16 hexadecimal digits. */
function hashFailures(snap, demo) {
    const out = [];
    for (const hsh of snap.hashes) {
        const bits = Number((hsh.title.match(/(\d+)-bit/) || [])[1]);
        const digits = hsh.text.replace(/[\s\u2009]/g, '');
        const want = bits > 0 ? bits / 4 : 16;
        if (!new RegExp(`^[0-9a-f]{${want}}$`).test(digits)) out.push(`hash readout "${hsh.text}" is not ${want} hex digits`);
    }
    // The circle demo has a 64-bit state hash (demos/circles/circles.h).
    if (demo === 'circles' && !snap.hashes.some((x) => /^[0-9a-f]{16}$/.test(x.text.replace(/[\s\u2009]/g, '')))) {
        out.push('no hash readout with 16 hex digits');
    }
    return out;
}

/**
 * "Inside view": one chip per overlay parameter (ui.js leaves out the tool
 * parameter), and each chip turns on and off again.
 * @param {Page} page
 * @param {any} info
 */
async function insideFailures(page, info) {
    const out = [];
    await openMore(page);
    const want = info.params.filter((p) => p.overlay && p.id !== info.tool_param).map((p) => p.name);
    const chips = await page.evaluate(`[...document.querySelectorAll('#ctl-inside .chip')].map((b) => b.textContent.trim())`);
    if (chips.length !== want.length || chips.some((c, i) => c !== want[i])) {
        out.push(`Inside view chips [${chips.join(', ')}], overlay parameters [${want.join(', ')}]`);
    }
    for (let i = 0; i < chips.length; i++) {
        const sel = `#ctl-inside .chip:nth-of-type(${i + 1})`;
        // An overlay may start on (boxes' "Joint loads"): each click flips it.
        const first = await page.evaluate(`document.querySelector(${JSON.stringify(sel)}).getAttribute('aria-pressed')`);
        const want = first === 'true' ? 'false,true' : 'true,false';
        const states = [];
        for (let k = 0; k < 2; k++) {
            // A smooth scroll (the panel's, or a late one from "See it measured",
            // which moves only when a frame is drawn) can move the chip between the
            // press and the release, and then no click fires: wait until it holds still.
            await page.waitFor(stillExpr(sel, 500), 10000);
            const at = await centreOf(page, sel);
            if (!at) { out.push(`chip "${chips[i]}" has no box`); break; }
            await page.mouseClick(at.x, at.y);
            // Wait up to 2 s for the flip, not a fixed 150 ms: on a slow machine
            // the page may still be busy when the click arrives.
            const expect = want.split(',')[k];
            states.push(await page.waitFor(`() => {
                const v = document.querySelector(${JSON.stringify(sel)}).getAttribute('aria-pressed');
                return v === ${JSON.stringify(expect)} ? v : '';
            }`, 2000) || await page.evaluate(`document.querySelector(${JSON.stringify(sel)}).getAttribute('aria-pressed')`));
        }
        if (states.join() !== want) out.push(`chip "${chips[i]}" went ${states.join(' then ')} from ${first} (want ${want.replace(',', ' then ')})`);
    }
    // Escape closes the panel and gives the focus back to "More".
    const closed = await page.evaluate(`(() => {
        document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true, cancelable: true }));
        return document.getElementById('drawer').hidden && document.activeElement === document.getElementById('btn-more') &&
            document.getElementById('btn-more').getAttribute('aria-expanded') === 'false';
    })()`);
    if (!closed) out.push('Escape did not close "More" and focus its button');
    await page.evaluate(`window.scrollTo({ top: 0, behavior: 'instant' })`);
    return out;
}

/**
 * The live proof: the small chart is always there when the info has charts, and
 * has ink; a click on "All charts" opens the fold with every chart, each with
 * ink in a series colour; the equations have their own fold. Returns failures
 * and how many charts were checked.
 * @param {Page} page
 * @param {any} info
 * @param {string} where
 */
async function proofFailures(page, info, where) {
    const out = [];
    const wantStrip = info.charts.length > 0;
    const has = (id) => page.evaluate(`(() => {
        const p = document.getElementById(${JSON.stringify(id)});
        return !p.hidden && p.getBoundingClientRect().height > 0;
    })()`);
    const shown = await has('proof');
    if (shown !== wantStrip) out.push(`${where}: "All charts" fold ${shown ? 'shown' : 'hidden'}, info has ${info.charts.length} charts`);
    const equations = await has('equations-fold');
    if (equations !== info.equations.length > 0) out.push(`${where}: equations fold ${equations ? 'shown' : 'hidden'}, info has ${info.equations.length} equations`);
    const small = await has('mini');
    if (small !== wantStrip) out.push(`${where}: small chart ${small ? 'shown' : 'hidden'}, info has ${info.charts.length} charts`);
    if (!shown) return { failures: out, charts: 0 };
    if (small) {
        // Without any click: the small chart draws as the demo runs.
        await page.evaluate(`document.getElementById('mini').scrollIntoView({ block: 'center', behavior: 'instant' })`);
        await delay(900);
        const c = await page.evaluate(`(() => {
            const el = document.querySelector('#mini-plot:not([hidden]) .chart:not([hidden]) canvas');
            if (!el) return null;
            const c = el.getBoundingClientRect();
            return { x: c.left + scrollX, y: c.top + scrollY, w: c.width, h: c.height };
        })()`);
        if (!c) out.push(`${where}: the small chart has no chart in it`);
        else {
            let ink = 0;
            for (let k = 0; k < 6 && ink < 30; k++) {
                if (k) await delay(1000);
                ink = inkPixels(decodePng(await page.screenshot({ x: Math.round(c.x), y: Math.round(c.y), width: Math.floor(c.w), height: Math.floor(c.h) })));
            }
            if (ink < 30) out.push(`${where}: the small chart has no ink (${ink} pixels in a series colour)`);
        }
        const at = await centreOf(page, '#btn-charts');
        if (at) await page.mouseClick(at.x, at.y);
        if (!await page.evaluate(`document.getElementById('proof').open`)) out.push(`${where}: "All charts" did not open the fold`);
    }
    // On screen, so it draws; it then gets a few chart refreshes.
    await page.evaluate(`document.getElementById('proof').scrollIntoView({ block: 'start', behavior: 'instant' })`);
    await delay(900);
    const boxes = await page.evaluate(`[...document.querySelectorAll('#charts .chart')]
        .filter((f) => !f.hidden && !document.getElementById('charts').hidden)
        .map((f) => {
            const c = f.querySelector('canvas').getBoundingClientRect();
            // Screenshot clips are in page coordinates, not the viewport's.
            return { title: f.querySelector('.chart-title').textContent, x: c.left + scrollX, y: c.top + scrollY, w: c.width, h: c.height };
        })`);
    let checked = 0;
    for (const b of boxes) {
        if (b.w < 20 || b.h < 20) continue;
        // A chart redraws a few times a second at best; at a frame or two a second its
        // first points may take a few seconds to arrive.
        let ink = 0;
        for (let k = 0; k < 6; k++) {
            if (k) await delay(1000);
            const img = decodePng(await page.screenshot({ x: Math.round(b.x), y: Math.round(b.y), width: Math.floor(b.w), height: Math.floor(b.h) }));
            ink = inkPixels(img);
            if (ink >= 30) break;
        }
        checked++;
        if (ink < 30) out.push(`${where}: chart "${b.title}" has no ink (${ink} pixels in a series colour)`);
    }
    await page.evaluate(`window.scrollTo({ top: 0, behavior: 'instant' })`);
    await delay(300);
    return { failures: out, charts: checked };
}

/** The quality buttons: whether the page picked the level ("auto"), and which is pressed (0: lowest). */
const LEVEL = `(() => {
    const all = [...document.querySelectorAll('#ctl-quality button')];
    const i = all.findIndex((b) => b.getAttribute('aria-pressed') === 'true');
    return { auto: document.querySelector('#ctl-quality .tag') !== null, index: i, label: i >= 0 ? all[i].textContent.trim() : '' };
})()`;

/**
 * Wait until the demo has loaded and will not load again on its own. At a level the page
 * picked (the "auto" tag) a demo that cannot keep real time drops one level and loads
 * again, poster, "Loading…" and all (main.js onSpeedWindow, WAT-3), seconds after it
 * first drew. Settled: ready, and the level is not automatic, or is the lowest, or the
 * page ran QUIET_MS without dropping it. Returns '' or why it did not settle; each drop
 * is noted in result.checked, and must land on a lower level that runs again.
 * @param {Page} page
 * @param {any} result
 */
async function settle(page, result) {
    for (let drops = 0; drops < 4; drops++) {
        const lv = await page.evaluate(LEVEL);
        if (!lv.auto || lv.index <= 0) return '';
        // A drop shows as a page that is not ready, or as another level pressed.
        const dropped = await page.waitFor(`() => {
            const lv = ${LEVEL};
            return (${READY})() !== 'ready' || lv.index !== ${lv.index} ? 'drop' : '';
        }`, QUIET_MS);
        if (!dropped) return '';
        if ((await page.waitFor(READY, LOAD_TIMEOUT)) !== 'ready') {
            return `not ready ${LOAD_TIMEOUT} ms after the automatic quality drop from ${lv.label}`;
        }
        const now = await page.evaluate(LEVEL);
        const said = await page.evaluate(`document.getElementById('notice').textContent`);
        result.checked.push(`automatic quality drop: ${lv.label} -> ${now.label}, notice "${said}"`);
        if (!(now.index >= 0 && now.index < lv.index)) return `after the automatic quality drop from ${lv.label} the level is "${now.label}"`;
        if (!now.auto) return 'after the automatic quality drop the level is no longer marked "auto"';
    }
    return 'the demo dropped its quality level again and again';
}

/* ---- One case ------------------------------------------------------------------- */

/**
 * @param {Cdp} cdp
 * @param {string} baseUrl
 * @param {{name: string, hash: string, quality?: string}} tc
 * @param {typeof VIEWPORTS.laptop} vp
 */
async function runCase(cdp, baseUrl, tc, vp) {
    const label = `${tc.name}${vp.suffix}${MODE.suffix}`;
    const result = {
        case: tc.name, viewport: vp.name, mode: MODE.name, ok: false, blank: null, moving: null, fps: null, stats: null,
        failures: /** @type {string[]} */ ([]), problems: [], snapshot: null, shots: [], explored: [], sceneHints: {},
        checked: /** @type {string[]} */ ([]),
    };
    const page = await openTab(cdp, vp);
    const shotPath = (suffix) => path.join(OUT, `${label}${suffix}.png`);
    const save = async (suffix, png) => {
        const file = shotPath(suffix);
        await writeFile(file, png);
        result.shots.push(path.relative(repo, file));
    };
    try {
        const url = new URL(withMode(baseUrl));
        url.hash = tc.hash;
        await navigate(page, url.href);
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
            const snap = await page.evaluate(SNAPSHOT);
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
        // A demo that cannot keep real time drops to a lower quality level and loads
        // again (WAT-3): check the page after that, not in the middle of it.
        const unsettled = await settle(page, result);
        if (unsettled) {
            result.failures.push(unsettled);
            await save('', await page.screenshot());
            return result;
        }
        // Animation frames per second over one second: SwiftShader is slow, so this
        // explains a low speed readout.
        result.fps = await page.evaluate(`new Promise((res) => {
            let n = 0;
            const t0 = performance.now();
            const f = () => { n++; if (performance.now() - t0 < 1000) requestAnimationFrame(f); else res(n); };
            requestAnimationFrame(f);
        })`, true);
        let snap = await page.evaluate(SNAPSHOT);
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
        result.failures.push(...hashFailures(snap, tc.hash));
        if (!MODE.physics.test(snap.physics)) result.failures.push(`physics runs on "${snap.physics}" (html[data-physics]), want ${MODE.physics.source}`);
        result.checked.push(`physics: ${snap.physics}`);
        if (snap.hashes.length) result.checked.push(`hash readout ${snap.hashes.map((x) => x.text).join(', ')}`);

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

        // Laptop: every tool, action and scene (catches traps in rarely used code),
        // the inside view, the live proof and the About panel's test-scene links.
        // Once per demo: its quality levels share all of that code.
        if (!vp.touch && !tc.quality && !opt['no-explore']) {
            const info = await demoInfo(tc.hash);
            page.step = 'proof';
            const proof = await proofFailures(page, info, 'first scene');
            result.failures.push(...proof.failures);
            result.checked.push(`live proof: ${proof.charts} chart(s) with ink`);
            page.step = 'inside view';
            result.failures.push(...await insideFailures(page, info));
            result.checked.push(`inside view: ${info.params.filter((p) => p.overlay && p.id !== info.tool_param).length} chip(s)`);

            for (let i = 0; i < snap.tools.length; i++) {
                page.step = `tool ${snap.tools[i]}`;
                await page.evaluate(`document.querySelectorAll('#ctl-tools button, #ctl-tools-more button')[${i}].click()`);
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
                // A scene may open with very little to see (500 pendulums on top
                // of each other), so give it time before calling it blank.
                let png = await page.screenshot(clip);
                for (const end = Date.now() + SCENE_FILL_MS; isBlank(imageStats(decodePng(png))) && Date.now() < end;) {
                    await delay(500);
                    png = await page.screenshot(clip);
                }
                if (isBlank(imageStats(decodePng(png)))) result.failures.push(`blank canvas in scene "${s.name}"`);
                await save(`-scene${s.value}`, png);
                await page.mouseDrag(x0, yMid, x1, yMid, 8);
                await delay(200);
                result.explored.push(page.step);
            }

            // "See it measured: <test scene>" in the About panel opens that scene.
            const links = await page.evaluate(`[...document.querySelectorAll('#about-body .about-measure button')].map((b) => b.textContent.trim())`);
            for (let i = 0; i < links.length; i++) {
                page.step = `see it measured: ${links[i]}`;
                const at = await centreOf(page, `#about-body .about-measure button:nth-of-type(${i + 1})`);
                if (!at) {
                    result.failures.push(`"See it measured" link "${links[i]}" has no box`);
                    continue;
                }
                await page.mouseClick(at.x, at.y);
                // The link loads the scene and scrolls the stage into view, smoothly
                // (seconds at a frame or two a second): judge where the scroll ends, once
                // the page has not scrolled for a second.
                const where = `(() => {
                    const sel = document.getElementById('ctl-scene-select');
                    const opt = sel && sel.selectedOptions[0];
                    const r = document.getElementById('stage').getBoundingClientRect();
                    return { scene: opt ? opt.textContent.trim() : '', stageTop: Math.round(r.top), stageBottom: Math.round(r.bottom), scrollY: Math.round(scrollY) };
                })()`;
                const settled = await page.waitFor(`(() => {
                    let lastY = NaN, since = 0;
                    return () => {
                        const now = performance.now();
                        if (scrollY !== lastY) { lastY = scrollY; since = now; }
                        const w = ${where};
                        const onScreen = w.stageBottom > 0 && w.stageTop < innerHeight;
                        return w.scene === ${JSON.stringify(links[i])} && onScreen && now - since >= 1000 ? w : '';
                    };
                })()`, MEASURE_MS);
                const got = settled || await page.evaluate(where);
                if (got.scene !== links[i]) result.failures.push(`"See it measured: ${links[i]}" opened scene "${got.scene}"`);
                if (got.stageBottom <= 0 || got.stageTop >= snap.innerHeight) {
                    result.failures.push(`"See it measured: ${links[i]}" left the stage off screen after ${MEASURE_MS / 1000} s ` +
                        `(stage ${got.stageTop} to ${got.stageBottom} px, window ${snap.innerHeight} px, scrolled ${got.scrollY} px)`);
                }
                await delay(1500);
                const p2 = await proofFailures(page, info, `scene "${links[i]}"`);
                result.failures.push(...p2.failures);
                result.checked.push(`see it measured: ${links[i]} (${p2.charts} chart(s) with ink)`);
            }
            page.step = 'end';
            snap = await page.evaluate(SNAPSHOT);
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
        await page.close();
    }
}

/* ---- Checks of their own ------------------------------------------------------------ */

/**
 * Run one extra check in its own tab(s); `body` fills result.failures.
 * @param {string} name
 * @param {string} viewport
 * @param {(result: any, tabs: Page[]) => Promise<void>} body
 */
async function extraCase(name, viewport, body) {
    const result = { case: name, viewport, mode: MODE.name, ok: false, failures: /** @type {string[]} */ ([]), problems: [], checked: [] };
    const tabs = [];
    const t0 = Date.now();
    try {
        await body(result, tabs);
    } catch (err) {
        result.failures.push(`harness: ${err.message}`);
    } finally {
        for (const t of tabs) {
            result.problems.push(...t.problems);
            await t.close();
        }
        const errors = result.problems.filter((p) => p.kind === 'error');
        if (errors.length) result.failures.push(`${errors.length} console error(s)`);
        result.ok = result.failures.length === 0;
        result.seconds = Math.round((Date.now() - t0) / 100) / 10;
    }
    return result;
}

/** Circles, untouched on the laptop, reaches the bit-for-bit verdict. */
function bitcheckCase(cdp, baseUrl) {
    return extraCase('circles bit-for-bit', 'laptop', async (result, tabs) => {
        const page = await openTab(cdp, VIEWPORTS.laptop);
        tabs.push(page);
        const url = new URL(withMode(baseUrl));
        url.hash = 'circles';
        await navigate(page, url.href);
        if (await page.waitFor(READY, LOAD_TIMEOUT) !== 'ready') throw new Error('circles did not load');
        // Untouched: no mouse over the stage, nothing clicked. The page counts the steps
        // ("Step 1,234 of 3,600") and compares the hashes itself at the exact step.
        const t0 = Date.now();
        let verdict = '', best = -1, bestAt = t0, shows = '';
        for (;;) {
            const now = await page.evaluate(`(() => {
                const el = document.getElementById('bitcheck');
                const num = el.querySelector('.bitcheck-text .num');
                return { state: el.dataset.state || '', text: el.textContent.replace(/\\s+/g, ' ').trim(),
                    steps: el.dataset.state === 'counting' && num ? Number(num.textContent.replace(/[^0-9]/g, '')) : -1 };
            })()`);
            shows = now.text;
            if (/^(match|mismatch|missed|idle)$/.test(now.state)) {
                verdict = `${now.state}: ${now.text}`;
                break;
            }
            if (now.steps > best) {
                best = now.steps;
                bestAt = Date.now();
            }
            if (Date.now() - bestAt > BITCHECK_STALL_MS) throw new Error(`no new step for ${BITCHECK_STALL_MS / 1000} s (shows "${shows}")`);
            if (Date.now() - t0 > BITCHECK_LIMIT_MS) throw new Error(`no verdict after ${BITCHECK_LIMIT_MS / 60000} min (shows "${shows}")`);
            await delay(2000);
        }
        result.checked.push(`${verdict} (after ${Math.round((Date.now() - t0) / 1000)} s)`);
        if (!/^match: .*Same result as the native engine, bit for bit/.test(verdict)) result.failures.push(`verdict "${verdict}"`);
    });
}

/** A share link opened in a new tab gives the same scene and settings. */
function shareCase(cdp, baseUrl) {
    return extraCase('circles share link', 'laptop', async (result, tabs) => {
        const page = await openTab(cdp, VIEWPORTS.laptop);
        tabs.push(page);
        const url = new URL(withMode(baseUrl));
        url.hash = 'circles';
        await navigate(page, url.href);
        if (await page.waitFor(READY, LOAD_TIMEOUT) !== 'ready') throw new Error('circles did not load');
        // Through the controls: a scene from the menu, then Bounce and Friction sliders.
        page.step = 'change settings';
        await page.evaluate(`(() => {
            const sel = document.getElementById('ctl-scene-select');
            sel.value = '3';
            sel.dispatchEvent(new Event('change'));
        })()`);
        await delay(400);
        const setRange = (id, v) => page.evaluate(`(() => {
            const r = document.getElementById(${JSON.stringify(id)});
            r.value = ${JSON.stringify(String(v))};
            r.dispatchEvent(new Event('input', { bubbles: true }));
            r.dispatchEvent(new Event('change', { bubbles: true }));
            return r.value;
        })()`);
        await setRange('param-4', 0.65);
        await setRange('param-5', 1.25);
        const before = await page.evaluate(`({ scene: document.getElementById('ctl-scene-select').value,
            p4: document.getElementById('param-4').value, p5: document.getElementById('param-5').value })`);
        page.step = 'share';
        await openMore(page);
        const at = await centreOf(page, '#btn-share');
        await page.mouseClick(at.x, at.y);
        const link = await page.waitFor(`() => /[?&]p4=/.test(location.hash) ? location.href : ''`, 5000);
        if (!link) throw new Error(`the address did not get the link (${await page.evaluate('location.href')})`);
        const said = await page.waitFor(`() => document.getElementById('notice').textContent`, 3000);
        result.checked.push(`link ${new URL(link).hash}; notice "${said}"`);
        for (const want of ['scene=3', 'p4=0.65', 'p5=1.25']) {
            if (!new URL(link).hash.includes(want)) result.failures.push(`link ${new URL(link).hash} lacks ${want}`);
        }

        page.step = 'open the link';
        const other = await openTab(cdp, VIEWPORTS.laptop);
        tabs.push(other);
        await navigate(other, link);
        if (await other.waitFor(READY, LOAD_TIMEOUT) !== 'ready') throw new Error('the shared link did not load');
        await delay(300);
        const got = await other.evaluate(`({ scene: document.getElementById('ctl-scene-select').value,
            p4: document.getElementById('param-4').value, p5: document.getElementById('param-5').value })`);
        if (JSON.stringify(got) !== JSON.stringify(before)) result.failures.push(`opened link shows ${JSON.stringify(got)}, sender had ${JSON.stringify(before)}`);
        const again = await other.evaluate(`(async () => {
            document.getElementById('btn-share').click();
            await new Promise((r) => setTimeout(r, 300));
            return location.hash;
        })()`, true);
        if (again !== new URL(link).hash) result.failures.push(`sharing again gives ${again}, not ${new URL(link).hash}`);
    });
}

/** The autoplay hand: on within 10 s, off on a mouse move, never under reduced motion. */
function ghostCase(cdp, baseUrl) {
    return extraCase('water autoplay hand', 'laptop', async (result, tabs) => {
        const url = new URL(withMode(baseUrl));
        url.hash = 'water';
        const page = await openTab(cdp, VIEWPORTS.laptop);
        tabs.push(page);
        await navigate(page, url.href);
        if (await page.waitFor(READY, LOAD_TIMEOUT) !== 'ready') throw new Error('water did not load');
        const t0 = Date.now();
        const on = await page.waitFor(`() => document.getElementById('ghost').classList.contains('is-on')`, 10000);
        const after = Math.round((Date.now() - t0) / 100) / 10;
        if (!on) result.failures.push('the autoplay hand did not show within 10 s of the first frame');
        else {
            result.checked.push(`hand on after ${after} s`);
            const r = await page.evaluate(`(() => { const r = document.getElementById('stage').getBoundingClientRect(); return { x: r.left, y: r.top, w: r.width, h: r.height }; })()`);
            await page.mouseMove(r.x + r.w * 0.2, r.y + r.h * 0.2);
            await page.mouseMove(r.x + r.w * 0.25, r.y + r.h * 0.22);
            const off = await page.waitFor(`() => !document.getElementById('ghost').classList.contains('is-on')`, 1500);
            if (!off) result.failures.push('the autoplay hand stayed on after the mouse moved over the stage');
            else result.checked.push('hand off after a mouse move');
        }

        // Reduced motion: the page holds on the poster until Play; after Play it runs, but
        // autoplay never starts.
        const calm = await openTab(cdp, VIEWPORTS.laptop, { reducedMotion: true });
        tabs.push(calm);
        await navigate(calm, url.href);
        const held = await calm.waitFor(`() => document.getElementById('status').hidden && !document.getElementById('play').hidden`, LOAD_TIMEOUT);
        if (!held) throw new Error('under reduced motion the page did not hold with a Play button');
        await calm.evaluate(`document.getElementById('play').click()`);
        const seen = await calm.evaluate(`new Promise((res) => {
            const t0 = performance.now();
            const f = () => {
                if (document.getElementById('ghost').classList.contains('is-on')) res(true);
                else if (performance.now() - t0 > 11000) res(false);
                else setTimeout(f, 100);
            };
            f();
        })`, true);
        if (seen) result.failures.push('the autoplay hand showed under prefers-reduced-motion');
        else result.checked.push('never on in 11 s under reduced motion');
    });
}

/**
 * Tilt on the phone: with a DeviceOrientation override the "Tilt to pour"
 * toggle turns gravity's direction; turning it off restores the slider.
 */
function tiltCase(cdp, baseUrl) {
    return extraCase('circles tilt', 'phone', async (result, tabs) => {
        const page = await openTab(cdp, VIEWPORTS.phone);
        tabs.push(page);
        /** Set the sensor; Chrome's DeviceOrientation domain, else the generic sensor override. */
        const orient = async (alpha, beta, gamma) => {
            try {
                await page.send('DeviceOrientation.setDeviceOrientationOverride', { alpha, beta, gamma });
                return 'DeviceOrientation';
            } catch {
                const rad = Math.PI / 180;
                // Z-X'-Y'' Euler angles (alpha, beta, gamma) to a quaternion.
                const [cz, sz] = [Math.cos(alpha * rad / 2), Math.sin(alpha * rad / 2)];
                const [cx, sx] = [Math.cos(beta * rad / 2), Math.sin(beta * rad / 2)];
                const [cy, sy] = [Math.cos(gamma * rad / 2), Math.sin(gamma * rad / 2)];
                const q = {
                    w: cz * cx * cy - sz * sx * sy, x: cz * sx * cy - sz * cx * sy,
                    y: cz * cx * sy + sz * sx * cy, z: cz * sx * sy + sz * cx * cy,
                };
                await page.send('Emulation.setSensorOverrideEnabled', { enabled: true, type: 'relative-orientation' }).catch(() => {});
                await page.send('Emulation.setSensorOverrideReadings', { type: 'relative-orientation', reading: { quaternion: q } });
                return 'sensor override';
            }
        };
        // gravityAngle in web/js/tilt.js: beta 60, gamma 30 -> atan2(cos 60 sin 30, sin 60) = 16.1 degrees.
        const expect = (beta, gamma) => Math.atan2(Math.cos(beta * Math.PI / 180) * Math.sin(gamma * Math.PI / 180), Math.sin(beta * Math.PI / 180)) * 180 / Math.PI;
        const how = await orient(0, 60, 30);
        const url = new URL(withMode(baseUrl));
        url.hash = 'circles';
        await navigate(page, url.href);
        if (await page.waitFor(READY, LOAD_TIMEOUT) !== 'ready') throw new Error('circles did not load');
        await openMore(page, true);
        const visible = await page.evaluate(`!document.getElementById('btn-tilt').hidden`);
        if (!visible) throw new Error('no "Tilt" button on the phone');
        // The slider that tilt steers: a range in degrees named for gravity's direction.
        const slider = await page.evaluate(`(() => {
            for (const p of document.querySelectorAll('#ctl-knobs .param--range, #ctl-params .param--range')) {
                const label = p.querySelector('label').textContent;
                if (/tilt|gravity direction/i.test(label)) return p.querySelector('input').id;
            }
            return '';
        })()`);
        if (!slider) throw new Error('no gravity direction slider');
        const value = () => page.evaluate(`Number(document.getElementById(${JSON.stringify(slider)}).value)`);
        const start = await value();
        const at = await centreOf(page, '#btn-tilt');
        await page.touchTap(at.x, at.y);
        const pressed = await page.waitFor(`() => document.getElementById('btn-tilt').getAttribute('aria-pressed') === 'true'`, 10000);
        if (!pressed) {
            const n = await page.evaluate(`document.getElementById('notice').textContent`);
            throw new Error(`tilt did not turn on (notice "${n}")`);
        }
        // The page eases the angle towards each reading over about half a second of real
        // time, and the slider follows within 150 ms; Chrome's override sends one event per
        // change, so the angle must get all the way to the last reading on its own. The
        // slider's step is 1 degree: it shows the angle rounded to a whole degree.
        const near = (want) => page.waitFor(`() => Math.abs(Number(document.getElementById(${JSON.stringify(slider)}).value) - ${want}) <= 0.6`, 10000);
        const a1 = expect(60, 30);
        if (!await near(a1)) result.failures.push(`tilt beta 60, gamma 30: slider at ${await value()}, want ${a1.toFixed(1)}`);
        const v1 = await value();
        // At once: a second reading right after the first must still be followed to the end.
        await orient(0, 70, -40);
        const a2 = expect(70, -40);
        if (!await near(a2)) result.failures.push(`tilt beta 70, gamma -40: slider at ${await value()}, want ${a2.toFixed(1)}`);
        result.checked.push(`${how}: slider ${start} -> ${v1} (want ${a1.toFixed(1)}) -> ${await value()} (want ${a2.toFixed(1)})`);
        await page.touchTap(at.x, at.y);
        const off = await page.waitFor(`() => document.getElementById('btn-tilt').getAttribute('aria-pressed') === 'false'`, 10000);
        if (!off) result.failures.push('tilt did not turn off');
        else if (await value() !== start) result.failures.push(`turning tilt off left the slider at ${await value()}, not ${start}`);
        await page.send('DeviceOrientation.clearDeviceOrientationOverride').catch(() => {});
    });
}

/**
 * The landing page, which a bare URL opens: no console errors, one card for
 * each demo in the manifest with its measured result, the totals line, the
 * theme toggle, no WebAssembly fetched, no sideways scroll. Full-page
 * screenshots in both themes (landing-<viewport>-<theme>.png).
 */
function landingCase(cdp, baseUrl, vp, demos) {
    return extraCase('landing page', vp.name, async (result, tabs) => {
        const page = await openTab(cdp, vp);
        tabs.push(page);
        const fetched = [];
        page.extra.push((method, params) => {
            if (method === 'Network.requestWillBeSent') fetched.push(params.request.url);
        });
        await navigate(page, withMode(baseUrl));
        const ready = await page.waitFor(`() => location.protocol.startsWith('http') &&
            document.querySelectorAll('#cards .card .led-value').length === ${demos} &&
            !document.getElementById('totals').hidden && !!document.querySelector('#feature .led-value') &&
            !document.getElementById('parity').hidden`, LOAD_TIMEOUT);
        if (!ready) result.failures.push('the landing page did not fill with its results');
        const got = await page.evaluate(`({
            view: document.documentElement.dataset.view,
            cards: document.querySelectorAll('#cards .card').length,
            verdicts: document.querySelectorAll('#cards .card .verdict:not(.verdict--fail)').length,
            totals: document.getElementById('totals').textContent,
            toggle: !document.getElementById('theme-toggle').hidden,
            physics: document.documentElement.dataset.physics || '',
            scrollWidth: document.documentElement.scrollWidth,
            innerWidth: innerWidth,
        })`);
        if (got.view !== 'home') result.failures.push(`the bare URL shows "${got.view}", not the landing page`);
        if (got.cards !== demos) result.failures.push(`${got.cards} cards, want ${demos}`);
        if (got.verdicts !== demos) result.failures.push(`${got.verdicts} cards pass, want ${demos}`);
        if (!/\d+\/\d+physics checks pass/.test(got.totals)) result.failures.push(`totals line is "${got.totals}"`);
        if (!got.toggle) result.failures.push('no theme toggle');
        if (got.physics) result.failures.push('a demo is running on the landing page');
        const wasm = fetched.filter((u) => /\.wasm|\/demos\//.test(u));
        if (wasm.length) result.failures.push(`the landing page fetched ${wasm.join(', ')}`);
        if (got.scrollWidth > got.innerWidth + 1) result.failures.push(`page scrolls sideways (${got.scrollWidth} > ${got.innerWidth})`);
        result.checked.push(`${got.cards} cards; ${got.totals}`);
        for (const theme of ['dark', 'light']) {
            await page.send('Emulation.setEmulatedMedia', { features: [{ name: 'prefers-color-scheme', value: theme }] });
            // Lazy posters load once they are scrolled to.
            await page.evaluate(`Promise.all([...document.images].map((i) => { i.loading = 'eager'; return i.decode().catch(() => {}); }))`, true);
            await delay(500);
            const m = await page.send('Page.getLayoutMetrics');
            const size = m.cssContentSize || m.contentSize;
            const r = await page.send('Page.captureScreenshot', {
                format: 'png', captureBeyondViewport: true,
                clip: { x: 0, y: 0, width: vp.width, height: Math.min(size.height, 6000), scale: 1 },
            });
            await writeFile(path.join(OUT, `landing-${vp.name}-${theme}.png`), Buffer.from(r.data, 'base64'));
        }
    });
}

/** Full-page screenshots of the water demo, for the layout below the stage. */
async function fullPage(cdp, baseUrl, vp) {
    const page = await Page.open(cdp);
    try {
        await page.send('Page.enable');
        await page.send('Emulation.setDeviceMetricsOverride', {
            width: vp.width, height: vp.height, deviceScaleFactor: 1, mobile: vp.mobile,
        });
        if (vp.touch) await page.send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
        const url = new URL(baseUrl);
        url.hash = 'water';
        await page.send('Page.navigate', { url: url.href });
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
        await page.close();
    }
}

/* ---- Main ------------------------------------------------------------------------ */

function report(r) {
    const st = r.stats ? `${r.stats.colours} colours, top ${(r.stats.dominant * 100).toFixed(1)}%` : '-';
    const errs = r.problems.filter((p) => p.kind === 'error').length;
    const warns = r.problems.filter((p) => p.kind === 'warning').length;
    const name = `${r.case} ${r.viewport}${r.mode && r.mode !== 'default' ? ` ${r.mode}` : ''}`;
    if (r.snapshot !== undefined) {
        console.log(`${r.ok ? 'ok  ' : 'FAIL'} ${name.padEnd(22)} errors ${errs}, warnings ${warns}, ` +
            `blank ${r.blank}, moving ${r.moving}%, ${r.fps} fps, ${st}` +
            (r.snapshot ? `, readouts [${r.snapshot.readouts.join('; ')}]` : ''));
    } else {
        console.log(`${r.ok ? 'ok  ' : 'FAIL'} ${name.padEnd(22)} errors ${errs}, warnings ${warns}, ${r.seconds} s`);
    }
    for (const c of r.checked || []) console.log(`       + ${c}`);
    for (const f of r.failures) console.log(`       - ${f}`);
    for (const p of r.problems) console.log(`       ${p.kind === 'error' ? '!' : '~'} [${p.step}] ${p.text}`);
}

async function main() {
    const { DEMOS } = await readManifest(path.resolve(repo, opt.manifest));
    /** @type {{name: string, hash: string, quality?: string}[]} */
    let cases = [];
    for (const d of DEMOS) {
        cases.push({ name: d.id, hash: d.id });
        // A level with wasm threads is only offered under cross-origin isolation, and
        // its button shares its label with the single-threaded level.
        for (const v of d.variants || []) if (!v.threads) cases.push({ name: `${d.id}-${v.id}`, hash: d.id, quality: v.label });
    }
    const want = opt.only ? new Set(opt.only.split(',').map((s) => s.trim())) : null;
    if (want) cases = cases.filter((c) => want.has(c.name) || want.has(c.hash));
    // A name from VIEWPORTS, or WxH[@dpr][t] for another size (t: touch).
    const viewports = opt.viewports.split(',').map((v) => {
        v = v.trim();
        if (VIEWPORTS[v]) return VIEWPORTS[v];
        const m = v.match(/^(\d+)x(\d+)(?:@([\d.]+))?(t?)$/);
        if (!m) throw new Error(`unknown viewport "${v}"`);
        const touch = m[4] === 't';
        return { name: v, width: Number(m[1]), height: Number(m[2]), dpr: Number(m[3] || 1), mobile: touch, touch, suffix: `-${v}` };
    });
    const extras = opt.extras === 'none' ? new Set() : new Set(opt.extras.split(',').map((s) => s.trim()));
    const modes = opt.query.split(',').map((s) => modeOf(s.trim()));
    // An extra runs when its demo is among the cases (--only).
    const extraDemo = { bitcheck: 'circles', share: 'circles', ghost: 'water', tilt: 'circles' };
    for (const [k, d] of Object.entries(extraDemo)) if (want && !want.has(d)) extras.delete(k);
    await mkdir(OUT, { recursive: true });

    let server = null;
    let baseUrl = opt.url;
    if (!baseUrl) {
        server = await startServer(DIST);
        baseUrl = server.url;
    }
    const chrome = await startChrome({ chrome: opt.chrome, gpu: opt.gpu, noSandbox: opt['no-sandbox'] });
    const cdp = new Cdp(chrome.ws);
    await cdp.open();

    const results = [];
    let fatal = null;
    try {
        const ver = await cdp.send('Browser.getVersion');
        console.log(`smoke: ${ver.product} at ${baseUrl} (${opt.gpu ? 'GPU' : 'SwiftShader'}); modes: ${modes.map((m) => m.name).join(', ')}`);
        for (const [m, mode] of modes.entries()) {
            MODE = mode;
            if (modes.length > 1) console.log(`smoke: mode ${mode.name}`);
            for (const vp of viewports) {
                for (const tc of cases) {
                    const r = await runCase(cdp, baseUrl, tc, vp);
                    results.push(r);
                    report(r);
                }
                // Neither the landing page nor the layout below the stage depends on the mode.
                if (!opt.only && m === 0) {
                    const landing = await landingCase(cdp, baseUrl, vp, DEMOS.length);
                    results.push(landing);
                    report(landing);
                    try {
                        console.log(`       full page: ${await fullPage(cdp, withMode(baseUrl), vp)}`);
                    } catch (err) {
                        console.log(`       full page (${vp.name}) failed: ${err.message}`);
                    }
                }
            }
            const runs = { bitcheck: bitcheckCase, share: shareCase, ghost: ghostCase, tilt: tiltCase };
            for (const [k, fn] of Object.entries(runs)) {
                if (!extras.has(k)) continue;
                const r = await fn(cdp, baseUrl);
                results.push(r);
                report(r);
            }
        }
    } catch (err) {
        fatal = err;
    } finally {
        cdp.close();
        await stopChrome(chrome);
        if (server) server.child.kill('SIGTERM');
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
