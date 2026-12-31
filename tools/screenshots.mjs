#!/usr/bin/env node
// screenshots.mjs: screenshot tests of the built site in headless Chrome (Node 22 built-ins only).
//
// For every demo in the manifest (each quality level of a demo that has several, and the
// circles' small world), it
// holds the demo at a fixed start and compares one picture of it with a stored reference:
//   - the page opens with a share link (#<demo>?seed=1, plus v=<level>) and with
//     prefers-reduced-motion emulated, so it loads the first scene and holds it at step 0
//     with the Play button showing (WEB-8): nothing runs on the wall clock;
//   - the Step button is clicked FRAMES times; each click is one 1/60 s advance with no
//     wall-time budget (loop.js step(): a step the visitor asked for is never dropped), so
//     the result does not depend on how fast the machine is. The module runs on the page's
//     thread (?worker=0), so each click has advanced the demo before the next one.
//     No DevTools virtual time (this harness used it until 30 December 2026): with Chrome
//     for Testing 161, every tab after the first then ran on fast-forwarded time, so its
//     load timeout ran out in a second or two of real time while module requests the
//     server had answered within 25 ms still showed as "sent" (most cases failed with "not
//     held and ready", the whole run took a third of its timeouts); without it, 14 of 14;
//   - it waits for html[data-physics="page"] (set once the stage has its final shape), and
//     the window is 1440 x 500, so the stage is as tall as its cap for every demo; it also
//     waits until the canvas size has settled before it steps;
//   - the poster, the Play button and the text over the canvas are removed (inline styles set
//     by this harness: the page itself is not changed), and the canvas is captured once two
//     captures in a row are identical;
//   - the capture is halved (2 x 2 box average) and compared with tests/screenshots/<case>.png.
// Rendering uses SwiftShader (software WebGL 2), as in tools/smoke.mjs, so CI and a laptop
// draw the same way. Only the page's UI is used: share link, ?worker=0, Step button.
//
// Tolerance: a pixel differs when any channel differs by more than --pixel (default 24 of
// 255, about 10%: less is hard to see) after halving; a case fails when more than --share
// (default 0.2%, about 200 of 103,000 pixels) of its pixels differ, or when the size
// changed. Physics is deterministic, but a picture need not be: CI's Chrome, ANGLE and
// SwiftShader are not the laptop's, and edges and blending may round differently. Measured
// on 30 December 2026 against the stored images (made with Chrome 159, SwiftShader):
//   - Chrome 159 again, a fresh run (and --repeat 3): identical, 0 pixels;
//   - Chrome for Testing 161: identical in all 14 cases;
//   - Chrome 159 on the GPU (--gpu), a different rasterizer: at most 0.002% (2 pixels,
//     largest 33 levels), mean difference at most 0.18 levels;
//   - one more step (--extra-steps 1): 1.1% to 22% in every case that moves (water 1.1-1.2%,
//     circles 1.7-2.0%, gravity 2.5%, destruction 4.8%, ripple 22%), pendulum 0.39%; the
//     scenes still at one second (optics, boxes' pyramid, the hanging cloth) barely change.
// So 0.2% is 100 times the worst rendering difference seen and below what one 1/60 s step
// of motion changes; a missing layer, a wrong colour or a wrong step count is far above it.
//
// On a failure it writes <case>.actual.png, <case>.expected.png and <case>.diff.png to
// --out (red: differs beyond the threshold, yellow: differs below it, grey: the reference).
// --update writes the captures as the new references instead of comparing.
//
// Usage: node tools/screenshots.mjs [--dist dist] [--url http://127.0.0.1:8090/]
//          [--ref tests/screenshots] [--out build/screenshots] [--update] [--only circles,water]
//          [--frames 60] [--extra-steps 0] [--pixel 24] [--share 0.2] [--repeat 1]
//          [--chrome google-chrome] [--no-sandbox] [--gpu]
// --repeat N captures each case N times and fails if the captures differ at all.
// Exit status: 0 if every case matched (or --update), 1 if any failed, 2 on a setup error.

import { mkdir, readFile, writeFile } from 'node:fs/promises';
import path from 'node:path';
import process from 'node:process';
import { parseArgs } from 'node:util';
import {
    Cdp, Page, decodePng, delay, encodePng, readManifest, repo, startChrome, startServer, stopChrome,
} from './cdp.mjs';

