/**
 * @file The frame's live charts (shared/demo.h, "Charts"), drawn with the 2D
 * canvas: measured data as a solid line, the reference dashed, with ticks
 * and axis labels from the demo's info.
 *
 * Chart data lives in wasm memory and is valid only until the next call into
 * the demo, so draw() reads and draws in one go and keeps no reference.
 */
import { DEMO_CHART_LINE } from './abi.js';
import { h, formatNumber } from './ui.js';

/** Plot margins in CSS pixels; the left one grows with the tick labels. */
const PAD_TOP = 8;
const PAD_RIGHT = 10;
const PAD_BOTTOM = 20;
const FONT = '10.5px ui-monospace, "SF Mono", Menlo, Consolas, "DejaVu Sans Mono", monospace';

/** Colours from the style sheet, read once. */
let palette = null;
function colours() {
    if (palette) return palette;
    const css = getComputedStyle(document.documentElement);
    const get = (name, d) => css.getPropertyValue(name).trim() || d;
    palette = {
        measured: get('--chart-measured', '#63d0e6'),
        second: '#d69cf2',
        reference: get('--chart-reference', '#e8b04a'),
        grid: get('--chart-grid', '#20272f'),
        axis: get('--chart-axis', '#2a333d'),
        text: get('--chart-text', '#9aa4b1'),
        backing: 'rgba(12, 15, 19, 0.82)',
    };
    return palette;
}

/**
 * Tick positions at a "nice" step (1, 2, 2.5 or 5 times a power of ten).
 * @param {number} lo
 * @param {number} hi
 * @param {number} most  at most about this many
 * @returns {{values: number[], step: number}}
 */
export function niceTicks(lo, hi, most) {
    const span = hi - lo;
    if (!(span > 0) || !Number.isFinite(span)) return { values: [lo], step: 1 };
    const raw = span / Math.max(1, most);
    const mag = 10 ** Math.floor(Math.log10(raw));
    const r = raw / mag;
    const step = (r <= 1 ? 1 : r <= 2 ? 2 : r <= 2.5 ? 2.5 : r <= 5 ? 5 : 10) * mag;
    const values = [];
    const first = Math.ceil(lo / step - 1e-9);
    for (let k = first; k * step <= hi + step * 1e-9 && values.length < 50; k++) {
        const v = k * step;
        values.push(Math.abs(v) < step * 1e-9 ? 0 : v);
    }
    return { values, step };
}

/** A tick label: as many decimals as the step needs, exponents when huge or tiny. */
function tickLabel(v, step) {
    if (v === 0) return '0';
    const a = Math.abs(v);
    if (a >= 1e5 || step < 1e-4) return v.toExponential(1).replace('e+', 'e');
    let dec = Math.max(0, -Math.floor(Math.log10(step) + 1e-9));
    if (Math.abs(step / 10 ** -dec - Math.round(step / 10 ** -dec)) > 1e-6) dec++; // 2.5, 0.25 ...
    return v.toFixed(Math.min(dec, 6));
}

/* Series 1 is the reference (drawn dashed, shared/demo.h) unless its name says
 * it is a second measured quantity, as the pendulum's "Upper arm θ₁" and
 * "Lower arm θ₂". The names decide, never the slot alone. */
const REFERENCE_RE = /exact|reference|theor|predict|expect|analytic|ideal|law|equation|formula|model|limit|bound|target|start|initial|equilibrium|catenary|far field|fraunhofer|martin|moyce|kepler|breaks|weight|contour|fit\b|nrt|=|√|½/i;
const MEASURED_RE = /measured|simulated|traced|detected|sampled|observed/i;

/**
 * Whether series 1 is a second measured series rather than a reference.
 * @param {string[]} names
 */
export function secondIsMeasured(names) {
    const a = names[0] || '', b = names[1] || '';
    if (!b || REFERENCE_RE.test(b)) return false;
    if (MEASURED_RE.test(b)) return true;
    // Names that share a word ("Upper arm", "Lower arm") name two of a kind.
    const words = (s) => new Set(s.toLowerCase().match(/[a-z\u00c0-\u024f]{3,}/g) || []);
    const wa = words(a);
    for (const w of words(b)) if (wa.has(w)) return true;
    return false;
}

/** The unit in an axis label: "Front (m)" -> "m". */
function unitOf(label) {
    const m = label.match(/\(([^()]+)\)\s*$/);
    return m ? m[1] : '';
}

/**
 * Value of a series at x by linear interpolation, if its x only grows and
 * covers x; else null.
 */
