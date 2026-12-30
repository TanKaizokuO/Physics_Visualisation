/**
 * @file The frame loop (SPEC 4.3 and 4.4).
 *
 * Each animation frame: advance the demo by the real time elapsed, capped at
 * 1/30 s (TIME-2), within a wall-time budget; read its frame; draw it unless
 * it is marked unchanged. Pausing stops requesting frames altogether, so a
 * hidden or scrolled-away demo costs nothing, and resuming restarts the clock
 * so simulated time does not jump (WEB-5).
 *
 * A demo whose module runs in a worker (RemoteDemo, web/js/remote.js) is
 * driven the same way with messages: each tick takes the frame the worker
 * sent, asks for the next one with the real time elapsed, then draws, so the
 * worker computes while this thread draws. One request is out at a time.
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
 * @property {(frame: import('./abi.js').FrameView) => void} [peek]
 *   called with each new frame before the next advance is asked for, so the
 *   cap hook can follow it (the bit-for-bit check counts steps here)
 * @property {(frame: import('./abi.js').FrameView, now: number, running: boolean) => void} [after]
 *   called every tick after the frame is read and drawn, while its data is
 *   still valid (charts, sound)
 * @property {(err: unknown) => void} [fail]
 *   the demo's module failed (a trap); the loop has already let go of it
 */

export class FrameLoop {
    /** @param {LoopHooks} hooks */
    constructor(hooks) {
        this.hooks = hooks;
        /** @type {import('./runtime.js').Demo | import('./remote.js').RemoteDemo | null} */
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
        /** Presses of "." not yet sent to a worker demo. */
        this.stepsWanted = 0;
        this.tick = this.tick.bind(this);
    }

    /** True while the simulation is advancing. */
    get running() {
        return this.demo !== null && this.reasons.size === 0;
    }

    /**
     * Start driving a demo. It must already be initialised.
     * @param {import('./runtime.js').Demo | import('./remote.js').RemoteDemo} demo
     */
    attach(demo) {
        this.detach();
        this.demo = demo;
        this.drawnOnce = false;
        this.stepsWanted = 0;
        // A worker's frame may arrive while the loop is paused: draw it then.
        if (demo.remote) demo.onResult = () => { if (this.demo === demo) this.schedule(); };
        this.restartClock();
        this.forceDraw = true;
        this.schedule();
    }

    /** Stop driving the current demo and drop the reference to it. */
    detach() {
        if (this.raf) cancelAnimationFrame(this.raf);
        this.raf = 0;
        if (this.demo && this.demo.remote) this.demo.onResult = null;
        this.demo = null;
    }

    /** @param {string} reason */
    pause(reason) {
        const was = this.running;
        this.reasons.add(reason);
        // A draw asked for in the same moment (the live proof scrolling into
        // view as the stage scrolls out) still happens: the pending tick then
        // draws once without advancing. So does a frame a worker already sent,
        // so the picture shows the state the demo stopped in.
        const sent = this.demo !== null && this.demo.remote && this.demo.pending !== null;
        if (was && this.raf && !this.forceDraw && !sent) {
            cancelAnimationFrame(this.raf);
            this.raf = 0;
        }
    }