const { values: opt } = parseArgs({
    options: {
        dist: { type: 'string', default: 'dist' },
        url: { type: 'string' },
        ref: { type: 'string', default: 'tests/screenshots' },
        out: { type: 'string', default: 'build/screenshots' },
        manifest: { type: 'string', default: 'web/js/manifest.js' },
        chrome: { type: 'string', default: process.env.CHROME || 'google-chrome' },
        only: { type: 'string' },
        update: { type: 'boolean', default: false },
        frames: { type: 'string' },
        // Steps added to every case: to measure how far one more step moves a picture.
        'extra-steps': { type: 'string', default: '0' },
        pixel: { type: 'string', default: '24' },
        share: { type: 'string', default: '0.2' },
        // Generous: a loaded CI runner (2 to 4 cores, SwiftShader) is slow, and a page that is
        // ready ends the wait at once.
        timeout: { type: 'string', default: '60000' },
        repeat: { type: 'string', default: '1' },
        'no-sandbox': { type: 'boolean', default: !!process.env.CI },
        // The GPU instead of SwiftShader: only to see how far a hardware picture is from the
        // references, which are always SwiftShader's.
        gpu: { type: 'boolean', default: false },
    },
});

const REF = path.resolve(repo, opt.ref);
const OUT = path.resolve(repo, opt.out);
const PIXEL = Number(opt.pixel);
const SHARE = Number(opt.share) / 100;
const LOAD_TIMEOUT = Number(opt.timeout);
/** Steps for every case: one second of simulated time. */
const FRAMES = 60;
/** Other step counts by case name, where one second shows little: the balls still above the
 *  pegs, the wrecking ball not yet at the tower. */
const FRAMES_FOR = { circles: 150, 'circles-small': 150, destruction: 150 };

/**
 * A wide, short laptop window: the stage is then as tall as its cap (80vh) for every world
 * shape up to the widest the page allows (2.4:1), so its size never depends on the demo.
 * (Where it does, the page can keep the previous stage height for a while after a held
 * demo loads, and captures come out drawn for the wrong size.)
 */
const VIEWPORT = { name: 'laptop', width: 1440, height: 500, dpr: 1, mobile: false, touch: false };
/** More cases: extra share-link settings. The circles' small world (World = 1) is the phones' scene. */
const EXTRA_CASES = [{ name: 'circles-small', demo: 'circles', query: '&p1=1' }];

/* ---- Images ------------------------------------------------------------------ */

/** Halve an RGBA image with a 2 x 2 box average (odd last rows and columns dropped). */
function halve(img) {
    const w = img.width >> 1, h = img.height >> 1;
    const out = Buffer.alloc(w * h * 4);
    for (let y = 0; y < h; y++) {
        for (let x = 0; x < w; x++) {
            const o = (y * w + x) * 4;
            const a = ((2 * y) * img.width + 2 * x) * 4, b = a + img.width * 4;
            for (let c = 0; c < 3; c++) {
                out[o + c] = (img.data[a + c] + img.data[a + 4 + c] + img.data[b + c] + img.data[b + 4 + c] + 2) >> 2;
            }
            out[o + 3] = 255;
        }
    }
    return { width: w, height: h, data: out };
}

/**
 * Compare two images of the same size.
 * @returns {{differ: number, share: number, maxDiff: number, meanDiff: number, diff: object}}
 */
function compare(actual, expected) {
    const n = actual.width * actual.height;
    const diff = Buffer.alloc(n * 4);
    let differ = 0, maxDiff = 0, sum = 0;
    for (let i = 0; i < n; i++) {
        const o = i * 4;
        const d = Math.max(Math.abs(actual.data[o] - expected.data[o]), Math.abs(actual.data[o + 1] - expected.data[o + 1]),
            Math.abs(actual.data[o + 2] - expected.data[o + 2]));
        sum += d;
        if (d > maxDiff) maxDiff = d;
        const grey = Math.round((0.2126 * expected.data[o] + 0.7152 * expected.data[o + 1] + 0.0722 * expected.data[o + 2]) * 0.35);
        if (d > PIXEL) {
            differ++;
            diff[o] = 255; diff[o + 1] = 0; diff[o + 2] = 0;
        } else if (d > 0) {
            diff[o] = 160; diff[o + 1] = 140; diff[o + 2] = 0;
        } else {
            diff[o] = diff[o + 1] = diff[o + 2] = grey;
        }
        diff[o + 3] = 255;
    }
    return {
        differ, share: differ / n, maxDiff, meanDiff: Math.round((sum / n) * 1000) / 1000,
        diff: { width: actual.width, height: actual.height, data: diff },
    };
}

