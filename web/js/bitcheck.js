/**
 * @file Hash metrics and the bit-for-bit badge.
 *
 * A demo can send an integer such as its state hash as metrics with the unit
 * "hash": 16-bit pieces, least significant first (shared/demo.h, "Hash
 * metrics"). The page joins them and shows them in hexadecimal.
 *
 * The circle engine repeats bit for bit, so its native test records the state
 * hash after a fixed number of steps of the first scene ("State hash after
 * 3,600 steps (high/low 32 bits)" in results/<demo>-native.json). When the
 * visitor's run starts the same way (first scene, default settings, seed 1)
 * and nothing touches it, this file compares the live hash with that record
 * at exactly that step, and says whether the browser got the same result.
 *
 * Nothing here knows a particular demo: any demo with hash metrics, a "Steps"
 * metric and such checks in its native results gets the badge.
 */
import { SEED } from './runtime.js';

/**
 * Runs of consecutive "hash" metrics; each run is one integer.
 * @typedef {object} HashGroup
 * @property {number} start  index of the least significant piece
 * @property {number} count  pieces of 16 bits
 * @property {string} name   label for the joined value
 */

/**
 * @param {{name: string, unit?: string}[]} metrics
 * @returns {HashGroup[]}
 */
export function hashGroups(metrics) {
    const groups = [];
    for (let i = 0; i < metrics.length; i++) {
        if (metrics[i].unit !== 'hash') continue;
        const start = i;
        while (i + 1 < metrics.length && metrics[i + 1].unit === 'hash') i++;
        const names = metrics.slice(start, i + 1).map((m) => m.name);
        groups.push({ start, count: i - start + 1, name: commonName(names) });
    }
    return groups;
}

/** What the pieces' names share ("Hash 0", "Hash 1" -> "Hash"), or "State hash". */
function commonName(names) {
    if (names.length === 1) return names[0] || 'State hash';
    let prefix = names[0] || '';
    for (const n of names) {
        let k = 0;
        while (k < prefix.length && k < n.length && prefix[k] === n[k]) k++;
        prefix = prefix.slice(0, k);
    }
    // "Hash 0" ... "Hash 3" share "Hash ", "Hash bits 0-15" ... "Hash bits ":
    // drop what is left of the piece markers.
    prefix = prefix.replace(/[^A-Za-z]+$/, '').replace(/\s+(bits?|parts?|pieces?|word)$/i, '').trim();
    return !prefix || /^hash$/i.test(prefix) ? 'State hash' : prefix;
}

/**
 * Join 16-bit pieces into one integer.
 * @param {ArrayLike<number>} metrics
 * @param {number} start
 * @param {number} count
 * @returns {bigint | null} null if a piece is not a whole number 0..65535
 */
export function joinHash(metrics, start, count) {
    let v = 0n;
    for (let k = count - 1; k >= 0; k--) {
        const p = metrics[start + k];
        if (!(Number.isInteger(p) && p >= 0 && p <= 0xffff)) return null;
        v = (v << 16n) | BigInt(p);
    }
    return v;
}

/**
 * Hexadecimal, four digits per piece, in groups of four for reading.
 * @param {bigint | null} v
 * @param {number} count  pieces
 * @param {string} [sep]  between groups
 */
export function hashHex(v, count, sep = '\u2009') {
    if (v === null) return '—';
    const digits = v.toString(16).padStart(4 * count, '0');
    const parts = [];
    for (let i = 0; i < digits.length; i += 4) parts.push(digits.slice(i, i + 4));
    return parts.join(sep);
}

/**
 * The reference from the native results: the step count and the hash after
 * it, joined from the "high 32 bits" and "low 32 bits" checks.
 * @typedef {object} HashReference
 * @property {number} steps
 * @property {bigint} hash
 * @property {string} commit
 * @property {boolean} pass   the native run repeated itself
 */

const HIGH_RE = /^State hash after ([\d,]+) steps \(high 32 bits\)$/i;
const LOW_RE = /^State hash after ([\d,]+) steps \(low 32 bits\)$/i;

/**
 * @param {string} demoId
 * @param {AbortSignal} signal
 * @returns {Promise<HashReference | null>}
 */
