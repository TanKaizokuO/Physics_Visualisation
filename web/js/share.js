/**
 * @file Share links: the demo, its scene, seed, quality level and changed
 * settings in the location hash, as in
 *
 *   #water?scene=1&p2=12&p3=0.1
 *   #circles?seed=7&p4=0.8
 *   #water?v=high
 *
 * `scene` is the scene id, `seed` the seed for demo_init, `v` the quality
 * level of a demo that has several, and `p<id>` a parameter value. Only what
 * differs from a fresh start is written, so links stay short.
 */

/**
 * @typedef {object} LinkState
 * @property {number | null} scene
 * @property {number | null} seed
 * @property {string | null} variant
 * @property {Map<number, number>} params
 */

/**
 * Split a location hash into the demo id and the settings after "?".
 * @param {string} hash  location.hash
 * @returns {{id: string, link: LinkState | null}}  link is null when there is no "?"
 */
export function parseHash(hash) {
    let s = hash.replace(/^#/, '');
    const q = s.indexOf('?');
    let id = q >= 0 ? s.slice(0, q) : s;
    try { id = decodeURIComponent(id); } catch { /* keep it as typed */ }
    id = id.toLowerCase();
    if (q < 0) return { id, link: null };
    const query = new URLSearchParams(s.slice(q + 1));
    /** @type {LinkState} */
    const link = { scene: null, seed: null, variant: null, params: new Map() };
    for (const [key, raw] of query) {
        const v = Number(raw);
        if (key === 'scene' && Number.isInteger(v)) link.scene = v;
        else if (key === 'seed' && Number.isInteger(v) && v >= 0 && v <= 0xffffffff) link.seed = v;
        else if (key === 'v' && /^[a-z0-9-]{1,24}$/i.test(raw)) link.variant = raw.toLowerCase();
        else {
            const m = key.match(/^p(\d{1,3})$/);
            if (m && raw.trim() !== '' && Number.isFinite(v)) link.params.set(Number(m[1]), v);
        }
    }
    return { id, link };
}

/** A value as short as it can be while the demo reads back the same float. */
function short(v) {
    if (Number.isInteger(v)) return String(v);
    for (let p = 1; p <= 9; p++) {
        const s = Number(v.toPrecision(p));
        if (Math.fround(s) === Math.fround(v)) return String(s);
    }
    return String(v);
}

/**
 * The share link for a running demo.
 * @param {import('./runtime.js').Demo} demo
 * @param {string} id          the demo's link name
 * @param {{variant?: string | null, defaultVariant?: string | null}} [opts]
 *   variant shown, and the level the page would pick by itself
 * @returns {string} a full URL
 */
export function shareUrl(demo, id, opts = {}) {
    const parts = [];
    if (demo.scene !== demo.firstScene) parts.push(`scene=${demo.scene}`);
    if ((demo.seed >>> 0) !== 1) parts.push(`seed=${demo.seed >>> 0}`);
    if (opts.variant && opts.variant !== opts.defaultVariant) parts.push(`v=${encodeURIComponent(opts.variant)}`);
    for (const p of demo.info.params) {
        const v = demo.getParam(p.id);
        if (!Number.isFinite(v)) continue;
        // A parameter with a touch-screen default is written whenever it
        // differs from either default, so the link means the same on a
        // laptop and on a phone.
        const touch = typeof p.touch === 'number' && v !== Math.fround(p.touch);
        if (v !== Math.fround(p.default) || touch) parts.push(`p${p.id}=${short(v)}`);
    }
    const url = new URL(location.href);
    url.hash = parts.length ? `${id}?${parts.join('&')}` : id;
    return url.href;
}

/**
 * Copy text to the clipboard; false if the browser would not.
 * @param {string} text
 * @returns {Promise<boolean>}
 */
export async function copyText(text) {
    try {
        if (navigator.clipboard && window.isSecureContext) {
            await navigator.clipboard.writeText(text);
            return true;
        }
    } catch {
        /* fall through to the old way */
    }
    const area = document.createElement('textarea');
    area.value = text;
    area.setAttribute('readonly', '');
    area.className = 'copy-buffer';
    document.body.append(area);
    area.select();
    let ok = false;
    try {
        ok = document.execCommand('copy');
    } catch {
        ok = false;
    }
    area.remove();
    return ok;
}