    /** @param {string} reason */
    resume(reason) {
        if (!this.reasons.delete(reason)) return;
        if (this.running) {
            // Start counting from now, so the paused time is never simulated.
            this.stepsWanted = 0;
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
        const demo = this.demo;
        if (!demo || this.running) return;
        if (demo.remote) {
            // Sent by the next tick, after any frame still on its way.
            this.stepsWanted++;
            this.schedule();
            return;
        }
        try {
            // No budget (0): the budget keeps real time, and a step the
            // visitor asked for must never be dropped on a slow device.
            demo.advance(this.want(STEP_SECONDS), 0);
        } catch (err) {
            this.fault(demo, err);
            return;
        }
        this.requestDraw();
    }

    /** @private */
    schedule() {
        if (!this.raf && this.demo) this.raf = requestAnimationFrame(this.tick);
    }

    /** @private The time asked for, lowered by the cap hook. @param {number} seconds */
    want(seconds) {
        if (this.hooks.cap) {
            const cap = this.hooks.cap();
            if (cap >= 0 && cap < seconds) return cap;
        }
        return seconds;
    }

    /** @private @param {number} now */
    tick(now) {
        this.raf = 0;
        const demo = this.demo;
        if (!demo) return;
        if (demo.remote) this.tickRemote(demo, now);
        else this.tickLocal(demo, now);
    }

    /**
     * @private The module runs on this thread: advance, read and draw.
     * @param {import('./runtime.js').Demo} demo
     * @param {number} now
     */
    tickLocal(demo, now) {
        if (this.running) {
            // The rAF timestamp can be a little older than the resume time.
            const wall = Math.max(0, (now - this.last) / 1000) || 0;
            this.last = now;
            if (this.hooks.before) {
                this.hooks.before(now);
                // The hook may switch demo (autoplay never does, but be safe).
                if (this.demo !== demo) return;
            }
            let sim;
            try {
                sim = demo.advance(this.want(Math.min(wall, MAX_ELAPSED)), BUDGET_MS);
            } catch (err) {
                this.fault(demo, err);
                return;
            }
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
        let frame;
        try {
            frame = demo.frame();
        } catch (err) {
            this.fault(demo, err);
            return;
        }
        if (this.hooks.peek) this.hooks.peek(frame);
        this.show(frame, now, false);
    }

    /**
     * @private The module runs in a worker. Take the frame it sent, ask for
     * the next one, then draw the one taken: the worker computes while this
     * thread draws. The next request goes out only after the peek hook has
     * seen the frame before it, so the cap hook always knows the step count.
     * @param {import('./remote.js').RemoteDemo} demo
     * @param {number} now
     */
    tickRemote(demo, now) {
        const res = demo.take();
        if (res) {
            if (res.metered && this.meter.add(res.sim, res.wall) && this.hooks.window) {
                this.hooks.window(this.meter.value);
                if (this.demo !== demo) return;
            }
            if (this.hooks.peek) this.hooks.peek(res.frame);
        }
        if (!demo.busy) {
            if (this.running) {
                // Real time since the last request: a frame the worker was
                // late with is not lost, only capped (TIME-2).
                const wall = Math.max(0, (now - this.last) / 1000) || 0;
                this.last = now;
                if (this.hooks.before) {
                    this.hooks.before(now);
                    if (this.demo !== demo) return;
                }
                demo.request(true, this.want(Math.min(wall, MAX_ELAPSED)), BUDGET_MS, wall, true, false);
            } else if (this.stepsWanted > 0) {
                this.stepsWanted--;
                demo.request(true, this.want(STEP_SECONDS), 0, 0, false, true); // no budget, as in step()
            } else if (demo.dirty || (this.forceDraw && !demo.hasFrame)) {
                // Paused: show what a drag or a setting did, without advancing.
                demo.request(false, 0, 0, 0, false, true);
            }
        }
        if (res) {
            this.show(res.frame, now, res.force);
        } else if (this.forceDraw && !demo.busy) {
            // Nothing is on its way: draw the last frame again (resize, restore, look).
            const last = demo.lastFrame();
            if (last) this.show(last, now, true);
        }
        if (this.running) this.schedule();
    }

    /**
     * @private Draw a frame if it changed or a draw was asked for, then call
     * the after and stats hooks.
     * @param {import('./abi.js').FrameView} frame
     * @param {number} now
     * @param {boolean} force
     */
    show(frame, now, force) {
        if (frame.changed || this.forceDraw || force) {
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

    /**
     * @private The module trapped: let go of it and tell the page.
     * @param {object} demo
     * @param {unknown} err
     */
    fault(demo, err) {
        if (this.demo !== demo) return;
        this.detach();
        if (this.hooks.fail) this.hooks.fail(err);
        else throw err;
    }
}
