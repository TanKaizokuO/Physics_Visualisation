/**
 * @file "Live proof": the strip under the stage with the frame's charts and
 * the demo's equation cards (shared/demo.h, "charts" and "equations").
 *
 * It sits below the canvas on a laptop and below the controls on a phone, so
 * it never covers the simulation. It can be folded away, and draws nothing
 * while folded or scrolled off screen.
 */
import { ChartPanel } from './charts.js';
import { h, formatNumber } from './ui.js';

/** Charts are redrawn at most this often while the demo runs. */
const CHART_INTERVAL_MS = 100;
/** Equation values change at most this often, so they can be read. */
const VALUE_INTERVAL_MS = 250;

export class ProofPanel {
    /**
     * @param {{root: HTMLDetailsElement, charts: HTMLElement, equations: HTMLElement}} els
     * @param {() => void} requestDraw  ask the loop for one more frame (while paused)
     */
    constructor(els, requestDraw) {
        this.els = els;
        this.requestDraw = requestDraw;
        this.charts = new ChartPanel(els.charts);
        /** @type {{el: HTMLElement, index: number, unit: string, text: string}[]} */
        this.values = [];
        this.visible = false;
        this.lastChart = -Infinity;
        this.lastValues = -Infinity;
        /** @type {import('./runtime.js').DemoInfo | null} */
        this.info = null;

        new IntersectionObserver((entries) => {
            for (const en of entries) this.visible = en.isIntersecting;
            if (this.visible) this.kick();
        }, { threshold: 0 }).observe(els.root);
        els.root.addEventListener('toggle', () => this.kick());
    }

    /** @private Draw soon: the strip just came into view or was opened. */
    kick() {
        this.lastChart = -Infinity;
        this.lastValues = -Infinity;
        if (this.info) this.requestDraw();
    }

    /** True when there is something to draw and someone to see it. */
    get live() {
        return this.visible && this.els.root.open && !this.els.root.hidden;
    }

    /** @param {import('./runtime.js').DemoInfo | null} info */
    attach(info) {
        this.info = info;
        this.charts.attach(info ? info.charts : []);
        this.buildEquations(info);
        this.els.root.hidden = !info || (info.charts.length === 0 && info.equations.length === 0);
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
        if (!this.info || !this.live) return;
        if (this.charts.any && (!running || now - this.lastChart >= CHART_INTERVAL_MS)) {
            this.lastChart = now;
            this.charts.draw(frame);
        }
        if (this.values.length && (!running || now - this.lastValues >= VALUE_INTERVAL_MS)) {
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
