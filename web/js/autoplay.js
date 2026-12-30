/**
 * @file Idle autoplay: while nobody touches the page, play the demo's
 * "autoplay" pointer keyframes (shared/demo.h) through demo_pointer, with a
 * ghost hand over the canvas showing where the pretend finger is.
 *
 * It starts shortly after a demo first draws and again after IDLE_MS without
 * input; any real input stops it at once and releases its pointer first, so
 * the visitor's own press is never mixed with the ghost's. It never runs
 * under prefers-reduced-motion (the page checks that through `allowed`).
 *
 * Keys are world units. If they do not fit the rectangle on screen but do fit
 * the info's default world (the circles' small world on a phone shows a
 * scaled-down copy of the same scene), they are scaled into the rectangle on
 * screen; if they fit neither, autoplay does not play.
 */
import { DEMO_BUTTON_NONE } from './abi.js';
import { fitView } from './viewport.js';

/** Quiet time after the last real input before autoplay starts again. */
export const IDLE_MS = 8000;
/** Delay after a demo first draws, so the visitor sees the scene settle first. */
const FIRST_MS = 1200;
/** A gap longer than this between ticks (pause, hidden tab) does not count as playing time. */
const GAP_MS = 250;

export class Autoplay {
    /**
     * @param {object} opts
     * @param {HTMLElement} opts.ghost        the hand, positioned over the canvas
     * @param {HTMLCanvasElement} opts.canvas
     * @param {() => ArrayLike<number>} opts.view  world rectangle on screen
     * @param {() => boolean} opts.allowed    may it play now (scene, tool, motion ...)
     * @param {() => void} [opts.onPress]     the ghost pressed (it changes the run)
     */
    constructor(opts) {
        this.opts = opts;
        /** @type {import('./runtime.js').Demo | null} */
        this.demo = null;
        /** @type {import('./runtime.js').AutoplayInfo | null} */
        this.script = null;
        this.playing = false;
        this.start = 0;
        this.lastTick = 0;
        /** Time of the last real input; autoplay waits IDLE_MS after it. */
        this.lastInput = 0;
        this.buttons = DEMO_BUTTON_NONE;
        this.x = 0;
        this.y = 0;
        this.fit = { x: 0, y: 0, w: 0, h: 0, scale: 1 };
        this.shown = false;
        /** Key position -> world: x' = ax + bx * x, y' = ay + by * y. */
        this.map = { ax: 0, bx: 1, ay: 0, by: 1 };
    }

    /**
     * @private Choose how keys map onto the world on screen; false if they
     * fit neither it nor the default world.
     */
    mapKeys() {
        const keys = this.script ? this.script.keys : [];
        const view = this.opts.view();
        const inside = (r) => keys.every((k) => k.x >= r[0] && k.x <= r[2] && k.y >= r[1] && k.y <= r[3]);
        if (inside(view)) {
            this.map = { ax: 0, bx: 1, ay: 0, by: 1 };
            return true;
        }
        const w = this.demo ? this.demo.info.world : null;
        if (!w || !inside([w.x0, w.y0, w.x1, w.y1])) return false;
        const bx = (view[2] - view[0]) / (w.x1 - w.x0);
        const by = (view[3] - view[1]) / (w.y1 - w.y0);
        this.map = { ax: view[0] - w.x0 * bx, bx, ay: view[1] - w.y0 * by, by };
        return true;
    }

    /**
     * Follow a newly opened demo (or none).
     * @param {import('./runtime.js').Demo | null} demo
     */
    attach(demo) {
        this.stop();
        this.demo = demo;
        this.script = demo ? demo.info.autoplay : null;
        // First load counts as idle: play FIRST_MS after the demo starts.
        this.lastInput = performance.now() - IDLE_MS + FIRST_MS;
    }

    /** Real input from the visitor: stop now, wait IDLE_MS before playing again. */
    input() {
        this.lastInput = performance.now();
        if (this.playing) this.stop();
    }

