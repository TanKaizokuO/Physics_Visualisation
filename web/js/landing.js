/**
 * @file The landing page: the card grid, the featured Water result and the
 * totals. Every number comes from a results file or from results/summary.json,
 * which tools/build_site.mjs counts from those files. Nothing here loads
 * WebAssembly.
 */
import { loadHeadline, headlineText } from './results.js';
import { h, gauge, verdict } from './ui.js';

/** The level whose result a card shows: the one that runs with a mouse. */
const cardVariant = (d) => (d.defaultVariant ? d.defaultVariant.mouse : undefined);

/**
 * A poster in its dark bezel.
 * @param {import('./manifest.js').DemoEntry} d
 * @param {boolean} lazy
 */
function screen(d, lazy) {
    return h('span', { class: 'screen' },
        d.poster
            ? h('img', { src: d.poster, alt: '', width: 800, height: 450, loading: lazy ? 'lazy' : null, decoding: 'async' })
            : null);
}

/** A card's result block: value, verdict, bar, what was measured, check count. */
function cardResult(headline) {
    if (!headline) return [h('span', { class: 'led-what' }, 'Not measured yet.')];
    const { check, checks } = headline;
    const { value, limit } = headlineText(check);
    return [
        h('span', { class: 'led-value' }, value),
        verdict(check.pass),
        gauge(check),
        h('span', { class: 'led-what' }, `${check.name}. Limit ${limit}.`),
        h('span', { class: checks.passed === checks.total ? 'led-count' : 'led-count led-count--fail' },
            `${checks.passed}/${checks.total} checks`),
    ];
}

/** The featured result, under the hero's poster. */
function featureResult(headline) {
    if (!headline) return [h('span', { class: 'led-what' }, 'Not measured yet.')];
    const { check } = headline;
    const { value, limit } = headlineText(check);
    return [
        h('span', { class: 'led-what' }, check.name),
        h('span', { class: 'led-value' }, value),
        verdict(check.pass),
        gauge(check),
        h('span', { class: 'led-limit' }, `limit ${limit}`),
        h('span', { class: 'led-open' }, 'Open the demo ▸'),
    ];
}

/** @param {HTMLElement} el @param {[string|number, string, boolean?][]} chips */
function totals(el, chips) {
    el.replaceChildren(...chips.map(([n, label, pass]) =>
        h('li', { class: pass === undefined ? null : pass ? 'is-pass' : 'is-fail' }, h('b', {}, n), label)));
    el.hidden = false;
}

/** A results file, or null. */
async function fetchJson(file) {
    try {
        const res = await fetch(new URL(file, document.baseURI), { cache: 'no-cache' });
        return res.ok ? await res.json() : null;
    } catch {
        return null;
    }
}

/**
 * Build the landing page. The cards are in place at once; their numbers follow.
 * @param {readonly import('./manifest.js').DemoEntry[]} demos
 */
export function buildLanding(demos) {
    const results = new Map();
    const cards = demos.map((d) => {
        const res = h('span', { class: 'led card-result' }, h('span', { class: 'led-what' }, 'Loading the measured result…'));
        results.set(d.id, res);
        return h('li', {},
            h('a', { class: 'card', href: `#${d.id}`, 'data-demo': d.id },
                screen(d, true),
                h('span', { class: 'card-title' }, d.title),
                h('span', { class: 'card-blurb' }, d.blurb),
                res));
    });
    document.getElementById('cards').replaceChildren(...cards);

    const water = demos.find((d) => d.id === 'water');
    const feature = document.getElementById('feature');
    const featureLed = h('span', { class: 'led feature-result' });
    if (water) feature.replaceChildren(screen(water, false), featureLed);

    for (const d of demos) {
        loadHeadline(d.id, cardVariant(d)).then((headline) => {
            results.get(d.id).replaceChildren(...cardResult(headline));
            if (d === water) featureLed.replaceChildren(...featureResult(headline));
        });
    }

    fetchJson('results/summary.json').then((s) => {
        if (!s) return;
        totals(document.getElementById('totals'), [
            [`${s.passed}/${s.checks}`, 'physics checks pass', s.passed === s.checks],
            [s.demos, 'demos'],
            [s.engines, 'engines'],
            [s.builds, 'builds, native and WebAssembly'],
        ]);
    });

    fetchJson('results/circles-parity.json').then((data) => {
        const c = data?.checks?.find((x) => x.headline === true);
        if (!c || !c.pass) return;
        const el = document.getElementById('parity');
        el.querySelector('span').textContent =
            `The circles demo repeats bit for bit: ${c.measured} of ${c.reference} state hashes are equal ` +
            'between the native and WebAssembly builds.';
        el.hidden = false;
    });
}
