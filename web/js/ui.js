/**
 * @file Everything the visitor clicks, built from the demo's own description
 * (WEB-3): tools, scenes, parameters, actions and live readouts; plus the
 * "About this demo" panel and hash routing (WEB-2).
 *
 * Nothing here knows a particular demo. A new demo needs no new page code.
 */
import { loadHeadline, headlineText, formatMeasured } from './results.js';
import { hashGroups, joinHash, hashHex } from './bitcheck.js';

/** Where each demo's source lives; the demo id is appended. */
export const SOURCE_BASE = 'https://github.com/TanKaizokuO/Physics_Visualisation/tree/main/demos/';
const COMMIT_BASE = 'https://github.com/TanKaizokuO/Physics_Visualisation/commit/';

/** The limit mark sits at 80% of a gauge, so a failing value can pass it. */
const LIMIT_AT = 80;
/** Tools shown as round buttons under the stage; the rest are behind "More". */
const MAIN_TOOLS = 3;
/** Sliders shown as knobs under the stage: the demo's first ones. */
const MAIN_KNOBS = 2;
/** Drag distance, in CSS pixels, that turns a knob from end to end. */
const KNOB_DRAG_PX = 160;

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

/** Line icons for tool buttons, by what the tool's name says it does. */
const TOOL_ICONS = [
    [/erase/i, 'M5 15l8-9 6 5-7 8H9zM9 19h11M9 11l6 5'],
    [/draw|wall/i, 'M4 20l1-5L16 4l4 4L9 19zM14 6l4 4'],
    [/push/i, 'M4 12h13M12 7l5 5-5 5M20 5v14'],
    [/pour/i, 'M5 4h9l-1.500 7h-6zM16 12v1M17 16v1M18 20v1'],
    [/stir|rotate/i, 'M19 12a7 7 0 1 1-2.500-5.400M17 3v4h-4M12 11.500v1'],
    [/cut/i, 'M7 5l10 12M17 5L7 17M7 20a2 2 0 1 0 0-4 2 2 0 0 0 0 4M17 20a2 2 0 1 0 0-4 2 2 0 0 0 0 4'],
    [/explode/i, 'M12 3v5M12 16v5M3 12h5M16 12h5M6 6l3 3M15 15l3 3M18 6l-3 3M9 15l-3 3'],
    [/throw|fling|launch/i, 'M5 19L18 6M9 6h9v9'],
    [/box/i, 'M5 5h14v14H5z'],
    [/ball|mass/i, 'M12 19a7 7 0 1 0 0-14 7 7 0 0 0 0 14'],
    [/drop/i, 'M12 3c4 5 6 8 6 11a6 6 0 0 1-12 0c0-3 2-6 6-11z'],
    [/rope/i, 'M4 6c0 9 16 3 16 12M4 4v2M20 18v2'],
    [/move/i, 'M12 3v18M3 12h18M9 6l3-3 3 3M9 18l3 3 3-3M6 9l-3 3 3 3M18 9l3 3-3 3'],
    [/attract/i, 'M12 20a8 8 0 1 0 0-16 8 8 0 0 0 0 16M12 15a3 3 0 1 0 0-6 3 3 0 0 0 0 6'],
    [/deflate/i, 'M4 4l6 6M10 5v5H5M20 20l-6-6M14 19v-5h5'],
    [/inflate/i, 'M10 10L4 4M4 9V4h5M14 14l6 6M20 15v5h-5'],
    [/grab|hand|drag|pull|poke/i, 'M8 12V6a1.500 1.500 0 0 1 3 0v5V4.500a1.500 1.500 0 0 1 3 0V11V6a1.500 1.500 0 0 1 3 0v8c0 4-2 7-6 7-3 0-4-2-7-7 0-2 2-2 4 1'],
];

/** @param {string} name  a tool's name @returns {SVGElement} */
function toolIcon(name) {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('class', 'icon');
    svg.setAttribute('viewBox', '0 0 24 24');
    svg.setAttribute('aria-hidden', 'true');
    svg.setAttribute('focusable', 'false');
    const path = document.createElementNS(ns, 'path');
    const found = TOOL_ICONS.find(([re]) => re.test(name));
    path.setAttribute('d', found ? found[1] : 'M12 13a1 1 0 1 0 0-2 1 1 0 0 0 0 2');
    path.setAttribute('fill', 'none');
    path.setAttribute('stroke', 'currentColor');
    path.setAttribute('stroke-width', '2');
    path.setAttribute('stroke-linecap', 'round');
    path.setAttribute('stroke-linejoin', 'round');
    svg.append(path);
    return svg;
}

/**
 * The bar of a result: how much of the allowed error the measured one uses.
 * @param {import('./results.js').Check} check
 */