export async function loadHashReference(demoId, signal) {
    let data;
    try {
        const res = await fetch(new URL(`results/${demoId}-native.json`, document.baseURI),
            { signal, cache: 'no-cache' });
        if (!res.ok) return null;
        data = await res.json();
    } catch (err) {
        if (err && err.name === 'AbortError') throw err;
        return null;
    }
    const checks = data && Array.isArray(data.checks) ? data.checks : [];
    let hi = null, lo = null;
    for (const c of checks) {
        if (!c || typeof c.name !== 'string') continue;
        const mh = c.name.match(HIGH_RE);
        const ml = c.name.match(LOW_RE);
        if (mh) hi = { steps: Number(mh[1].replace(/,/g, '')), v: c.measured, pass: c.pass === true };
        if (ml) lo = { steps: Number(ml[1].replace(/,/g, '')), v: c.measured, pass: c.pass === true };
    }
    const word = (x) => x && Number.isInteger(x.v) && x.v >= 0 && x.v <= 0xffffffff;
    if (!word(hi) || !word(lo) || hi.steps !== lo.steps || !(hi.steps > 0)) return null;
    return {
        steps: hi.steps,
        hash: (BigInt(hi.v) << 32n) | BigInt(lo.v),
        commit: typeof data.commit === 'string' ? data.commit : '',
        pass: hi.pass && lo.pass,
    };
}

/**
 * @typedef {'off'|'loading'|'idle'|'counting'|'match'|'mismatch'|'missed'} CheckState
 *   off: this demo has no check; idle: the run is not a clean default start
 */

/**
 * The bit-for-bit check for one demo at a time.
 *
 * Call `attach` when a demo opens, `started` after every demo_init, `touched`
 * whenever the visitor (or autoplay) changes the run, `frame` every tick and
 * `cap` before every advance.
 */
export class BitCheck {
    /** @param {(check: BitCheck) => void} onChange  the state or progress changed */
    constructor(onChange) {
        this.onChange = onChange;
        /** @type {CheckState} */
        this.state = 'off';
        /** @type {import('./runtime.js').Demo | null} */
        this.demo = null;
        /** @type {HashGroup | null} */
        this.group = null;
        this.stepsIndex = -1;
        /** @type {HashReference | null} */
        this.ref = null;
        /** @type {bigint | null} the live hash at the target step */
        this.got = null;
        this.steps = 0;
        this.simTime = 0;
        /** Why the run does not count, for the idle message. */
        this.reason = '';
        /** @type {AbortController | null} */
        this.abort = null;
        this.cleanStart = false;
    }

    /**
     * @param {import('./runtime.js').Demo | null} demo
     * @param {string} demoId  results file name
     */
    attach(demo, demoId) {
        if (this.abort) this.abort.abort();
        this.abort = null;
        this.demo = demo;
        this.ref = null;
        this.got = null;
        this.state = 'off';
        this.group = null;
        this.stepsIndex = -1;
        if (demo) {
            const groups = hashGroups(demo.info.metrics);
            this.stepsIndex = demo.info.metrics.findIndex((m) => /^steps$/i.test(m.name.trim()));
            // The native results record a 64-bit hash: four pieces.
            this.group = groups.find((g) => g.count === 4) || null;
        }
        if (!demo || !this.group || this.stepsIndex < 0) {
            this.onChange(this);
            return;
        }
        this.state = 'loading';
        const ac = new AbortController();
        this.abort = ac;
        loadHashReference(demoId, ac.signal).then((ref) => {
            if (ac.signal.aborted || this.demo !== demo) return;
            this.ref = ref && ref.pass ? ref : null;
            this.state = this.ref ? 'idle' : 'off';
            // The page may have started the run before the file arrived.
            if (this.ref && this.cleanStart) {
                if (this.steps < this.ref.steps) this.state = 'counting';
                else this.reason = 'The run passed the check point before the native result arrived.';
            }
            this.onChange(this);
        }).catch(() => {
            if (ac.signal.aborted || this.demo !== demo) return;
            this.state = 'off';
            this.onChange(this);
        });
        this.onChange(this);
    }

    /** True while the run is a clean start that has not reached the check point. */
    get counting() {
        return this.state === 'counting';
    }

