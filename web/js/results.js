/**
 * @file The measured headline result of a demo (SPEC 12.2).
 *
 * Each demo's physics test writes results/<demo>[-<variant>]-<build>.json
 * (shared/results.h). The page reads the check marked "headline": true, so no
 * accuracy number on the site is ever typed by hand.
 *
 * File shape:
 *   { "demo": "pendulum", "build": "wasm", "commit": "abc1234",
 *     "checks": [ { "name", "measured", "reference", "error", "tolerance",
 *                   "unit", "pass", "headline" }, ... ] }
 */

/**
 * @typedef {object} Check
 * @property {string} name
 * @property {number|null} measured
 * @property {number|null} reference
 * @property {number|null} error
 * @property {number|null} tolerance
 * @property {string} unit
 * @property {boolean} pass
 * @property {boolean} headline
 */

/**
 * @typedef {object} Headline
 * @property {Check} check
 * @property {string} build   "wasm" or "native"
 * @property {string} commit
 * @property {string} file    which results file it came from
 * @property {{total: number, passed: number}} checks  every check in that file
 * @property {Check[]} list  those checks, in the file's order
 */

/**
 * Files to try, best first: the WebAssembly build (what the visitor runs),
 * then the native build. A variant demo only ever shows its own level's
 * result (WAT-10), never another level's.
 * @param {string} demoId
 * @param {string} [variantId]
 * @returns {string[]}
 */
export function resultFiles(demoId, variantId) {
    const base = variantId ? `${demoId}-${variantId}` : demoId;
    return [`results/${base}-wasm.json`, `results/${base}-native.json`];
}

/**
 * Load the headline check, or null if no file has one ("Not measured yet").
 * @param {string} demoId
 * @param {string} [variantId]
 * @param {AbortSignal} [signal]
 * @returns {Promise<Headline|null>}
 */
export async function loadHeadline(demoId, variantId, signal) {
    for (const file of resultFiles(demoId, variantId)) {
        let data;
        try {
            // no-cache: results change with every test run and are not hashed.
            const res = await fetch(new URL(file, document.baseURI), { signal, cache: 'no-cache' });
            if (!res.ok) continue;
            data = await res.json();
        } catch (err) {
            if (err && err.name === 'AbortError') throw err;
            continue; // missing or malformed: try the next file
        }
        const checks = data && Array.isArray(data.checks) ? data.checks : [];
        const list = checks.filter(Boolean).map(toCheck);
        const check = list.find((c) => c.headline);
        if (check) {
            return {
                check,
                build: typeof data.build === 'string' ? data.build : '',
                commit: typeof data.commit === 'string' ? data.commit : '',
                file,
                checks: { total: list.length, passed: list.filter((c) => c.pass).length },
                list,
            };
        }
    }
    return null;
}

/** A check as the page uses it, whatever the file left out. @returns {Check} */
function toCheck(c) {
    return {
        name: String(c.name || ''),
        measured: toNumber(c.measured),
        reference: toNumber(c.reference),
        error: toNumber(c.error),
        tolerance: toNumber(c.tolerance),
        unit: typeof c.unit === 'string' ? c.unit : '',
        pass: c.pass === true,
        headline: c.headline === true,
    };
}

/** @param {unknown} v @returns {number|null} */
function toNumber(v) {
    return typeof v === 'number' && Number.isFinite(v) ? v : null;
}

/**
 * A number from a results file, to four significant figures. Pass or fail is
 * always shown from the file's own "pass" field, never worked out from these
 * rounded values.
 * @param {number|null} v
 * @returns {string}
 */
export function formatMeasured(v) {
    if (v === null || !Number.isFinite(v)) return '—';
    if (v === 0) return '0';
    const a = Math.abs(v);
    if (a >= 1e-3 && a < 1e6) return String(Number(v.toPrecision(4)));
    return v.toExponential(2);
}

/** Three significant figures; small values as a power of ten. */
function short(v) {
    if (v === 0) return '0';
    if (Math.abs(v) >= 1e-3) return String(Number(v.toPrecision(3)));
    const [m, e] = v.toExponential(1).split('e');
    const sup = String(Number(e)).replace(/[-0-9]/g, (c) => (c === '-' ? '⁻' : '⁰¹²³⁴⁵⁶⁷⁸⁹'[c]));
    return `${m}×10${sup}`;
}

/** @param {number} v @param {string} unit */
function withUnit(v, unit) {
    if (unit === '%') return `${short(v)}%`;
    if (unit === 'deg') return `${short(v)}°`;
    return unit ? `${short(v)} ${unit}` : short(v);
}

/**
 * The error and its limit, as short text. A check's error is either in the
 * check's own unit (it is then the gap between measured and reference) or a
 * share of the reference, which is shown in percent (shared/results.h).
 * @param {Check} c
 * @returns {{value: string, limit: string}}
 */
export function headlineText(c) {
    if (c.error === null || c.tolerance === null) return { value: '—', limit: '—' };
    const gap = c.measured !== null && c.reference !== null ? Math.abs(c.measured - c.reference) : NaN;
    const absolute = c.unit === '%' ||
        (c.unit !== 'relative' && Math.abs(gap - Math.abs(c.error)) <= 1e-6 * Math.max(gap, 1e-12));
    const show = (v) => (absolute ? withUnit(Math.abs(v), c.unit) : `${short(100 * Math.abs(v))}%`);
    return { value: show(c.error), limit: show(c.tolerance) };
}