function valueAt(f32, offset, count, x) {
    if (count < 2) return null;
    const x0 = f32[offset], xn = f32[offset + 2 * (count - 1)];
    if (!(xn > x0) || x < x0 || x > xn) return null;
    // Only for a series that runs left to right (not a phase portrait or a stem).
    for (let i = 1, o = offset + 2; i < count; i++, o += 2) if (!(f32[o] >= f32[o - 2])) return null;
    let lo = 0, hi = count - 1;
    while (hi - lo > 1) {
        const mid = (lo + hi) >> 1;
        if (f32[offset + 2 * mid] <= x) lo = mid;
        else hi = mid;
    }
    const xa = f32[offset + 2 * lo], ya = f32[offset + 2 * lo + 1];
    const xb = f32[offset + 2 * hi], yb = f32[offset + 2 * hi + 1];
    if (!(xb >= xa)) return null;
    const t = xb > xa ? (x - xa) / (xb - xa) : 0;
    const v = ya + (yb - ya) * t;
    return Number.isFinite(v) ? v : null;
}

/** One chart on the page: a figure with its own canvas. */
class ChartSlot {
    /** @param {boolean} mini  the small chart: title and lines only */
    constructor(mini) {
        this.mini = mini;
        this.title = h('span', { class: 'chart-title' });
        this.keyMeasured = h('span', { class: 'chart-key chart-key--measured' });
        this.keyReference = h('span', { class: 'chart-key chart-key--reference' });
        this.canvas = /** @type {HTMLCanvasElement} */ (h('canvas', { class: 'chart-canvas', role: 'img' }));
        this.now = h('p', { class: 'chart-now num' });
        this.el = h('figure', { class: 'chart' },
            h('figcaption', { class: 'chart-head' }, this.title,
                mini ? null : h('span', { class: 'chart-keys' }, this.keyMeasured, this.keyReference)),
            this.canvas, mini ? null : this.now);
        this.ctx = this.canvas.getContext('2d');
        /** info index shown, or -1 */
        this.infoIndex = -1;
        this.nowText = '';
        /** @type {import('./runtime.js').ChartInfo | null} */
        this.text = null;
        /** Series 1 is measured too: solid, in a second colour. */
        this.twoMeasured = false;
    }

    /** @param {import('./runtime.js').ChartInfo} c @param {number} index */
    label(c, index) {
        if (this.infoIndex === index && this.text === c) return;
        this.infoIndex = index;
        this.text = c;
        this.title.textContent = c.title;
        this.keyMeasured.textContent = c.series[0] || 'Measured';
        this.keyReference.textContent = c.series[1] || '';
        this.keyReference.hidden = !c.series[1];
        this.twoMeasured = secondIsMeasured(c.series);
        this.keyReference.classList.toggle('chart-key--second', this.twoMeasured);
        const axes = [c.y, c.x].filter(Boolean).join(' against ');
        this.canvas.setAttribute('aria-label', axes ? `${c.title}: ${axes}` : c.title);
    }

