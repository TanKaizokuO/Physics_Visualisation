/**
 * @file Tilt to pour: on a phone or tablet, the device's tilt sets the
 * direction of gravity (DeviceOrientation).
 *
 * Off by default. iOS asks for permission, which it only allows from a tap,
 * so enable() must be called from the toggle's click handler.
 *
 * The angle follows the demos' convention for gravity parameters ("Gravity
 * tilt" of the water, "Gravity direction" of the circles): 0 is straight
 * down the screen, positive turns gravity towards +x (gx = g sin a,
 * gy = -g cos a).
 */

/** Below this share of g in the screen's plane (phone lying flat), keep the last angle. */
const MIN_IN_PLANE = 0.2;
/** Smoothing time constant, seconds: sensors are noisy, and some fire only on change. */
const SMOOTH_S = 0.08;
/** No event within this time after enabling: the device has no usable sensor. */
const SILENCE_MS = 2000;

const RAD = Math.PI / 180;

/** True where tilt can work at all: a touch screen with the orientation API. */
export function tiltPossible() {
    return typeof window.DeviceOrientationEvent === 'function' && matchMedia('(pointer: coarse)').matches;
}

/**
 * Gravity's direction in the screen's plane, as an angle from straight down,
 * from the device's orientation and the screen's rotation.
 * @param {number} beta   degrees, front-back tilt
 * @param {number} gamma  degrees, left-right tilt
 * @param {number} screenAngle  degrees the screen is turned from the device's natural orientation
 * @returns {{angle: number, inPlane: number}} angle in degrees, inPlane as a share of g
 */
export function gravityAngle(beta, gamma, screenAngle) {
    const b = beta * RAD, c = gamma * RAD;
    // Gravity in device axes (x right, y up the screen): R^T * (0, 0, -1).
    const dx = Math.cos(b) * Math.sin(c);
    const dy = -Math.sin(b);
    // Into screen axes: rotate by the screen's angle.
    const a = screenAngle * RAD;
    const sx = dx * Math.cos(a) - dy * Math.sin(a);
    const sy = dx * Math.sin(a) + dy * Math.cos(a);
    return { angle: Math.atan2(sx, -sy) / RAD, inPlane: Math.hypot(sx, sy) };
}

function screenAngle() {
    const o = screen.orientation;
    if (o && typeof o.angle === 'number') return o.angle;
    const w = /** @type {any} */ (window).orientation;
    return typeof w === 'number' ? w : 0;
}

export class Tilt {
    /**
     * @param {(angle: number) => void} onAngle  smoothed angle in degrees
     * @param {(why: string) => void} onFail     the sensor never answered
     */
    constructor(onAngle, onFail) {
        this.onAngle = onAngle;
        this.onFail = onFail;
        this.on = false;
        this.angle = NaN;
        this.timer = 0;
        this.heard = false;
        this.last = 0;
        this.handler = (e) => this.onEvent(e);
    }

    /**
     * Ask for permission where needed and start listening. Call from a click.
     * @returns {Promise<'ok'|'denied'|'unsupported'>}
     */
    async enable() {
        if (!tiltPossible()) return 'unsupported';
        const DOE = /** @type {any} */ (window.DeviceOrientationEvent);
        if (typeof DOE.requestPermission === 'function') {
            let answer = 'denied';
            try {
                answer = await DOE.requestPermission();
            } catch {
                answer = 'denied';
            }
            if (answer !== 'granted') return 'denied';
        }
        this.on = true;
        this.angle = NaN;
        this.heard = false;
        window.addEventListener('deviceorientation', this.handler);
        clearTimeout(this.timer);
        this.timer = window.setTimeout(() => {
            if (this.on && !this.heard) {
                this.disable();
                this.onFail('This device did not report its tilt.');
            }
        }, SILENCE_MS);
        return 'ok';
    }

    disable() {
        this.on = false;
        clearTimeout(this.timer);
        window.removeEventListener('deviceorientation', this.handler);
    }

    /** @private @param {DeviceOrientationEvent} e */
    onEvent(e) {
        if (!this.on || e.beta === null || e.gamma === null) return;
        this.heard = true;
        const g = gravityAngle(e.beta, e.gamma, screenAngle());
        if (!(g.inPlane >= MIN_IN_PLANE) || !Number.isFinite(g.angle)) return;
        const now = performance.now();
        const dt = Math.max(0, (now - this.last) / 1000);
        this.last = now;
        if (Number.isNaN(this.angle)) this.angle = g.angle;
        else {
            // The short way round, so 179 -> -179 does not swing through 0.
            let d = g.angle - this.angle;
            d -= 360 * Math.round(d / 360);
            this.angle += d * (1 - Math.exp(-dt / SMOOTH_S));
            this.angle -= 360 * Math.round(this.angle / 360);
        }
        this.onAngle(this.angle);
    }
}
