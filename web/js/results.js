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
        const check = checks.find((c) => c && c.headline === true);
        if (check) {
            return {
                check: {
                    name: String(check.name || ''),
                    measured: toNumber(check.measured),
                    reference: toNumber(check.reference),
                    error: toNumber(check.error),
                    tolerance: toNumber(check.tolerance),
                    unit: typeof check.unit === 'string' ? check.unit : '',
                    pass: check.pass === true,
                    headline: true,
                },
                build: typeof data.build === 'string' ? data.build : '',
                commit: typeof data.commit === 'string' ? data.commit : '',
                file,
            };
        }
    }
    return null;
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