export function gauge(check) {
    const bar = h('span', { class: 'gauge', 'aria-hidden': 'true' }, h('i'), h('u'));
    const share = check.tolerance > 0 && check.error !== null ? Math.abs(check.error) / check.tolerance : 0;
    // CSSOM writes are allowed by the CSP.
    bar.style.setProperty('--fill', `${Math.min(100, share * LIMIT_AT)}%`);
    return bar;
}

/** @param {boolean} pass */
export const verdict = (pass) => h('span', { class: pass ? 'verdict' : 'verdict verdict--fail' }, pass ? '✓ PASS' : '✕ FAIL');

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
 * @property {HTMLElement} tools     the main tools, under the stage
 * @property {HTMLElement} toolsMore the other tools, behind "More"
 * @property {HTMLElement} knobs     the two main sliders, under the stage
 * @property {HTMLElement} scene
 * @property {HTMLElement} quality
 * @property {HTMLElement} actions
 * @property {HTMLElement} params
 * @property {HTMLElement} inside    "Inside view" toggles (overlay parameters)
 * @property {HTMLButtonElement} more  marked when the tool in use is behind it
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
        for (const el of [e.tools, e.toolsMore, e.knobs, e.scene, e.quality, e.actions, e.inside, e.params, e.readouts]) {
            el.replaceChildren();
            el.hidden = true;
        }
        e.more.classList.remove('has-active');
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
        const main = h('div', { class: 'rounds', role: 'group', 'aria-label': 'Tool' });
        const rest = h('div', { class: 'chips', role: 'group', 'aria-labelledby': 'ctl-tools-label' });
        info.tools.forEach((t, i) => {
            const first = i < MAIN_TOOLS;
            const b = /** @type {HTMLButtonElement} */ (h('button', {
                type: 'button', class: first ? 'round' : 'tool-pill', 'aria-pressed': 'false', 'data-id': t.id,
                title: t.hint || null,
                onclick: () => {
                    if (!this.demo) return;
                    this.demo.setParam(info.tool_param, t.id);
                    this.showTool(t.id);
                    this.hooks.tool(t);
                },
            }, toolIcon(t.name), h('span', {}, t.name)));
            this.toolButtons.push(b);
            (first ? main : rest).append(b);
        });
        this.els.tools.append(main);
        this.els.tools.hidden = false;
        if (info.tools.length > MAIN_TOOLS) {
            this.els.toolsMore.append(h('span', { class: 'ctl-label', id: 'ctl-tools-label' }, 'More tools'), rest);
            this.els.toolsMore.hidden = false;
        }
    }

    /** @private */
    showTool(id) {
        for (const b of this.toolButtons) b.setAttribute('aria-pressed', String(Number(b.dataset.id) === id));
        const behind = this.toolButtons.findIndex((b) => Number(b.dataset.id) === id) >= MAIN_TOOLS;
        this.els.more.classList.toggle('has-active', behind);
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

    /** @private Sliders, choices and switches, by kind; the first sliders are knobs. */
    buildParams(info) {
        let count = 0, knobs = 0;
        for (const p of info.params) {
            if (p.id === info.tool_param) continue; // shown as the tool buttons
            if (p.overlay) continue; // shown under "Inside view"
            if (p.kind === 'range' && knobs < MAIN_KNOBS) {
                this.els.knobs.append(this.knobParam(p));
                knobs++;
                continue;
            }
            const el = p.kind === 'range' ? this.rangeParam(p)
                : p.kind === 'choice' ? this.choiceParam(p)
                    : this.toggleParam(p);
            this.els.params.append(el);
            count++;
        }
        this.els.knobs.hidden = knobs === 0;
        this.els.params.hidden = count === 0;
    }

    /**
     * @private A slider drawn as a round knob. It stays a real range input
     * (focus, arrow keys, screen readers); dragging the dial up or right
     * turns it.
     */
    knobParam(p) {
        const el = this.rangeParam(p);
        const input = /** @type {HTMLInputElement} */ (el.querySelector('input'));
        input.classList.add('knob-input');
        const face = h('span', { class: 'knob-face', 'aria-hidden': 'true' });
        const dial = h('span', { class: 'knob-dial' }, input, face);
        el.classList.add('knob');
        el.prepend(dial);
        let from = null;
        dial.addEventListener('pointerdown', (e) => {
            if (e.button !== 0) return;
            e.preventDefault();
            input.focus({ preventScroll: true });
            dial.setPointerCapture(e.pointerId);
            from = { x: e.clientX, y: e.clientY, v: Number(input.value), moved: false };
        });
        dial.addEventListener('pointermove', (e) => {
            if (!from) return;
            const turn = (e.clientX - from.x - (e.clientY - from.y)) / KNOB_DRAG_PX;
            const before = input.value;
            input.value = String(from.v + turn * (p.max - p.min));
            if (input.value === before) return;
            from.moved = true;
            input.dispatchEvent(new Event('input', { bubbles: true }));
        });
        const end = () => {
            if (from && from.moved) input.dispatchEvent(new Event('change', { bubbles: true }));
            from = null;
        };
        dial.addEventListener('pointerup', end);
        dial.addEventListener('pointercancel', end);
        return el;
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
            const share = span > 0 ? (v - p.min) / span : 0;
            input.style.setProperty('--fill', `${share * 100}%`);
            // The same, as a number, for a knob's dial and pointer.
            input.parentElement.style.setProperty('--turn', String(share));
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
 * @typedef {object} ResultElements
 * @property {HTMLElement} result   the card in "About this demo"
 * @property {HTMLElement} readout  the lit readout above the stage
 * @property {HTMLDetailsElement} checksFold
 * @property {HTMLElement} checksTitle
 * @property {HTMLElement} checksSub
 * @property {HTMLElement} checks
 */

/**
 * Show the headline check from the results file in the readout and the About
 * card, and every check in the fold; or "Not measured yet". Every number
 * shown comes from the file (12.2).
 * @param {ResultElements} els
 * @param {import('./manifest.js').DemoEntry} entry
 * @param {string|undefined} variantId  quality level shown, for water
 * @param {AbortSignal} signal  aborted when the visitor moves on
 */
export async function renderResult(els, entry, variantId, signal) {
    const el = els.result;
    el.replaceChildren(h('p', { class: 'result-kicker' }, 'Headline result'),
        h('p', { class: 'result-wait' }, 'Loading the measured result…'));
    // Another level of the same demo keeps its readout until the new one is
    // here, so nothing below it moves.
    if (els.readout.dataset.demo !== entry.id) {
        els.readout.dataset.demo = entry.id;
        els.readout.replaceChildren(h('span', { class: 'led-what' }, 'Loading the measured result…'));
    }
    els.checksFold.hidden = true;
    els.checks.replaceChildren();
    let headline = null;
    try {
        headline = await loadHeadline(entry.id, variantId, signal);
    } catch {
        if (signal.aborted) return;
    }
    if (signal.aborted) return;

    const level = variantId && entry.variants ? entry.variants.find((v) => v.id === variantId) : null;
    showReadout(els.readout, headline, level);
    showChecks(els, headline, level);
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
                h('span', { class: 'result-meta' }, buildName(headline.build), commitLink(headline.commit))));
    }
    if (entry.id === 'water') {
        parts.push(h('p', { class: 'result-note' },
            'Time is aligned at one point, as in the original paper (Martin & Moyce, 1952).'));
    }
    // Leave out the parts that are null (no unit): replaceChildren would print them.
    el.replaceChildren(...parts.filter(Boolean));
}