    /** True while the page should hold off anything that would touch the run. */
    get pending() {
        return this.state === 'counting' || (this.state === 'loading' && this.cleanStart);
    }

    /**
     * After every demo_init: does this run start exactly as the native test's?
     * First scene, seed 1, every setting at its default (Inside view toggles
     * only change the picture, so they may be on).
     */
    started() {
        const demo = this.demo;
        this.got = null;
        this.steps = 0;
        this.simTime = 0;
        this.cleanStart = false;
        if (!demo || this.state === 'off') return;
        let reason = '';
        if (demo.scene !== demo.firstScene) reason = 'It runs in the first scene.';
        else if ((demo.seed >>> 0) !== SEED) reason = 'It runs with the standard seed.';
        else {
            for (const p of demo.info.params) {
                if (p.overlay) continue;
                const v = demo.getParam(p.id);
                if (v !== Math.fround(p.default)) {
                    reason = `It runs with every setting at its default; ${p.name} is not.`;
                    break;
                }
            }
        }
        this.cleanStart = reason === '';
        this.reason = reason;
        if (this.state === 'loading') return; // decided when the file arrives
        this.state = this.cleanStart ? 'counting' : 'idle';
        this.onChange(this);
    }

    /**
     * Look at the settings again once the module has answered: a worker
     * in web/js/remote.js reports the values a scene set itself only after
     * started() ran. It can only end a clean start, never make one, so a
     * touch in between still counts.
     */
    confirm() {
        const demo = this.demo;
        if (!this.cleanStart || !demo) return;
        const p = demo.info.params.find((q) => !q.overlay && demo.getParam(q.id) !== Math.fround(q.default));
        if (!p) return;
        this.cleanStart = false;
        this.reason = `It runs with every setting at its default; ${p.name} is not.`;
        if (this.state === 'counting') {
            this.state = 'idle';
            this.onChange(this);
        }
    }

    /** The visitor or autoplay changed the run: it no longer matches the test. */
    touched() {
        if (!this.cleanStart) return;
        this.cleanStart = false;
        this.reason = 'Touching the simulation or changing a setting changes the result.';
        if (this.state === 'counting') {
            this.state = 'idle';
            this.onChange(this);
        }
    }

    /**
     * The most time the next advance may simulate, so the run stops on the
     * exact step instead of jumping past it. An advance takes whole steps from
     * its leftover (under one step) plus the time given: with a little less
     * than (left - 1) steps of time it cannot reach the check point, and with
     * the last step left, half a step takes exactly that one. Far from the
     * point the cap is longer than any advance, so it changes nothing.
     * @returns {number} seconds, or Infinity for no limit
     */
    cap() {
        if (this.state !== 'counting' || !this.ref) return Infinity;
        const left = this.ref.steps - this.steps;
        if (left <= 0) return Infinity;
        const dt = this.steps > 0 && this.simTime > 0 ? this.simTime / this.steps : 1 / 60;
        return left <= 1 ? 0.5 * dt : 0.95 * (left - 1) * dt;
    }

    /** @param {import('./abi.js').FrameView} frame */
    frame(frame) {
        if (this.state !== 'counting' || !this.ref || !this.group) {
            if (this.cleanStart && this.stepsIndex >= 0 && this.stepsIndex < frame.metricCount) {
                this.steps = frame.metrics[this.stepsIndex];
                this.simTime = frame.simTime;
            }
            return;
        }
        if (this.stepsIndex >= frame.metricCount) return;
        const steps = frame.metrics[this.stepsIndex];
        this.steps = steps;
        this.simTime = frame.simTime;
        const target = this.ref.steps;
        if (steps < target) return;
        this.got = joinHash(frame.metrics, this.group.start, this.group.count);
        if (steps === target) {
            this.state = this.got !== null && this.got === this.ref.hash ? 'match' : 'mismatch';
        } else {
            // Past the point (a slow step or the Step key). The circles demo
            // holds the hash of step 3,600 after it, so equal still proves it;
            // a demo that does not hold it cannot be judged, so no mismatch.
            this.state = this.got !== null && this.got === this.ref.hash ? 'match' : 'missed';
        }
        this.cleanStart = false;
        this.onChange(this);
    }
}