    /** Stop playing and let go of the pointer. */
    stop() {
        if (this.playing && this.demo && this.buttons !== DEMO_BUTTON_NONE) {
            this.demo.pointer(0, this.x, this.y, DEMO_BUTTON_NONE);
        }
        this.playing = false;
        this.buttons = DEMO_BUTTON_NONE;
        this.showGhost(false, false);
    }

    /**
     * Called before every advance while the demo runs.
     * @param {number} now  rAF time stamp
     */
    tick(now) {
        const demo = this.demo, script = this.script;
        if (!demo || !script) return;
        if (!this.playing) {
            if (now - this.lastInput < IDLE_MS || !this.opts.allowed()) return;
            if (!this.mapKeys()) {
                // Nothing sensible to play in this view; look again after a while.
                this.lastInput = now;
                return;
            }
            this.playing = true;
            this.start = now;
            this.lastTick = now;
            this.buttons = DEMO_BUTTON_NONE;
        } else if (!this.opts.allowed()) {
            this.stop();
            return;
        }
        // Time spent paused is not playing time.
        if (now - this.lastTick > GAP_MS) this.start += now - this.lastTick;
        this.lastTick = now;

        let t = (now - this.start) / 1000;
        if (t >= script.loop_s) {
            // The loop ends with the pointer let go; then it starts again.
            if (this.buttons !== DEMO_BUTTON_NONE) demo.pointer(0, this.x, this.y, DEMO_BUTTON_NONE);
            this.buttons = DEMO_BUTTON_NONE;
            this.start = now;
            t = 0;
        }
        const keys = script.keys;
        const m = this.map;
        let x, y, b;
        if (t < keys[0].t) {
            x = keys[0].x; y = keys[0].y; b = DEMO_BUTTON_NONE;
        } else {
            let i = 0;
            while (i + 1 < keys.length && keys[i + 1].t <= t) i++;
            const a = keys[i], c = keys[i + 1];
            // The buttons exactly as the key says: 2 is the right button
            // (the optics autoplay turns the prism with it).
            b = a.b;
            // A slow frame may land well after the press key: press exactly
            // where the key says (on the thing to grab), then move on.
            if (b !== this.buttons && b !== DEMO_BUTTON_NONE) {
                if (this.buttons === DEMO_BUTTON_NONE && this.opts.onPress) this.opts.onPress();
                if (this.buttons !== DEMO_BUTTON_NONE) demo.pointer(0, this.x, this.y, DEMO_BUTTON_NONE);
                this.buttons = b;
                demo.pointer(0, m.ax + m.bx * a.x, m.ay + m.by * a.y, b);
            }
            if (c && c.t > a.t) {
                const f = (t - a.t) / (c.t - a.t);
                x = a.x + (c.x - a.x) * f;
                y = a.y + (c.y - a.y) * f;
            } else {
                x = a.x; y = a.y;
            }
        }
        x = m.ax + m.bx * x;
        y = m.ay + m.by * y;
        this.x = x;
        this.y = y;
        this.buttons = b;
        demo.pointer(0, x, y, b);
        this.place(x, y, b !== DEMO_BUTTON_NONE);
    }

    /** @private Put the hand over world point (x, y). */
    place(x, y, pressed) {
        const view = this.opts.view();
        const canvas = this.opts.canvas;
        const f = fitView(view, canvas.clientWidth, canvas.clientHeight, this.fit);
        const px = f.x + (x - view[0]) * f.scale;
        const py = f.y + (view[3] - y) * f.scale;
        // CSSOM writes are allowed by the CSP; inline style attributes are not.
        this.opts.ghost.style.transform = `translate3d(${px.toFixed(1)}px, ${py.toFixed(1)}px, 0)`;
        this.showGhost(true, pressed);
    }

    /** @private */
    showGhost(on, pressed) {
        const g = this.opts.ghost;
        if (on !== this.shown) {
            this.shown = on;
            g.classList.toggle('is-on', on);
        }
        g.classList.toggle('is-pressed', on && pressed);
    }
}
