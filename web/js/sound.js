/**
 * @file Optional impact sounds (WebAudio), off by default.
 *
 * Driven by a metric named "Impacts", if the demo has one: a running count of
 * hard contacts since demo_init. The page plays the increase since the last
 * frame as short filtered-noise clicks, louder for more at once. A metric
 * whose unit is "/s" is read as a rate instead. Demos without the metric get
 * no sound button.
 *
 * The audio context is made on the first click of the button (browsers allow
 * audio only after a gesture) and suspended whenever sound is off or the page
 * is hidden. Where the browser supports it, the audio session is "ambient",
 * so the phone's silent switch mutes it too.
 */

/** Clicks started in one frame at most, and per second at most. */
const MAX_PER_FRAME = 3;
const MAX_PER_SECOND = 30;

/**
 * @param {{name: string, unit?: string}[]} metrics
 * @returns {{index: number, rate: boolean} | null}
 */
export function impactMetric(metrics) {
    const index = metrics.findIndex((m) => /^impacts?$/i.test(m.name.trim()));
    if (index < 0) return null;
    return { index, rate: /\/\s*s$/.test(metrics[index].unit || '') };
}

export class ImpactSound {
    constructor() {
        /** @type {AudioContext | null} */
        this.ctx = null;
        /** @type {AudioBuffer | null} */
        this.noise = null;
        /** @type {GainNode | null} */
        this.master = null;
        this.enabled = false;
        /** @type {{index: number, rate: boolean} | null} */
        this.metric = null;
        this.prev = NaN;
        this.owed = 0;
        this.lastNow = 0;
        this.windowStart = 0;
        this.windowCount = 0;
        document.addEventListener('visibilitychange', () => this.sync());
    }

    /** @param {import('./runtime.js').DemoInfo | null} info */
    attach(info) {
        this.metric = info ? impactMetric(info.metrics) : null;
        this.prev = NaN;
        this.owed = 0;
    }

    /** The demo has something to sound. */
    get available() {
        return this.metric !== null;
    }

    /** A new scene: the count starts again. */
    restart() {
        this.prev = NaN;
        this.owed = 0;
    }

    /**
     * Turn sound on or off. Call from a click, so the context may start.
     * @param {boolean} on
     */
    setEnabled(on) {
        this.enabled = on;
        if (on && !this.ctx) this.create();
        this.prev = NaN;
        this.sync();
    }

    /** @private */
    create() {
        const AC = window.AudioContext || /** @type {any} */ (window).webkitAudioContext;
        if (!AC) return;
        // Obey the phone's silent switch where the browser lets the page say so (Safari 17+).
        const session = /** @type {any} */ (navigator).audioSession;
        if (session) {
            try { session.type = 'ambient'; } catch { /* not supported */ }
        }
        const ctx = new AC();
        const len = Math.round(ctx.sampleRate * 0.12);
        const buf = ctx.createBuffer(1, len, ctx.sampleRate);
        const data = buf.getChannelData(0);
        let seed = 0x2545f491;
        for (let i = 0; i < len; i++) {
            // A fixed pseudo-random sequence: the same click every visit.
            seed ^= seed << 13; seed ^= seed >>> 17; seed ^= seed << 5;
            data[i] = ((seed >>> 0) / 4294967296) * 2 - 1;
        }
        const master = ctx.createGain();
        master.gain.value = 0.5;
        master.connect(ctx.destination);
        this.ctx = ctx;
        this.noise = buf;
        this.master = master;
    }

    /** @private Run the context only while sound is wanted and the page is seen. */
    sync() {
        const ctx = this.ctx;
        if (!ctx) return;
        const want = this.enabled && !document.hidden;
        if (want && ctx.state === 'suspended') ctx.resume().catch(() => {});
        else if (!want && ctx.state === 'running') ctx.suspend().catch(() => {});
    }

    /**
     * Every tick: sound the impacts since the last one.
     * @param {import('./abi.js').FrameView} frame
     * @param {number} now
     * @param {boolean} running
     */
    frame(frame, now, running) {
        const m = this.metric;
        if (!m || m.index >= frame.metricCount) return;
        const v = frame.metrics[m.index];
        const dt = Math.min(0.1, Math.max(0, (now - this.lastNow) / 1000));
        this.lastNow = now;
        if (!Number.isFinite(v)) return;
        let count;
        if (m.rate) {
            count = running ? v * dt : 0;
        } else {
            // A smaller count means the scene started again.
            count = Number.isNaN(this.prev) || v < this.prev ? 0 : v - this.prev;
            this.prev = v;
        }
        if (!this.enabled || !running || !this.ctx || this.ctx.state !== 'running') {
            this.owed = 0;
            return;
        }
        this.owed += count;
        if (this.owed < 1) return;
        const n = Math.floor(this.owed);
        this.owed -= n;
        if (now - this.windowStart > 1000) {
            this.windowStart = now;
            this.windowCount = 0;
        }
        // Many impacts at once sound as a few louder clicks, never as a roar.
        const clicks = Math.min(MAX_PER_FRAME, n, MAX_PER_SECOND - this.windowCount);
        if (clicks <= 0) return;
        this.windowCount += clicks;
        const loud = Math.min(1, 0.25 + 0.2 * Math.log2(1 + n / clicks));
        for (let i = 0; i < clicks; i++) this.click(loud, i * 0.011 + Math.random() * 0.008);
    }

    /** @private One short click: noise through a band-pass filter, fast decay. */
    click(loud, delay) {
        const ctx = this.ctx;
        if (!ctx || !this.noise || !this.master) return;
        const t = ctx.currentTime + delay;
        const src = ctx.createBufferSource();
        src.buffer = this.noise;
        const filter = ctx.createBiquadFilter();
        filter.type = 'bandpass';
        filter.frequency.value = 500 + Math.random() * 1800;
        filter.Q.value = 2.5;
        const gain = ctx.createGain();
        gain.gain.setValueAtTime(0.0001, t);
        gain.gain.exponentialRampToValueAtTime(loud, t + 0.002);
        gain.gain.exponentialRampToValueAtTime(0.0001, t + 0.07);
        src.connect(filter);
        filter.connect(gain);
        gain.connect(this.master);
        src.start(t, Math.random() * 0.04, 0.08);
        src.stop(t + 0.09);
    }
}
