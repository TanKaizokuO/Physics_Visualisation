/**
 * @file Every demo on the site, in picker order.
 *
 * tools/build_site.mjs copies web/ into dist/, puts a content hash in the name
 * of every script and module, and rewrites the references. It finds the module
 * paths below by their exact text, so keep each one a single plain string
 * literal: no template strings, no joining.
 *
 * Paths are relative to the page (index.html), not to this file; the runtime
 * resolves them against document.baseURI.
 */

/**
 * @typedef {object} DemoVariant
 * @property {string} id      file suffix and level name: low, medium, high
 * @property {string} label   shown on the quality control
 * @property {string} module  Emscripten ES module
 * @property {string} wasm    its WebAssembly file
 */

/**
 * @typedef {object} DemoEntry
 * @property {string} id      link name (#id), file name and results name
 * @property {string} title
 * @property {string} blurb   one line for the picker card
 * @property {string} poster  still image: card, loading still, fallback
 * @property {string} [module]
 * @property {string} [wasm]
 * @property {DemoVariant[]} [variants]  quality levels, slowest last
 * @property {{mouse: string, touch: string}} [defaultVariant]
 */

/** @type {readonly DemoEntry[]} */
export const DEMOS = Object.freeze([
    {
        id: 'water',
        title: 'Water',
        blurb: 'Smoothed-particle water you can push, pour and pen in with walls.',
        poster: 'posters/water.svg',
        // Spacing is fixed at compile time, so each level is its own file (WAT-1).
        variants: [
            { id: 'low', label: 'Low', module: 'demos/water-low.mjs', wasm: 'demos/water-low.wasm' },
            { id: 'medium', label: 'Medium', module: 'demos/water-medium.mjs', wasm: 'demos/water-medium.wasm' },
            { id: 'high', label: 'High', module: 'demos/water-high.mjs', wasm: 'demos/water-high.wasm' },
        ],
        // Medium with a mouse, Low on a touch screen (WAT-2).
        defaultVariant: { mouse: 'medium', touch: 'low' },
    },
    {
        id: 'circles',
        title: 'Circles',
        blurb: 'Thousands of colliding circles, ropes and motors from an impulse solver.',
        poster: 'posters/circles.svg',
        module: 'demos/circles.mjs',
        wasm: 'demos/circles.wasm',
    },
    {
        id: 'pendulum',
        title: 'Pendulums',
        blurb: 'Double pendulums that start together and drift into chaos.',
        poster: 'posters/pendulum.svg',
        module: 'demos/pendulum.mjs',
        wasm: 'demos/pendulum.wasm',
    },
    {
        id: 'ripple',
        title: 'Ripple tank',
        blurb: 'Waves on a grid that pass through slits and interfere.',
        poster: 'posters/ripple.svg',
        module: 'demos/ripple.mjs',
        wasm: 'demos/ripple.wasm',
    },
    {
        id: 'cloth',
        title: 'Tearing cloth',
        blurb: 'A hanging sheet to pull, cut and tear, solved with XPBD.',
        poster: 'posters/cloth.svg',
        module: 'demos/cloth.mjs',
        wasm: 'demos/cloth.wasm',
    },
    {
        id: 'optics',
        title: 'Optics',
        blurb: 'Exact ray tracing through glass; white light splits in a prism.',
        poster: 'posters/optics.svg',
        module: 'demos/optics.mjs',
        wasm: 'demos/optics.wasm',
    },
    {
        id: 'destruction',
        title: 'Destruction',
        blurb: 'Walls of bonded circles that crack and crumble under a wrecking ball.',
        poster: 'posters/destruction.svg',
        module: 'demos/destruction.mjs',
        wasm: 'demos/destruction.wasm',
    },
]);

/** The demo shown when the link names none. */
export const DEFAULT_DEMO = 'water';

/**
 * @param {string} id
 * @returns {DemoEntry | undefined}
 */
export function findDemo(id) {
    return DEMOS.find((d) => d.id === id);
}