function same(a, b) {
    return a.width === b.width && a.height === b.height && a.data.equals(b.data);
}

/* ---- One case ------------------------------------------------------------------- */

// Held under reduced motion: loaded, first frame drawn, Step usable, Play showing.
const HELD = `() => {
    const $ = (id) => document.getElementById(id);
    if (!location.protocol.startsWith('http') || !$('fallback')) return '';
    if (!$('fallback').hidden) return 'fallback';
    // html[data-physics] is set once the demo runs and the stage has its final shape.
    if (document.documentElement.dataset.physics !== 'page') return '';
    return $('status').hidden && !$('btn-step').disabled && !$('play').hidden ? 'held' : '';
}`;

// What covers the canvas; removed by inline styles, which the page's CSP allows (CSSOM).
// display, not visibility: the page fades visibility with a transition (0.01 ms under
// reduced motion), which would leave it half done in whatever frame comes next.
const HIDE = `(() => {
    const els = ['poster', 'play', 'ghost', 'notice', 'status', 'fallback'].map((id) => document.getElementById(id))
        .concat([...document.querySelectorAll('.stage-overlay')]);
    for (const el of els) {
        if (!el) continue;
        el.style.setProperty('transition', 'none', 'important');
        el.style.setProperty('display', 'none', 'important');
    }
    // The header and the tabs stand above the stage: the whole canvas must be on screen.
    document.getElementById('view').scrollIntoView({ block: 'center', behavior: 'instant' });
    const c = document.getElementById('view').getBoundingClientRect();
    // Screenshot clips are in page coordinates, not the viewport's.
    return { x: c.left + scrollX, y: c.top + scrollY, w: c.width, h: c.height };
})()`;

/**
 * @param {Cdp} cdp
 * @param {string} baseUrl
 * @param {{name: string, demo: string, variant?: string, label?: string, query?: string, frames: number}} tc
 */
async function capture(cdp, baseUrl, tc) {
    const page = await Page.open(cdp);
    const info = { problems: page.problems, clickMs: 0 };
    try {
        await page.send('Runtime.enable');
        await page.send('Log.enable');
        await page.send('Network.enable');
        await page.send('Page.enable');
        const vp = VIEWPORT;
        await page.send('Emulation.setDeviceMetricsOverride', {
            width: vp.width, height: vp.height, deviceScaleFactor: vp.dpr, mobile: vp.mobile,
        });
        if (vp.touch) await page.send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
        await page.send('Emulation.setFocusEmulationEnabled', { enabled: true });
        await page.send('Emulation.setEmulatedMedia', { features: [{ name: 'prefers-reduced-motion', value: 'reduce' }] });
        await page.send('Page.bringToFront');
        const url = new URL(baseUrl);
        url.search = '?worker=0';
        url.hash = `${tc.demo}?seed=1${tc.variant ? `&v=${tc.variant}` : ''}${tc.query || ''}`;
        const nav = await page.send('Page.navigate', { url: url.href });
        if (nav.errorText) throw new Error(`navigation failed: ${nav.errorText}`);
        const state = await page.waitFor(tc.label ? `() => {
            const on = [...document.querySelectorAll('#ctl-quality button')].find((x) => x.getAttribute('aria-pressed') === 'true');
            if (!on || on.textContent.trim() !== ${JSON.stringify(tc.label)}) return '';
            return (${HELD})();
        }` : HELD, LOAD_TIMEOUT);
        if (state !== 'held') {
            const why = await page.evaluate(`(() => {
                const $ = (id) => document.getElementById(id);
                return 'status "' + ($('status').hidden ? '' : $('status').textContent.trim()) + '", data-physics "' +
                    (document.documentElement.dataset.physics || '') + '", Step ' + ($('btn-step').disabled ? 'disabled' : 'enabled') +
                    ', Play ' + ($('play').hidden ? 'hidden' : 'shown') + ', fallback: ' + ($('fallback').hidden ? 'hidden' : $('fallback').textContent.trim());
            })()`).catch((err) => err.message);
            const errors = page.problems.filter((p) => p.kind === 'error').map((p) => p.text);
            const unfinished = [...page.inflight.values()].map((r) => `${r.url.replace(/^.*\//, '')} ${r.status}`);
            const err = new Error(`not held and ready after ${LOAD_TIMEOUT} ms (${why}; unfinished requests: ${unfinished.join(', ') || 'none'})` +
                `${errors.length ? `; ${errors.join('; ')}` : ''}`);
            err.load = true;
            throw err;
        }
        // The canvas at its final size: CSS size and drawing buffer agree, three times in a row.
        const settled = await page.waitFor(`(() => {
            let same = 0, last = '';
            return () => {
                const c = document.getElementById('view');
                const now = c.clientWidth + 'x' + c.clientHeight;
                if (now === c.width + 'x' + c.height && now === last) same++;
                else same = 0;
                last = now;
                return same >= 3 ? now : '';
            };
        })()`, 15000);
        if (!settled) throw new Error('the canvas size did not settle');

        page.step = 'step';
        // Each click advances one fixed step with no time budget (loop.js step()), so a
        // slow machine takes longer but never loses a step.
        const t0 = Date.now();
        await page.evaluate(`(() => {
            const b = document.getElementById('btn-step');
            for (let i = 0; i < ${tc.frames}; i++) b.click();
        })()`);
        info.clickMs = Date.now() - t0;

        page.step = 'capture';
        const c = await page.evaluate(HIDE);
        const clip = { x: Math.round(c.x), y: Math.round(c.y), width: Math.round(c.w), height: Math.floor(c.h) };
        // Wait until the picture holds still: two identical captures 200 ms apart.
        let last = null, img = null;
        for (let k = 0; k < 25; k++) {
            await page.evaluate('new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r)))', true);
            await delay(200);
            const now = decodePng(await page.screenshot(clip));
            if (last && same(now, last)) { img = now; break; }
            last = now;
        }
        if (!img) throw new Error('the picture did not hold still within 5 s');
        return { img: halve(img), info };
    } finally {
        await page.close();
    }
}

