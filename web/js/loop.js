/**
 * @file The frame loop (SPEC 4.3 and 4.4).
 *
 * Each animation frame: advance the demo by the real time elapsed, capped at
 * 1/30 s (TIME-2), within a wall-time budget; read its frame; draw it unless
 * it is marked unchanged. Pausing stops requesting frames altogether, so a
 * hidden or scrolled-away demo costs nothing, and resuming restarts the clock
 * so simulated time does not jump (WEB-5).
 */

/** Longest real time passed to one demo_advance (TIME-2). */
export const MAX_ELAPSED = 1 / 30;
/** Wall time a demo may spend per frame; the rest of a 16.7 ms frame draws. */
export const BUDGET_MS = 10;
/** What one press of "." simulates while paused. */
export const STEP_SECONDS = 1 / 60;
/** How often the readouts update. Writing the DOM every frame is wasted work. */
const STATS_INTERVAL_MS = 250;

/**
 * Speed = simulated time / real time, averaged over windows of one second
 * (TIME-5). Real time is the true wall time, not the capped time passed to the
 * demo, so a slow frame rate shows up as a slow speed.
 */
export class SpeedMeter {
    constructor() {
        this.reset();
    }

    reset() {
        this.sim = 0;
        this.wall = 0;
        /** Speed over the last full window; NaN until one has finished. */
        this.value = NaN;
        /** Windows finished since the last reset. */
        this.windows = 0;
    }

    /**
     * @param {number} sim   simulated seconds this frame
     * @param {number} wall  real seconds this frame
     * @returns {boolean} true when a window just finished and `value` changed
     */
    add(sim, wall) {
        this.sim += sim;
        this.wall += wall;
        if (this.wall < 1) return false;
        this.value = this.sim / this.wall;
        this.sim = 0;
        this.wall = 0;
        this.windows++;
        return true;
    }
}

/**
 * @typedef {object} LoopHooks
 * @property {(frame: import('./abi.js').FrameView) => boolean} draw
 *   draw a frame; return false if nothing was drawn (no context)
 * @property {(frame: import('./abi.js').FrameView, speed: number) => void} stats
 *   refresh the readouts (a few times a second)
 * @property {(speed: number) => void} [window]
 *   called each time a one-second speed window finishes, with its speed
 * @property {(now: number) => void} [before]
 *   called before each advance while running (autoplay moves its pointer here)
 * @property {() => number} [cap]
 *   the most simulated time the next advance may take, in seconds; lets the
 *   page land on an exact step (the bit-for-bit check)
 * @property {(frame: import('./abi.js').FrameView, now: number, running: boolean) => void} [after]
 *   called every tick after the frame is read and drawn, while its data is
 *   still valid (charts, the bit-for-bit check, sound)
 */

export class FrameLoop {
    /** @param {LoopHooks} hooks */
    constructor(hooks) {
        this.hooks = hooks;
        /** @type {import('./runtime.js').Demo | null} */
        this.demo = null;
        /** Why the loop is paused: 'user', 'hidden', 'offscreen', 'motion', 'loading' ... */
        this.reasons = new Set();
        this.meter = new SpeedMeter();
        this.raf = 0;
        this.last = 0;
        this.lastStats = 0;
        this.forceDraw = true;
        /** Set after the first frame is drawn for the attached demo. */
        this.drawnOnce = false;
        /** Called once, after the first frame of each attached demo is drawn. */
        this.onFirstDraw = null;
        this.tick = this.tick.bind(this);
    }

    /** True while the simulation is advancing. */
    get running() {
        return this.demo !== null && this.reasons.size === 0;
    }

    /**
     * Start driving a demo. It must already be initialised.
     * @param {import('./runtime.js').Demo} demo
     */
    attach(demo) {
        this.detach();
        this.demo = demo;
        this.drawnOnce = false;
        this.restartClock();
        this.forceDraw = true;
        this.schedule();
    }

    /** Stop driving the current demo and drop the reference to it. */
    detach() {
        if (this.raf) cancelAnimationFrame(this.raf);
        this.raf = 0;
        this.demo = null;
    }

    /** @param {string} reason */
    pause(reason) {
        const was = this.running;
        this.reasons.add(reason);
        // A draw asked for in the same moment (the live proof scrolling into
        // view as the stage scrolls out) still happens: the pending tick then
        // draws once without advancing.
        if (was && this.raf && !this.forceDraw) {
            cancelAnimationFrame(this.raf);
            this.raf = 0;
        }
    }

    /** @param {string} reason */
    resume(reason) {
        if (!this.reasons.delete(reason)) return;
        if (this.running) {
            // Start counting from now, so the paused time is never simulated.
            this.restartClock();
            this.schedule();
        }
    }

    /** @param {string} reason */
    isPausedBy(reason) {
        return this.reasons.has(reason);
    }

    /** The scene was reloaded: drop the speed history and draw at once. */
    restartClock() {
        this.last = performance.now();
        this.meter.reset();
        this.forceDraw = true;
    }

    /** Ask for one draw even if the frame says nothing changed (resize, restore, look). */
    requestDraw() {
        this.forceDraw = true;
        this.schedule();
    }

    /** Advance one fixed step while paused (the "." key). */
    step() {
        if (!this.demo || this.running) return;
        let want = STEP_SECONDS;
        if (this.hooks.cap) {
            const cap = this.hooks.cap();
            if (cap >= 0 && cap < want) want = cap;
        }
        this.demo.advance(want, BUDGET_MS);
        this.requestDraw();
    }

    /** @private */
    schedule() {
        if (!this.raf && this.demo) this.raf = requestAnimationFrame(this.tick);
    }

    /** @private @param {number} now */
    tick(now) {
        this.raf = 0;
        const demo = this.demo;
        if (!demo) return;

        if (this.running) {
            // The rAF timestamp can be a little older than the resume time.
            const wall = Math.max(0, (now - this.last) / 1000) || 0;
            this.last = now;
            if (this.hooks.before) {
                this.hooks.before(now);
                // The hook may switch demo (autoplay never does, but be safe).
                if (this.demo !== demo) return;
            }
            let want = Math.min(wall, MAX_ELAPSED);
            if (this.hooks.cap) {
                const cap = this.hooks.cap();
                if (cap >= 0 && cap < want) want = cap;
            }
            const sim = demo.advance(want, BUDGET_MS);
            if (this.meter.add(sim, wall) && this.hooks.window) {
                this.hooks.window(this.meter.value);
                // The hook may switch quality level, which detaches and disposes
                // this demo: then it must not be read or drawn again.
                if (this.demo !== demo) return;
            }
            // Keep going; scheduled before drawing so a slow draw cannot skip a vsync.
            this.schedule();
        }

        // The frame's data is valid only until the next call into the demo,
        // so read and draw back to back.
        const frame = demo.frame();
        if (frame.changed || this.forceDraw) {
            if (this.hooks.draw(frame)) {
                this.forceDraw = false;
                if (!this.drawnOnce) {
                    this.drawnOnce = true;
                    if (this.onFirstDraw) this.onFirstDraw();
                }
            }
        }
        if (this.hooks.after) this.hooks.after(frame, now, this.running);
        if (now - this.lastStats >= STATS_INTERVAL_MS || !this.running) {
            this.lastStats = now;
            this.hooks.stats(frame, this.meter.value);
        }
    }
}
