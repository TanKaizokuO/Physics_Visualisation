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
 * gy = -g cos a; both worlds have x to the right and y up the screen).
 *
 * Many sensors fire only when the reading changes (Chrome's DevTools override
 * fires once per change), so smoothing cannot run per event: each event sets
 * a target, and the angle eases towards it on animation frames, by real time,
 * until it gets there.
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
 *
 * DeviceOrientation angles are intrinsic Z-X'-Y'' rotations taking the
 * device's axes (x right, y up the screen, z out of it, in its natural
 * orientation) to the earth's (z up): R = Rz(alpha) Rx(beta) Ry(gamma).
 * Gravity, (0, 0, -1) on the earth, is R^T (0, 0, -1) on the device, minus
 * R's third row: (cos beta sin gamma, -sin beta, -cos beta cos gamma). Alpha
 * (the compass) drops out. Held upright (beta 90) that is straight down the
 * screen; right edge lowered (gamma > 0) turns it towards +x.
 * The screen's angle (screen.orientation.angle, or iOS's window.orientation)
 * is how far the device is turned counter-clockwise from its natural
 * orientation, the content turned back to stay upright: at 90 (top edge to
 * the left) the device's +x points up the screen and its +y to the left, so
 * screen x = -device y and screen y = device x. The same angle serves both
 * demos: their gravity parameters share the convention above.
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
        /** Angle passed on last, degrees; NaN before the first reading. */
        this.angle = NaN;
        /** The latest reading's angle, which `angle` eases towards. */
        this.target = NaN;
        this.timer = 0;
        this.heard = false;
        /** Animation frame of the easing, and the time it last moved. */
        this.raf = 0;
        this.last = 0;
        this.handler = (e) => this.onEvent(e);
        this.tick = (now) => this.ease(now);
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
        this.target = NaN;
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
        cancelAnimationFrame(this.raf);
        this.raf = 0;
        window.removeEventListener('deviceorientation', this.handler);
    }

    /** @private @param {DeviceOrientationEvent} e */
    onEvent(e) {
        if (!this.on || e.beta === null || e.gamma === null) return;
        this.heard = true;
        const g = gravityAngle(e.beta, e.gamma, screenAngle());
        if (!(g.inPlane >= MIN_IN_PLANE) || !Number.isFinite(g.angle)) return;
        this.target = g.angle;
        if (Number.isNaN(this.angle)) {
            // The first reading: no jump to smooth yet.
            this.angle = g.angle;
            this.onAngle(this.angle);
            return;
        }
        if (!this.raf) {
            this.last = performance.now();
            this.raf = requestAnimationFrame(this.tick);
        }
    }

    /** @private Move the angle towards the target, by the real time passed. @param {number} now */
    ease(now) {
        this.raf = 0;
        if (!this.on) return;
        // The short way round, so 179 -> -179 does not swing through 0.
        let d = this.target - this.angle;
        d -= 360 * Math.round(d / 360);
        // A frame's timestamp can be a little older than the event that asked for it.
        const dt = Math.max(0, (now - this.last) / 1000);
        this.last = Math.max(this.last, now);
        if (Math.abs(d) < 0.05) {
            this.angle = this.target;
        } else {
            this.angle += d * (1 - Math.exp(-dt / SMOOTH_S));
            this.angle -= 360 * Math.round(this.angle / 360);
            this.raf = requestAnimationFrame(this.tick);
        }
        this.onAngle(this.angle);
    }
}
