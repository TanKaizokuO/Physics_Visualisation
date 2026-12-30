/**
 * @file Everything the visitor clicks, built from the demo's own description
 * (WEB-3): tools, scenes, parameters, actions and live readouts; plus the
 * demo picker, the "About this demo" panel and hash routing (WEB-2).
 *
 * Nothing here knows a particular demo. A new demo needs no new page code.
 */
import { loadHeadline, formatMeasured } from './results.js';
import { hashGroups, joinHash, hashHex } from './bitcheck.js';

/** Where each demo's source lives; the demo id is appended. */
export const SOURCE_BASE = 'https://github.com/TanKaizokuO/Physics_Visualisation/tree/main/demos/';
const COMMIT_BASE = 'https://github.com/TanKaizokuO/Physics_Visualisation/commit/';

/** Speeds below this are shown in the warning colour (and trigger WAT-3). */
export const SLOW_SPEED = 0.95;

/**
 * Tiny element builder. Props: class, text, on<event>, anything else becomes
 * an attribute. Never sets inline styles (the CSP forbids them).
 * @param {string} tag
 * @param {Record<string, any>} [props]
 * @param {...(Node|string|number|null|undefined|false|Array<any>)} children
 * @returns {HTMLElement}
 */
export function h(tag, props = {}, ...children) {
    const el = document.createElement(tag);
    for (const [k, v] of Object.entries(props)) {
        if (v === undefined || v === null || v === false) continue;
        if (k === 'class') el.className = v;
        else if (k === 'text') el.textContent = v;
        else if (k.startsWith('on') && typeof v === 'function') el.addEventListener(k.slice(2), v);
        else el.setAttribute(k, v === true ? '' : String(v));
    }
    for (const c of children.flat(Infinity)) {
        if (c === null || c === undefined || c === false) continue;
        el.append(c instanceof Node ? c : String(c));
    }
    return el;
}

/**
 * The demo a location hash names, or null for in-page anchors (#about ...).
 * @param {string} hash   location.hash
 * @param {readonly {id: string}[]} demos
 * @returns {string|null}
 */