    /**
     * @param {import('./abi.js').ChartView} chart
     * @param {Float32Array} f32
     */
    draw(chart, f32) {
        const ctx = this.ctx;
        const text = this.text;
        if (!ctx || !text) return;
        const cssW = this.canvas.clientWidth, cssH = this.canvas.clientHeight;
        if (cssW < 20 || cssH < 20) return;
        const dpr = Math.min(window.devicePixelRatio || 1, 2);
        const bw = Math.round(cssW * dpr), bh = Math.round(cssH * dpr);
        if (this.canvas.width !== bw || this.canvas.height !== bh) {
            this.canvas.width = bw;
            this.canvas.height = bh;
        }
        const col = colours();
        ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
        ctx.clearRect(0, 0, cssW, cssH);
        ctx.font = FONT;

        // Ranges: as given, or fitted to every finite point of both series.
        let xmin = Infinity, xmax = -Infinity, ymin = Infinity, ymax = -Infinity;
        const n = Math.min(chart.seriesCount, 2);
        for (let k = 0; k < n; k++) {
            const s = chart.series[k];
            for (let i = 0, o = s.offset; i < s.count; i++, o += 2) {
                const x = f32[o], y = f32[o + 1];
                if (!Number.isFinite(x) || !Number.isFinite(y)) continue;
                if (x < xmin) xmin = x;
                if (x > xmax) xmax = x;
                if (y < ymin) ymin = y;
                if (y > ymax) ymax = y;
            }
        }
        let x0 = chart.x0, x1 = chart.x1, y0 = chart.y0, y1 = chart.y1;
        if (!(x1 > x0) || !Number.isFinite(x0) || !Number.isFinite(x1)) {
            x0 = xmin; x1 = xmax;
            if (!(x1 > x0)) { x0 = Number.isFinite(xmin) ? xmin - 1 : 0; x1 = Number.isFinite(xmax) ? xmax + 1 : 1; }
        }
        if (!(y1 > y0) || !Number.isFinite(y0) || !Number.isFinite(y1)) {
            y0 = ymin; y1 = ymax;
            if (!(y1 > y0)) {
                const c = Number.isFinite(ymin) ? ymin : 0;
                const d = Math.abs(c) * 0.1 || 1;
                y0 = c - d; y1 = c + d;
            } else {
                const padY = (y1 - y0) * 0.06;
                y0 -= padY; y1 += padY;
            }
        }

        // The small chart has no x labels: the lines get the room.
        const padBottom = this.mini ? 6 : PAD_BOTTOM;
        const plotH = cssH - PAD_TOP - padBottom;
        const yt = niceTicks(y0, y1, Math.max(2, Math.floor(plotH / 28)));
        const yLabels = yt.values.map((v) => tickLabel(v, yt.step));
        let padLeft = 8;
        for (const s of yLabels) padLeft = Math.max(padLeft, ctx.measureText(s).width + 10);
        padLeft = Math.min(Math.ceil(padLeft), Math.floor(cssW * 0.35));
        const plotW = cssW - padLeft - PAD_RIGHT;
        if (plotW < 10 || plotH < 10) return;
        const xt = niceTicks(x0, x1, Math.max(2, Math.floor(plotW / 64)));
        const sx = plotW / (x1 - x0), sy = plotH / (y1 - y0);
        const X = (x) => padLeft + (x - x0) * sx;
        const Y = (y) => PAD_TOP + plotH - (y - y0) * sy;

        // Grid and tick labels.
        ctx.lineWidth = 1;
        ctx.strokeStyle = col.grid;
        ctx.fillStyle = col.text;
        ctx.textAlign = 'right';
        ctx.textBaseline = 'middle';
        ctx.beginPath();
        yt.values.forEach((v, i) => {
            const py = Math.round(Y(v)) + 0.5;
            ctx.moveTo(padLeft, py);
            ctx.lineTo(padLeft + plotW, py);
            ctx.fillText(yLabels[i], padLeft - 5, py);
        });
        ctx.textAlign = 'center';
        ctx.textBaseline = 'top';
        xt.values.forEach((v) => {
            const px = Math.round(X(v)) + 0.5;
            ctx.moveTo(px, PAD_TOP);
            ctx.lineTo(px, PAD_TOP + plotH);
            if (!this.mini) ctx.fillText(tickLabel(v, xt.step), Math.min(Math.max(px, padLeft + 8), cssW - 12), PAD_TOP + plotH + 5);
        });
        ctx.stroke();
        ctx.strokeStyle = col.axis;
        ctx.strokeRect(padLeft + 0.5, PAD_TOP + 0.5, plotW - 1, plotH - 1);

        // Series: the reference underneath, dashed; the measured line on top.
        // Drawn as polylines in the demo's order, so a stem (the optics beam:
        // up, down, up at one x) shows as drawn.
        ctx.save();
        ctx.beginPath();
        ctx.rect(padLeft, PAD_TOP, plotW, plotH);
        ctx.clip();
        ctx.lineJoin = 'round';
        ctx.lineCap = 'round';
        for (let k = n - 1; k >= 0; k--) {
            const s = chart.series[k];
            if (s.count === 0) continue;
            const solid = k === 0 || this.twoMeasured;
            ctx.strokeStyle = k === 0 ? col.measured : this.twoMeasured ? col.second : col.reference;
            ctx.lineWidth = solid ? 1.75 : 1.5;
            ctx.setLineDash(solid ? [] : [5, 4]);
            ctx.beginPath();
            let pen = false;
            for (let i = 0, o = s.offset; i < s.count; i++, o += 2) {
                const x = f32[o], y = f32[o + 1];
                if (!Number.isFinite(x) || !Number.isFinite(y)) { pen = false; continue; }
                if (pen) ctx.lineTo(X(x), Y(y));
                else { ctx.moveTo(X(x), Y(y)); pen = true; }
            }
            if (s.count === 1) {
                // One point draws no line: show it as a dot.
                ctx.setLineDash([]);
                ctx.arc(X(f32[s.offset]), Y(f32[s.offset + 1]), 2, 0, 2 * Math.PI);
            }
            ctx.stroke();
        }
        ctx.restore();
        ctx.setLineDash([]);

        // The latest measured point, and the reference beside it.
        const m = chart.series[0];
        let now = '';
        if (n > 0 && m.count > 0) {
            const o = m.offset + 2 * (m.count - 1);
            const x = f32[o], y = f32[o + 1];
            if (Number.isFinite(x) && Number.isFinite(y)) {
                ctx.fillStyle = col.measured;
                ctx.beginPath();
                ctx.arc(X(x), Y(y), 2.5, 0, 2 * Math.PI);
                ctx.fill();
                const yu = unitOf(text.y), xu = unitOf(text.x);
                const fmt = (v, u) => `${formatNumber(v)}${u ? ` ${u}` : ''}`;
                now = `${text.series[0] || 'Measured'} ${fmt(y, yu)}`;
                if (n > 1 && chart.series[1].count > 0) {
                    const r = chart.series[1];
                    // A second measured series: its own latest point; a
                    // reference: its value at the measured point's x.
                    let ry = null;
                    if (this.twoMeasured) {
                        const v = f32[r.offset + 2 * (r.count - 1) + 1];
                        ry = Number.isFinite(v) ? v : null;
                    } else if (r.count > 1) {
                        ry = valueAt(f32, r.offset, r.count, x);
                    }
                    if (ry !== null) now += ` · ${text.series[1] || 'Reference'} ${fmt(ry, yu)}`;
                }
                if (text.x) now += ` · at ${fmt(x, xu)}`;
            }
        }
        if (now !== this.nowText) {
            this.nowText = now;
            this.now.textContent = now;
        }

        // Axis names, small, inside the corners of the plot, on a dark backing
        // so a line passing under them never hides them.
        if (this.mini) return;
        ctx.font = FONT;
        const tag = (label, x, y, right) => {
            const w = ctx.measureText(label).width;
            const left = right ? x - w : x;
            ctx.fillStyle = col.backing;
            ctx.fillRect(left - 3, y - 1, w + 6, 14);
            ctx.fillStyle = col.text;
            ctx.textAlign = 'left';
            ctx.textBaseline = 'top';
            ctx.fillText(label, left, y + 1);
        };
        if (text.y) tag(text.y, padLeft + 4, PAD_TOP + 3, false);
        if (text.x) tag(text.x, padLeft + plotW - 4, PAD_TOP + plotH - 16, true);
    }
}

