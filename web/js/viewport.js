/**
 * @file Letterboxing: how a world rectangle (y up) sits inside the canvas.
 *
 * The renderer and the pointer code both use fitView, so a finger lands on
 * exactly the world point that is drawn under it.
 */

/**
 * @typedef {object} Fit
 * @property {number} x      left edge of the world area, from the canvas's left
 * @property {number} y      top edge of the world area, from the canvas's top
 * @property {number} w      width of the world area
 * @property {number} h      height of the world area
 * @property {number} scale  canvas units per world unit
 */

/**
 * Fit a world rectangle into a w x h area, keeping its aspect ratio, centred.
 * @param {ArrayLike<number>} view  x0, y0, x1, y1
 * @param {number} w
 * @param {number} h
 * @param {Fit} out  filled in and returned, so callers can reuse one object
 * @returns {Fit}
 */
export function fitView(view, w, h, out) {
    const vw = view[2] - view[0];
    const vh = view[3] - view[1];
    if (!(vw > 0 && vh > 0 && w > 0 && h > 0)) {
        out.x = 0; out.y = 0; out.w = w; out.h = h; out.scale = 1;
        return out;
    }
    const s = Math.min(w / vw, h / vh);
    out.scale = s;
    out.w = vw * s;
    out.h = vh * s;
    out.x = (w - out.w) * 0.5;
    out.y = (h - out.h) * 0.5;
    return out;
}

/**
 * True if a view rectangle is usable: finite, with positive width and height.
 * @param {ArrayLike<number>} v
 */
export function isValidView(v) {
    return Number.isFinite(v[0]) && Number.isFinite(v[1]) && Number.isFinite(v[2]) &&
        Number.isFinite(v[3]) && v[2] > v[0] && v[3] > v[1];
}

/** Widest drawing buffer on a phone (DRW-5): the water shader reads its
 * texture 25 times per pixel, which is heavy on a high-density screen. */
export const PHONE_MAX_WIDTH = 1280;
/** Highest device pixel ratio used anywhere; more costs fill rate for little gain. */
export const MAX_DPR = 2;

/**
 * Drawing-buffer size for a canvas shown at cssW x cssH CSS pixels.
 * @param {number} cssW
 * @param {number} cssH
 * @param {number} dpr     window.devicePixelRatio
 * @param {boolean} phone  touch-primary device
 * @returns {{width: number, height: number}}
 */
export function bufferSize(cssW, cssH, dpr, phone) {
    let ratio = Math.min(dpr > 0 ? dpr : 1, MAX_DPR);
    if (phone && cssW * ratio > PHONE_MAX_WIDTH) ratio = PHONE_MAX_WIDTH / cssW;
    return {
        width: Math.max(1, Math.round(cssW * ratio)),
        height: Math.max(1, Math.round(cssH * ratio)),
    };
}