const buildName = (build) => (build === 'wasm' ? 'WebAssembly build' : build === 'native' ? 'Native build' : build);

/** The readout above the stage: name, value, verdict, gauge, limit. */
function showReadout(el, headline, level) {
    if (!headline) {
        el.replaceChildren(h('span', { class: 'led-what' }, 'Not measured yet.'));
        el.classList.remove('is-fail');
        return;
    }
    const c = headline.check;
    const { value, limit } = headlineText(c);
    el.classList.toggle('is-fail', !c.pass);
    el.replaceChildren(
        h('span', { class: 'led-what' }, c.name),
        h('span', { class: 'led-value' }, value),
        verdict(c.pass),
        gauge(c),
        h('span', { class: 'led-limit' }, c.pass ? `limit ${limit}` : `error ${value}, limit ${limit}`),
        h('span', { class: 'led-level' }, level ? `${level.label} quality` : ''));
}

/** Every check in the results file, as a table in its fold. */
function showChecks(els, headline, level) {
    if (!headline) return;
    const { total, passed } = headline.checks;
    els.checksTitle.textContent = `All ${total} checks`;
    els.checksSub.textContent = `${passed} of ${total} pass in the ${buildName(headline.build)}`;
    const num = (v, unit) => (v === null ? '—' : `${formatMeasured(v)}${unit ? ` ${unit}` : ''}`);
    const table = h('table', { class: 'checks' },
        h('thead', {}, h('tr', {}, ['Check', 'Measured', 'Reference', 'Result'].map((t) => h('th', { scope: 'col' }, t)))),
        h('tbody', {}, headline.list.map((c) => h('tr', {},
            h('td', {}, c.name),
            h('td', { class: 'num' }, num(c.measured, c.unit)),
            h('td', { class: 'num' }, num(c.reference, c.unit)),
            h('td', { class: c.pass ? 'is-pass' : 'is-fail' }, c.pass ? '✓ Pass' : '✕ Fail')))));
    els.checks.replaceChildren(
        h('div', { class: 'checks-scroll', tabindex: 0, role: 'region', 'aria-label': 'Checks table' }, table),
        h('p', { class: 'checks-note' },
            level ? `These are the ${level.label} quality level’s checks, from ${headline.file}.` : `From ${headline.file}.`));
    els.checksFold.hidden = false;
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