async function runCase(cdp, baseUrl, tc) {
    const result = { case: tc.name, frames: tc.frames, ok: false, failures: [], size: null };
    try {
        const shots = [];
        for (let r = 0; r < Math.max(1, Number(opt.repeat)); r++) {
            // Loading is the smoke test's business: a page that did not load gets one more try.
            let shot;
            try {
                shot = await capture(cdp, baseUrl, tc);
            } catch (err) {
                if (!err.load) throw err;
                result.retried = err.message;
                shot = await capture(cdp, baseUrl, tc);
            }
            shots.push(shot);
        }
        const { img, info } = shots[0];
        result.size = `${img.width} x ${img.height}`;
        result.clickMs = info.clickMs;
        result.problems = info.problems;
        const errors = info.problems.filter((p) => p.kind === 'error');
        if (errors.length) result.failures.push(`${errors.length} console error(s): ${errors[0].text}`);
        for (let r = 1; r < shots.length; r++) {
            const c = compare(shots[r].img, img);
            if (c.maxDiff) {
                result.failures.push(`capture ${r + 1} differs from capture 1 (max ${c.maxDiff}, ${c.differ} pixels over ${PIXEL})`);
                await writeFile(path.join(OUT, `${tc.name}.capture${r + 1}.png`), encodePng(shots[r].img));
                await writeFile(path.join(OUT, `${tc.name}.capture1.png`), encodePng(img));
                await writeFile(path.join(OUT, `${tc.name}.capture${r + 1}-diff.png`), encodePng(c.diff));
            }
        }
        const refFile = path.join(REF, `${tc.name}.png`);
        const png = encodePng(img);
        if (opt.update) {
            await writeFile(refFile, png);
            result.updated = path.relative(repo, refFile);
            result.bytes = png.length;
        } else {
            let expected = null;
            try {
                expected = decodePng(await readFile(refFile));
            } catch (err) {
                result.failures.push(`no reference ${path.relative(repo, refFile)} (${err.code || err.message}); make screenshots-update writes it`);
            }
            if (expected && (expected.width !== img.width || expected.height !== img.height)) {
                result.failures.push(`size ${img.width} x ${img.height}, reference ${expected.width} x ${expected.height}`);
            } else if (expected) {
                const c = compare(img, expected);
                result.differ = c.differ;
                result.share = Math.round(c.share * 1e5) / 1e3;
                result.maxDiff = c.maxDiff;
                result.meanDiff = c.meanDiff;
                if (c.share > SHARE) {
                    result.failures.push(`${result.share}% of pixels differ by more than ${PIXEL} (limit ${SHARE * 100}%), largest ${c.maxDiff}`);
                }
                if (c.share > SHARE || result.failures.length) {
                    await writeFile(path.join(OUT, `${tc.name}.actual.png`), png);
                    await writeFile(path.join(OUT, `${tc.name}.expected.png`), encodePng(expected));
                    await writeFile(path.join(OUT, `${tc.name}.diff.png`), encodePng(c.diff));
                }
            }
            if (!expected) await writeFile(path.join(OUT, `${tc.name}.actual.png`), png);
        }
    } catch (err) {
        result.failures.push(`harness: ${err.message}`);
    }
    result.ok = result.failures.length === 0;
    return result;
}