/**
 * Up to DEMO_MAX_CHARTS chart figures in a container; a scene shows as many
 * as its frame has.
 */
export class ChartPanel {
    /**
     * @param {HTMLElement} root
     * @param {boolean} [mini]  only the first chart, drawn small
     */
    constructor(root, mini = false) {
        this.root = root;
        this.mini = mini;
        /** @type {ChartSlot[]} */
        this.slots = [];
        /** @type {import('./runtime.js').ChartInfo[]} */
        this.info = [];
        this.shown = -1;
    }

    /** @param {import('./runtime.js').ChartInfo[]} charts  the info's "charts" */
    attach(charts) {
        this.info = charts;
        this.slots = [];
        this.shown = -1;
        this.root.replaceChildren();
        this.root.hidden = true;
    }

    /** True when the demo describes any chart. */
    get any() {
        return this.info.length > 0;
    }

    /**
     * Draw the frame's charts. Call while the frame's data is valid.
     * @param {import('./abi.js').FrameView} frame
     */
    draw(frame) {
        let shown = 0;
        // A hidden canvas has no size to draw at: show the container first.
        if (frame.chartCount > 0 && this.root.hidden) this.root.hidden = false;
        for (let i = 0; i < frame.chartCount; i++) {
            const c = frame.charts[i];
            if (c.kind !== DEMO_CHART_LINE) continue;
            const text = this.info[c.info];
            if (!text || (this.mini && shown === 1)) continue;
            if (shown >= this.slots.length) {
                const slot = new ChartSlot(this.mini);
                this.slots.push(slot);
                this.root.append(slot.el);
            }
            const slot = this.slots[shown];
            slot.el.hidden = false;
            slot.label(text, c.info);
            shown++;
            slot.draw(c, frame.f32);
        }
        if (shown !== this.shown) {
            for (let i = shown; i < this.slots.length; i++) this.slots[i].el.hidden = true;
            this.root.dataset.count = String(shown);
            this.shown = shown;
        }
        if (this.root.hidden !== (shown === 0)) this.root.hidden = shown === 0;
    }
}
