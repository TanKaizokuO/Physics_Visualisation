/**
 * @file "Live proof": the small chart that is always beside the stage, the
 * fold with every chart of the frame, and the fold with the demo's equation
 * cards (shared/demo.h, "charts" and "equations").
 *
 * Each part draws only while it is on screen, and a fold only while open.
 */
import { ChartPanel } from './charts.js';
import { h, formatNumber } from './ui.js';

/** Charts are redrawn at most this often while the demo runs. */
const CHART_INTERVAL_MS = 100;
/** Equation values change at most this often, so they can be read. */
const VALUE_INTERVAL_MS = 250;

export class ProofPanel {
    /**
     * @param {{root: HTMLDetailsElement, charts: HTMLElement, mini: HTMLElement, miniPlot: HTMLElement,
     *          eqRoot: HTMLDetailsElement, eqSub: HTMLElement, equations: HTMLElement}} els
     * @param {() => void} requestDraw  ask the loop for one more frame (while paused)
     */
    constructor(els, requestDraw) {
        this.els = els;
        this.requestDraw = requestDraw;
        this.charts = new ChartPanel(els.charts);
        this.miniChart = new ChartPanel(els.miniPlot, true);
        /** @type {{el: HTMLElement, index: number, unit: string, text: string}[]} */
        this.values = [];
        /** @type {Set<Element>} the parts on screen */
        this.seen = new Set();
        this.lastChart = -Infinity;
        this.lastValues = -Infinity;
        /** @type {import('./runtime.js').DemoInfo | null} */
        this.info = null;

        const watch = new IntersectionObserver((entries) => {
            let came = false;
            for (const en of entries) {
                if (en.isIntersecting) {
                    this.seen.add(en.target);
                    came = true;
                } else this.seen.delete(en.target);
            }
            if (came) this.kick();
        }, { threshold: 0 });
        for (const el of [els.mini, els.root, els.eqRoot]) watch.observe(el);
        els.root.addEventListener('toggle', () => this.kick());
        els.eqRoot.addEventListener('toggle', () => this.kick());
    }

    /** @private Draw soon: a part just came into view or was opened. */
    kick() {
        this.lastChart = -Infinity;
        this.lastValues = -Infinity;
        if (this.info) this.requestDraw();
    }

    /** True when there is something to draw in this part and someone to see it. */
    live(el) {
        return this.seen.has(el) && !el.hidden && el.open !== false;
    }

    /** @param {import('./runtime.js').DemoInfo | null} info */
    attach(info) {
        this.info = info;
        this.charts.attach(info ? info.charts : []);
        this.miniChart.attach(info ? info.charts : []);
        this.buildEquations(info);
        const none = !info || info.charts.length === 0;
        this.els.root.hidden = none;
        this.els.mini.hidden = none;
        const eqs = info ? info.equations.length : 0;
        this.els.eqRoot.hidden = eqs === 0;
        this.els.eqSub.textContent = eqs ? `${eqs} for ${info.name}` : '';
        this.lastChart = -Infinity;
    }

    /** @private */
    buildEquations(info) {
        const box = this.els.equations;
        this.values = [];
        box.replaceChildren();
        const eqs = info ? info.equations : [];
        box.hidden = eqs.length === 0;
        for (const eq of eqs) {
            const vals = eq.metrics.map((index) => {
                const m = info.metrics[index];
                const dd = h('dd', { class: 'num' }, '—');
                this.values.push({ el: dd, index, unit: m.unit || '', text: '—' });
                return h('div', { class: 'eq-val' }, h('dt', {}, m.name), dd);
            });
            box.append(h('div', { class: 'eq' },
                h('p', { class: 'eq-text' }, eq.text),
                vals.length ? h('dl', { class: 'eq-vals' }, vals) : null));
        }
    }

    /**
     * Every tick, while the frame's data is valid.
     * @param {import('./abi.js').FrameView} frame
     * @param {number} now
     * @param {boolean} running
     */
    frame(frame, now, running) {
        if (!this.info) return;
        if (this.charts.any && (!running || now - this.lastChart >= CHART_INTERVAL_MS)) {
            const mini = this.live(this.els.mini), full = this.live(this.els.root);
            if (mini || full) this.lastChart = now;
            if (mini) this.miniChart.draw(frame);
            if (full) this.charts.draw(frame);
        }
        if (this.values.length && this.live(this.els.eqRoot) && (!running || now - this.lastValues >= VALUE_INTERVAL_MS)) {
            this.lastValues = now;
            this.showValues(frame);
        }
    }

    /**
     * @private The live values on the equation cards.
     * @param {import('./abi.js').FrameView} frame
     */
    showValues(frame) {
        for (const v of this.values) {
            let text = '—';
            if (v.index < frame.metricCount) {
                const x = frame.metrics[v.index];
                if (v.unit === 'hash') text = Number.isInteger(x) ? `0x${x.toString(16).padStart(4, '0')}` : '—';
                else text = formatNumber(x) + (v.unit ? ` ${v.unit}` : '');
            }
            if (text !== v.text) {
                v.text = text;
                v.el.textContent = text;
            }
        }
    }
}
