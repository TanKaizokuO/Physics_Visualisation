/**
 * @file Pointer input: mouse, touch and pen, straight to demo_pointer.
 *
 * Every event is passed on as it arrives, so a tap shorter than one frame is
 * never lost; the demo works out presses, drags and speed itself (IF-1).
 * Pointer capture keeps following a finger that slides off the canvas, and a
 * cancelled touch counts as a release (TCH-3).
 */
import { DEMO_BUTTON_NONE, DEMO_BUTTON_PRIMARY, DEMO_BUTTON_SECONDARY } from './abi.js';
import { fitView } from './viewport.js';

/** Pointer ids the demos track (DEMO_KIT_MAX_POINTERS in shared/demo_kit.h). */
export const MAX_POINTERS = 4;

/**
 * @typedef {object} InputHooks
 * @property {() => ArrayLike<number>} view  world rectangle currently shown
 * @property {() => void} [onPress]          any press (hides the hint)
 * @property {() => void} [onEvent]          after each event (redraw while paused)
 */

export class PointerInput {
    /**
     * @param {HTMLCanvasElement} canvas
     * @param {InputHooks} hooks
     */
    constructor(canvas, hooks) {
        this.canvas = canvas;
        this.hooks = hooks;
        /** @type {import('./runtime.js').Demo | null} */
        this.demo = null;
        /** Browser pointerId held in each demo pointer slot, or -1. */
        this.slots = new Int32Array(MAX_POINTERS).fill(-1);
        /** Last world position sent for each slot, for releases without one. */
        this.lastX = new Float32Array(MAX_POINTERS);
        this.lastY = new Float32Array(MAX_POINTERS);
        this.fit = { x: 0, y: 0, w: 0, h: 0, scale: 1 };
        this.world = { x: 0, y: 0 };

        this.onDown = this.onDown.bind(this);
        this.onMove = this.onMove.bind(this);
        this.onUp = this.onUp.bind(this);
        this.onContextMenu = (e) => e.preventDefault(); // right drag is a tool
        canvas.addEventListener('pointerdown', this.onDown);
        canvas.addEventListener('pointermove', this.onMove);
        canvas.addEventListener('pointerup', this.onUp);
        canvas.addEventListener('pointercancel', this.onUp);
        canvas.addEventListener('lostpointercapture', this.onUp);
        canvas.addEventListener('contextmenu', this.onContextMenu);
    }

    /** @param {import('./runtime.js').Demo | null} demo */
    attach(demo) {
        this.releaseAll();
        this.demo = demo;
    }

    /** Send a release for every held pointer, then forget them. */
    releaseAll() {
        for (let i = 0; i < MAX_POINTERS; i++) {
            if (this.slots[i] !== -1 && this.demo) {
                this.demo.pointer(i, this.lastX[i], this.lastY[i], DEMO_BUTTON_NONE);
            }
            this.slots[i] = -1;
        }
    }

    /** @private CSS pixels on the canvas -> world units, y up. */
    toWorld(e) {
        const view = this.hooks.view();
        const cw = this.canvas.clientWidth, ch = this.canvas.clientHeight;
        const f = fitView(view, cw, ch, this.fit);
        // offsetX/Y are relative to the canvas even while captured outside it.
        this.world.x = view[0] + (e.offsetX - f.x) / f.scale;
        this.world.y = view[3] - (e.offsetY - f.y) / f.scale;
        return this.world;
    }

    /** @private Slot already held by this pointer, or -1. */
    slotOf(pointerId) {
        for (let i = 0; i < MAX_POINTERS; i++) if (this.slots[i] === pointerId) return i;
        return -1;
    }

    /** @private The mouse is always 0; fingers and pens take the lowest free slot. */
    claim(e) {
        let i = this.slotOf(e.pointerId);
        if (i >= 0) return i;
        if (e.pointerType === 'mouse') i = 0;
        else for (i = 0; i < MAX_POINTERS && this.slots[i] !== -1; i++);
        if (i >= MAX_POINTERS) return -1;
        this.slots[i] = e.pointerId;
        return i;
    }

    /** @private */
    onDown(e) {
        if (!this.demo) return;
        const slot = this.claim(e);
        if (slot < 0) return; // a fifth finger: ignore it
        // Keep the events even when the finger leaves the canvas (TCH-3).
        try { this.canvas.setPointerCapture(e.pointerId); } catch { /* already gone */ }
        e.preventDefault(); // no text selection or focus change on drag
        this.send(slot, e, buttonsOf(e));
        if (this.hooks.onPress) this.hooks.onPress();
        if (this.hooks.onEvent) this.hooks.onEvent();
    }

    /** @private */
    onMove(e) {
        if (!this.demo) return;
        let slot = this.slotOf(e.pointerId);
        if (slot < 0) {
            // A mouse hovering with no button down still moves the tool cursor.
            if (e.pointerType !== 'mouse') return;
            slot = 0;
        }
        this.send(slot, e, buttonsOf(e));
        if (this.hooks.onEvent) this.hooks.onEvent();
    }

    /** @private Map the event to world units, remember it, pass it on. */
    send(slot, e, buttons) {
        const w = this.toWorld(e);
        this.lastX[slot] = w.x;
        this.lastY[slot] = w.y;
        this.demo.pointer(slot, w.x, w.y, buttons);
    }

    /** @private pointerup, pointercancel and lostpointercapture all release. */
    onUp(e) {
        const slot = this.slotOf(e.pointerId);
        if (slot < 0) return;
        this.slots[slot] = -1;
        if (!this.demo) return;
        if (e.type === 'pointerup') {
            this.send(slot, e, DEMO_BUTTON_NONE);
        } else {
            // A cancelled or lost pointer may carry no useful position:
            // release it where it was last seen.
            this.demo.pointer(slot, this.lastX[slot], this.lastY[slot], DEMO_BUTTON_NONE);
        }
        if (this.hooks.onEvent) this.hooks.onEvent();
    }

    /** Remove every listener. */
    destroy() {
        this.releaseAll();
        this.demo = null;
        const c = this.canvas;
        c.removeEventListener('pointerdown', this.onDown);
        c.removeEventListener('pointermove', this.onMove);
        c.removeEventListener('pointerup', this.onUp);
        c.removeEventListener('pointercancel', this.onUp);
        c.removeEventListener('lostpointercapture', this.onUp);
        c.removeEventListener('contextmenu', this.onContextMenu);
    }
}

/**
 * The event's buttons as the demo sees them: primary wins if several are down.
 * @param {PointerEvent} e
 */
function buttonsOf(e) {
    if (e.buttons & 1) return DEMO_BUTTON_PRIMARY;
    if (e.buttons & 2) return DEMO_BUTTON_SECONDARY;
    return DEMO_BUTTON_NONE;
}