/* ---- Main ------------------------------------------------------------------------ */

async function main() {
    const { DEMOS } = await readManifest(path.resolve(repo, opt.manifest));
    /** @type {{name: string, demo: string, variant?: string, label?: string, query?: string, frames: number}[]} */
    let cases = [];
    const frames = (name) => (opt.frames !== undefined ? Number(opt.frames) : FRAMES_FOR[name] ?? FRAMES) + Number(opt['extra-steps']);
    for (const d of DEMOS) {
        // Threaded levels need cross-origin isolation, and give the same physics as their
        // single-threaded twin.
        const levels = (d.variants || []).filter((v) => !v.threads);
        if (levels.length) {
            for (const v of levels) {
                const name = `${d.id}-${v.id}`;
                cases.push({ name, demo: d.id, variant: v.id, label: v.label, frames: frames(name) });
            }
        } else {
            cases.push({ name: d.id, demo: d.id, frames: frames(d.id) });
        }
        for (const x of EXTRA_CASES) if (x.demo === d.id) cases.push({ ...x, frames: frames(x.name) });
    }
    if (opt.only) {
        const want = new Set(opt.only.split(',').map((s) => s.trim()));
        cases = cases.filter((c) => want.has(c.name) || want.has(c.demo));
    }
    await mkdir(OUT, { recursive: true });
    await mkdir(REF, { recursive: true });

    let server = null;
    let baseUrl = opt.url;
    if (!baseUrl) {
        server = await startServer(path.resolve(repo, opt.dist));
        baseUrl = server.url;
    }
    const chrome = await startChrome({ chrome: opt.chrome, gpu: opt.gpu, noSandbox: opt['no-sandbox'], width: VIEWPORT.width, height: VIEWPORT.height });
    const cdp = new Cdp(chrome.ws);
    await cdp.open();
    const results = [];
    let fatal = null;
    try {
        const ver = await cdp.send('Browser.getVersion');
        console.log(`screenshots: ${ver.product} at ${baseUrl} (${opt.gpu ? 'GPU' : 'SwiftShader'}); a pixel differs above ${PIXEL}, ` +
            `a case fails above ${SHARE * 100}%${opt.update ? '; updating the references' : ''}`);
        for (const tc of cases) {
            const r = await runCase(cdp, baseUrl, tc);
            results.push(r);
            const detail = opt.update ? `wrote ${r.updated || '-'} (${r.bytes ? Math.round(r.bytes / 1024) : '-'} KB)`
                : r.share !== undefined ? `${r.share}% differ, largest ${r.maxDiff}, mean ${r.meanDiff}` : '';
            console.log(`${r.ok ? 'ok  ' : 'FAIL'} ${r.case.padEnd(16)} ${String(r.frames).padStart(3)} steps, ${r.size || '-'}, ` +
                `stepping took ${r.clickMs ?? '-'} ms; ${detail}`);
            if (r.retried) console.log(`       ~ loaded on the second try; the first: ${r.retried}`);
            for (const f of r.failures) console.log(`       - ${f}`);
        }
    } catch (err) {
        fatal = err;
    } finally {
        cdp.close();
        await stopChrome(chrome);
        if (server) server.child.kill('SIGTERM');
    }
    await writeFile(path.join(OUT, 'screenshots.json'), JSON.stringify({ pixel: PIXEL, share: SHARE, results }, null, 2) + '\n');
    if (fatal) throw fatal;
    const failed = results.filter((r) => !r.ok);
    console.log(`screenshots: ${results.length - failed.length} of ${results.length} ${opt.update ? 'written' : 'matched'}` +
        (failed.length && !opt.update ? `; actual, expected and diff images in ${path.relative(repo, OUT)}/` : ''));
    return failed.length ? 1 : 0;
}

main().then((code) => process.exit(code), (err) => {
    console.error(`screenshots: ${err.stack || err.message}`);
    process.exit(2);
});