export function demoIdFromHash(hash, demos) {
    // A share link adds settings after "?", as in #water?scene=1&p2=10 (see share.js)
    let id = hash.replace(/^#/, '').split('?')[0];
    try { id = decodeURIComponent(id); } catch { /* keep it as typed */ }
    id = id.toLowerCase();
    return demos.some((d) => d.id === id) ? id : null;
}

/**
 * A number for a live readout: whole numbers stay whole, others get about
 * three significant figures.
 * @param {number} v
 * @returns {string}
 */
export function formatNumber(v) {
    if (!Number.isFinite(v)) return '—';
    const a = Math.abs(v);
    if (Number.isInteger(v)) return a >= 10000 ? v.toLocaleString('en-US') : String(v);
    if (a >= 1000) return Math.round(v).toLocaleString('en-US');
    if (a >= 100) return v.toFixed(0);
    if (a >= 10) return v.toFixed(1);
    if (a >= 1) return v.toFixed(2);
    if (a >= 0.001) return v.toFixed(3);
    return v.toExponential(1);
}

/** Decimal places a slider step implies: 0.25 -> 2, 1 -> 0, 1e-3 -> 3. */
function decimalsOf(step) {
    if (!(step > 0)) return 2;
    const s = String(step);
    const e = s.match(/e-(\d+)$/);
    if (e) return Math.min(6, Number(e[1]));
    const dot = s.indexOf('.');
    return dot < 0 ? 0 : Math.min(6, s.length - dot - 1);
}

/**
 * @typedef {object} ControlsElements
 * @property {HTMLElement} tools
 * @property {HTMLElement} scene
 * @property {HTMLElement} quality
 * @property {HTMLElement} actions
 * @property {HTMLElement} params
 * @property {HTMLElement} inside    "Inside view" toggles (overlay parameters)
 * @property {HTMLButtonElement} more
 * @property {HTMLElement} readouts
 */

/**
 * @typedef {object} ControlsHooks
 * @property {(sceneId: number) => void} scene      load another scene
 * @property {(variantId: string) => void} variant  load another quality level
 * @property {(param: import('./runtime.js').ParamInfo, value: number, committed: boolean) => void} param
 *   a parameter changed; committed is true once the visitor lets go
 * @property {(tool: {id: number, name: string, hint?: string}) => void} tool
 * @property {(actionId: number) => void} action    an action ran
 */

/**
 * The control panel for one demo. build() replaces everything; clear()
 * removes it all, with its listeners, so no reference to an old demo stays.
 */
export class Controls {
    /**
     * @param {ControlsElements} els
     * @param {ControlsHooks} hooks
     */
    constructor(els, hooks) {
        this.els = els;
        this.hooks = hooks;
        /** @type {import('./runtime.js').Demo | null} */
        this.demo = null;
        /** @type {Map<number, (v: number) => void>} param id -> show a value */
        this.updaters = new Map();
        /** @type {HTMLButtonElement[]} */
        this.toolButtons = [];
        /** @type {HTMLSelectElement | null} */
        this.sceneSelect = null;
        this.speedEl = null;
        /** @type {{el: HTMLElement, text: string, index: number, hash: number}[]}
         *  hash: pieces joined into one hexadecimal readout, or 0 for a number */
        this.metricEls = [];
        this.speedText = '';

        els.more.addEventListener('click', () => {
            const open = els.more.getAttribute('aria-expanded') !== 'true';
            els.more.setAttribute('aria-expanded', String(open));
            els.params.classList.toggle('is-open', open);
            els.more.textContent = open ? 'Fewer settings' : 'More settings';
        });
    }

    /**
     * Build every control for a demo, then show its current values.
     * @param {import('./runtime.js').Demo} demo
     * @param {{variants?: {id: string, label: string}[], variant?: string, auto?: boolean,
     *          touch?: boolean}} [opts]  touch: touch-primary device
     */
    build(demo, opts = {}) {
        this.clear();
        this.demo = demo;
        const info = demo.info;
        this.buildTools(info);
        this.buildScene(info, opts.touch === true);
        this.buildQuality(opts);
        this.buildActions(info);
        this.buildInside(info);
        this.buildParams(info);
        this.buildReadouts(info);
        this.sync();
    }

    /** Remove every control. */
    clear() {
        const e = this.els;
        for (const el of [e.tools, e.scene, e.quality, e.actions, e.inside, e.params, e.readouts]) {
            el.replaceChildren();
            el.hidden = true;
        }
        e.more.hidden = true;
        this.demo = null;
        this.updaters.clear();
        this.toolButtons = [];
        this.sceneSelect = null;
        this.speedEl = null;
        this.metricEls = [];
        this.speedText = '';
    }

    /** Show the demo's current parameter, tool and scene values. */
    sync() {
        const demo = this.demo;
        if (!demo) return;
        for (const [id, show] of this.updaters) {
            const v = demo.getParam(id);
            if (Number.isFinite(v)) show(v);
        }
        if (demo.info.tool_param >= 0) {
            const v = demo.getParam(demo.info.tool_param);
            if (Number.isFinite(v)) this.showTool(Math.round(v));
        }
        if (this.sceneSelect) this.sceneSelect.value = String(demo.scene);
    }

    /**
     * Refresh the live readouts. Writes the DOM only when a text changes.
     * @param {import('./abi.js').FrameView} frame
     * @param {number} speed  simulated / real time over the last second
     */
    stats(frame, speed) {
        if (this.speedEl) {
            const text = Number.isFinite(speed) ? `${speed.toFixed(2)}×` : '—';
            if (text !== this.speedText) {
                this.speedText = text;
                this.speedEl.textContent = text;
                this.speedEl.classList.toggle('is-slow', Number.isFinite(speed) && speed < SLOW_SPEED);
            }
        }
        for (let i = 0; i < this.metricEls.length; i++) {
            const m = this.metricEls[i];
            let text = '—';
            if (m.hash > 0) {
                if (m.index + m.hash <= frame.metricCount) {
                    text = hashHex(joinHash(frame.metrics, m.index, m.hash), m.hash);
                }
            } else if (m.index < frame.metricCount) {
                text = formatNumber(frame.metrics[m.index]);
            }
            if (text !== m.text) {
                m.text = text;
                m.el.textContent = text;
            }
        }
    }

    /** @private */
    buildTools(info) {
        if (info.tool_param < 0 || info.tools.length === 0) return;
        const labelId = 'ctl-tools-label';
        const group = h('div', { class: 'seg seg--tools', role: 'group', 'aria-labelledby': labelId });
        for (const t of info.tools) {
            const b = /** @type {HTMLButtonElement} */ (h('button', {
                type: 'button', class: 'seg-btn', 'aria-pressed': 'false', 'data-id': t.id,
                title: t.hint || null,
                onclick: () => {
                    if (!this.demo) return;
                    this.demo.setParam(info.tool_param, t.id);
                    this.showTool(t.id);
                    this.hooks.tool(t);
                },
            }, t.name));
            this.toolButtons.push(b);
            group.append(b);
        }
        this.els.tools.append(h('span', { class: 'ctl-label', id: labelId }, 'Tool'), group);
        this.els.tools.hidden = false;
    }

    /** @private */
    showTool(id) {
        for (const b of this.toolButtons) b.setAttribute('aria-pressed', String(Number(b.dataset.id) === id));
    }

    /**
     * @private
     * @param {boolean} touch  touch-primary device: leave out "laptop_only" scenes
     */
    buildScene(info, touch) {
        const scenes = touch ? info.scenes.filter((s) => !s.laptop_only) : info.scenes;
        if (scenes.length < 2) return;
        // Not "ctl-scene": that is the id of the container in index.html.
        const id = 'ctl-scene-select';
        const select = /** @type {HTMLSelectElement} */ (h('select', { id, class: 'select' },
            scenes.map((s) => h('option', { value: s.id }, s.name))));
        select.addEventListener('change', () => this.hooks.scene(Number(select.value)));
        this.sceneSelect = select;
        this.els.scene.append(h('label', { class: 'ctl-label', for: id }, 'Scene'), select);
        this.els.scene.hidden = false;
    }

    /** @private A quality picker for demos built at several levels (WAT-3). */
    buildQuality({ variants, variant, auto }) {
        if (!variants || variants.length < 2) return;
        const labelId = 'ctl-quality-label';
        const group = h('div', { class: 'seg', role: 'group', 'aria-labelledby': labelId });
        for (const v of variants) {
            group.append(h('button', {
                type: 'button', class: 'seg-btn', 'aria-pressed': String(v.id === variant),
                onclick: () => { if (v.id !== variant || auto) this.hooks.variant(v.id); },
            }, v.label));
        }
        this.els.quality.append(
            h('span', { class: 'ctl-label', id: labelId }, 'Quality',
                auto ? h('span', { class: 'tag', title: 'Chosen for this device' }, 'auto') : null),
            group);
        this.els.quality.hidden = false;
    }

    /** @private */
    buildActions(info) {
        if (info.actions.length === 0) return;
        const group = h('div', { class: 'btn-row', role: 'group', 'aria-label': 'Actions' });
        for (const a of info.actions) {
            group.append(h('button', {
                type: 'button', class: 'btn',
                onclick: () => {
                    if (!this.demo) return;
                    this.demo.action(a.id);
                    this.hooks.action(a.id);
                },
            }, a.name));
        }
        this.els.actions.append(group);
        this.els.actions.hidden = false;
    }

    /**
     * @private "Inside view": overlay toggles as a row of chips that show what
     * the solver sees (kernels, contacts, forces ...). Always in view, not
     * behind "More settings": they are part of what the demo is for.
     */
    buildInside(info) {
        const overlays = info.params.filter((p) => p.overlay && p.id !== info.tool_param);
        if (overlays.length === 0) return;
        const labelId = 'ctl-inside-label';
        const group = h('div', { class: 'chips', role: 'group', 'aria-labelledby': labelId });
        for (const p of overlays) {
            const b = /** @type {HTMLButtonElement} */ (h('button', {
                type: 'button', class: 'chip', 'aria-pressed': 'false',
                onclick: () => {
                    if (!this.demo) return;
                    const v = b.getAttribute('aria-pressed') === 'true' ? 0 : 1;
                    this.demo.setParam(p.id, v);
                    const kept = this.demo.getParam(p.id);
                    show(Number.isFinite(kept) ? kept : v);
                    this.hooks.param(p, v, true);
                },
            }, p.name));
            const show = (v) => b.setAttribute('aria-pressed', String(v >= 0.5));
            this.updaters.set(p.id, show);
            group.append(b);
        }
        this.els.inside.append(h('span', { class: 'ctl-label', id: labelId }, 'Inside view'), group);
        this.els.inside.hidden = false;
    }

    /** @private Sliders, choices and switches, by kind. */
    buildParams(info) {
        let count = 0;
        for (const p of info.params) {
            if (p.id === info.tool_param) continue; // shown as the tool buttons
            if (p.overlay) continue; // shown under "Inside view"
            const el = p.kind === 'range' ? this.rangeParam(p)
                : p.kind === 'choice' ? this.choiceParam(p)
                    : this.toggleParam(p);
            this.els.params.append(el);
            count++;
        }
        if (count === 0) return;
        this.els.params.hidden = false;
        this.els.more.hidden = false;
    }

    /** @private */
    paramLabel(p, forId, id) {
        return h('label', { for: forId, id }, p.name,
            p.restart ? h('span', { class: 'tag', title: 'Changing this restarts the scene' }, 'restarts') : null);
    }

    /** @private */
    rangeParam(p) {
        const id = `param-${p.id}`;
        const dec = decimalsOf(p.step);
        const unit = p.unit ? ` ${p.unit}` : '';
        const input = /** @type {HTMLInputElement} */ (h('input', {
            type: 'range', id, class: 'range', min: p.min, max: p.max, step: p.step,
        }));
        const out = h('output', { for: id, class: 'ctl-value' });
        const show = (v) => {
            input.value = String(v);
            out.textContent = v.toFixed(dec) + unit;
            // The filled part of the track; CSSOM writes are allowed by the CSP.
            const span = p.max - p.min;
            input.style.setProperty('--fill', `${span > 0 ? ((v - p.min) / span) * 100 : 0}%`);
        };
        input.addEventListener('input', () => {
            if (!this.demo) return;
            this.demo.setParam(p.id, Number(input.value));
            // Show what the demo kept: it clamps.
            const kept = this.demo.getParam(p.id);
            show(Number.isFinite(kept) ? kept : Number(input.value));
            this.hooks.param(p, Number(input.value), false);
        });
        input.addEventListener('change', () => this.hooks.param(p, Number(input.value), true));
        this.updaters.set(p.id, show);
        return h('div', { class: 'param param--range' },
            h('div', { class: 'param-head' }, this.paramLabel(p, id), out),
            input);
    }

    /** @private Short option lists become segmented buttons, long ones a select. */
    choiceParam(p) {
        const options = p.options || [];
        const id = `param-${p.id}`;
        const set = (i) => {
            if (!this.demo) return;
            this.demo.setParam(p.id, i);
            this.hooks.param(p, i, true);
        };
        if (options.length <= 4 && options.join('').length <= 28) {
            const labelId = `${id}-label`;
            const buttons = options.map((name, i) => h('button', {
                type: 'button', class: 'seg-btn', 'aria-pressed': 'false',
                onclick: () => { set(i); show(i); },
            }, name));
            const show = (v) => {
                const k = Math.round(v);
                buttons.forEach((b, i) => b.setAttribute('aria-pressed', String(i === k)));
            };
            this.updaters.set(p.id, show);
            return h('div', { class: 'param param--choice' },
                h('span', { class: 'ctl-label', id: labelId }, p.name,
                    p.restart ? h('span', { class: 'tag', title: 'Changing this restarts the scene' }, 'restarts') : null),
                h('div', { class: 'seg', role: 'group', 'aria-labelledby': labelId }, buttons));
        }
        const select = /** @type {HTMLSelectElement} */ (h('select', { id, class: 'select' },
            options.map((name, i) => h('option', { value: i }, name))));
        select.addEventListener('change', () => set(Number(select.value)));
        this.updaters.set(p.id, (v) => { select.value = String(Math.round(v)); });
        return h('div', { class: 'param param--select' }, this.paramLabel(p, id), select);
    }

    /** @private */
    toggleParam(p) {
        const id = `param-${p.id}`;
        const input = /** @type {HTMLInputElement} */ (h('input', {
            type: 'checkbox', id, role: 'switch', class: 'switch-input',
        }));
        input.addEventListener('change', () => {
            if (!this.demo) return;
            const v = input.checked ? 1 : 0;
            this.demo.setParam(p.id, v);
            this.hooks.param(p, v, true);
        });
        this.updaters.set(p.id, (v) => { input.checked = v >= 0.5; });
        return h('div', { class: 'param param--toggle' },
            h('label', { class: 'switch', for: id },
                input,
                h('span', { class: 'switch-track', 'aria-hidden': 'true' }),
                h('span', { class: 'switch-text' }, p.name,
                    p.restart ? h('span', { class: 'tag' }, 'restarts') : null)));
    }

    /** @private Speed first, then the demo's own numbers. */
    buildReadouts(info) {
        const dl = this.els.readouts;
        this.speedEl = h('span', { class: 'num' }, '—');
        dl.append(h('div', { class: 'readout', title: 'Simulated time divided by real time, over the last second' },
            h('dt', {}, 'Speed'), h('dd', {}, this.speedEl)));
        // Hash pieces are joined into one readout, in hexadecimal (shared/demo.h).
        const groups = new Map(hashGroups(info.metrics).map((g) => [g.start, g]));
        for (let i = 0; i < info.metrics.length; i++) {
            const m = info.metrics[i];
            const num = h('span', { class: 'num' }, '—');
            const g = groups.get(i);
            if (g) {
                this.metricEls.push({ el: num, text: '—', index: i, hash: g.count });
                dl.append(h('div', { class: 'readout readout--hash', title: `${16 * g.count}-bit hash of the whole state` },
                    h('dt', {}, g.name), h('dd', {}, num)));
                i += g.count - 1;
                continue;
            }
            if (m.unit === 'hash') continue;
            this.metricEls.push({ el: num, text: '—', index: i, hash: 0 });
            dl.append(h('div', { class: 'readout' },
                h('dt', {}, m.name),
                h('dd', {}, num, m.unit ? h('span', { class: 'unit' }, ` ${m.unit}`) : null)));
        }
        dl.hidden = false;
    }
}

/**
 * Build the demo picker: one card per demo, each a plain link to its hash.
 * @param {HTMLElement} list  a <ul>
 * @param {readonly import('./manifest.js').DemoEntry[]} demos
 * @returns {(id: string) => void} marks the card of the demo being shown
 */
export function buildPicker(list, demos) {
    list.replaceChildren(...demos.map((d) => h('li', {},
        h('a', { class: 'card', href: `#${d.id}`, 'data-id': d.id },
            h('span', { class: 'card-media' },
                d.poster
                    ? h('img', { src: d.poster, alt: '', width: 800, height: 450, loading: 'lazy', decoding: 'async' })
                    // No poster yet: the title on a plain panel.
                    : h('span', { class: 'card-placeholder', 'aria-hidden': 'true' }, d.title)),
            h('span', { class: 'card-body' },
                h('span', { class: 'card-title' }, d.title),
                h('span', { class: 'card-blurb' }, d.blurb))))));
    return (id) => {
        for (const a of list.querySelectorAll('a.card')) {
            if (/** @type {HTMLElement} */ (a).dataset.id === id) a.setAttribute('aria-current', 'page');
            else a.removeAttribute('aria-current');
        }
    };
}

/**
 * @typedef {object} AboutElements
 * @property {HTMLElement} title
 * @property {HTMLElement} body
 * @property {HTMLAnchorElement} source
 * @property {HTMLElement} result
 */

/**
 * Fill the text half of "About this demo" (POL-1).
 * @param {AboutElements} els
 * @param {import('./manifest.js').DemoEntry} entry
 * @param {import('./runtime.js').DemoInfo | null} info  null before it loads
 * @param {(sceneId: number) => void} [measure]  load a test scene
 */
export function renderAbout(els, entry, info, measure) {
    els.title.textContent = info && info.name ? info.name : entry.title;
    const text = info && info.about ? info.about : entry.blurb;
    els.body.replaceChildren(...text.split(/\n\s*\n/).map((para) => h('p', {}, para.trim())));
    // Test scenes ("Martin & Moyce test", "Momentum test" ...) show the proof
    // graphs: link to them.
    const tests = info && measure ? info.scenes.filter((s) => /\btest\b/i.test(s.name)) : [];
    if (tests.length) {
        els.body.append(h('p', { class: 'about-measure' }, 'See it measured: ',
            tests.map((s, i) => [i ? ', ' : '', h('button', {
                type: 'button', class: 'link-button', onclick: () => measure(s.id),
            }, s.name)])));
    }
    els.source.href = SOURCE_BASE + entry.id;
}

/**
 * Fill the result half: the headline check from the results file, or "Not
 * measured yet". Every number shown comes from the file (12.2).
 * @param {HTMLElement} el
 * @param {import('./manifest.js').DemoEntry} entry
 * @param {string|undefined} variantId  quality level shown, for water
 * @param {AbortSignal} signal  aborted when the visitor moves on
 */
export async function renderResult(el, entry, variantId, signal) {
    el.replaceChildren(h('p', { class: 'result-kicker' }, 'Headline result'),
        h('p', { class: 'result-wait' }, 'Loading the measured result…'));
    let headline = null;
    try {
        headline = await loadHeadline(entry.id, variantId, signal);
    } catch {
        if (signal.aborted) return;
    }
    if (signal.aborted) return;

    const level = variantId && entry.variants ? entry.variants.find((v) => v.id === variantId) : null;
    const parts = [h('p', { class: 'result-kicker' }, 'Headline result',
        level ? h('span', { class: 'tag' }, `${level.label} quality`) : null)];

    if (!headline) {
        parts.push(h('p', { class: 'result-none' }, 'Not measured yet.'));
    } else {
        const c = headline.check;
        const cell = (label, v) => h('div', {}, h('dt', {}, label), h('dd', { class: 'num' }, formatMeasured(v)));
        parts.push(
            h('p', { class: 'result-name' }, c.name),
            h('dl', { class: 'result-grid' },
                cell('Measured', c.measured), cell('Reference', c.reference),
                cell('Error', c.error), cell('Tolerance', c.tolerance)),
            c.unit ? h('p', { class: 'result-unit' }, `Unit: ${c.unit}`) : null,
            h('p', { class: 'result-verdict' },
                h('span', { class: c.pass ? 'badge badge--pass' : 'badge badge--fail' }, c.pass ? 'Pass' : 'Fail'),
                h('span', { class: 'result-meta' },
                    headline.build === 'wasm' ? 'WebAssembly build' : headline.build === 'native' ? 'Native build' : headline.build,
                    commitLink(headline.commit))));
    }
    if (entry.id === 'water') {
        parts.push(h('p', { class: 'result-note' },
            'Time is aligned at one point, as in the original paper (Martin & Moyce, 1952).'));
    }
    // Leave out the parts that are null (no unit): replaceChildren would print them.
    el.replaceChildren(...parts.filter(Boolean));
}

/** " · commit abc1234", linked when it looks like a real hash. */
function commitLink(commit) {
    if (!commit || commit === 'unknown') return null;
    const short = commit.slice(0, 7);
    if (/^[0-9a-f]{7,40}$/i.test(commit)) {
        return [' · commit ', h('a', { href: COMMIT_BASE + commit, class: 'num' }, short)];
    }
    return ` · ${short}`;
}
