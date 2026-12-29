/**
 * @file The page's half of the C interface in shared/demo.h.
 *
 * KEEP IN STEP WITH shared/demo.h. Every constant and byte offset below
 * mirrors that header. Changing either file means bumping DEMO_ABI and
 * updating every demo, native/viewer.c and this file in the same change.
 *
 * Layouts (wasm32, little endian, 4-byte fields):
 *   DemoFrame, 480 bytes:  changed 0, layer_count 4, metric_count 8,
 *                          sim_time 12, view[4] 16..31, metrics[8] 32..63,
 *                          layers[8] from 64, 52 bytes each.
 *   DemoLayer, 52 bytes:   kind 0, count 4, width 8, height 12, palette 16,
 *                          flags 20, data 24 (pointer), x0 28, y0 32, x1 36,
 *                          y1 40, vmin 44, vmax 48.
 */

/** Interface version this page understands. demo_abi() must return it. */
export const DEMO_ABI = 1;

export const DEMO_MAX_LAYERS = 8;
export const DEMO_MAX_METRICS = 8;

/* Layer kinds. */
export const DEMO_POINTS = 1;    // per item: x, y, radius, angle, value, style
export const DEMO_LINES = 2;     // per item: x0, y0, x1, y1, width, value, style
export const DEMO_FIELD = 3;     // width*height floats, row-major, row 0 at the bottom
export const DEMO_TRIANGLES = 4; // per item: 3 corners of (x, y, value, style)

export const DEMO_POINT_FLOATS = 6;
export const DEMO_LINE_FLOATS = 7;
export const DEMO_TRI_FLOATS = 12;

/* Palettes: how `value` (0..1) becomes a colour. */
export const DEMO_PAL_SPEED = 0;
export const DEMO_PAL_HEAT = 1;
export const DEMO_PAL_DIVERGE = 2;
export const DEMO_PAL_SPECTRUM = 3;
export const DEMO_PAL_MATERIAL = 4;
export const DEMO_PAL_STRESS = 5;
export const DEMO_PAL_MONO = 6;

/* Styles: the `style` float, read as an integer. */
export const DEMO_STYLE_NORMAL = 0;
export const DEMO_STYLE_SELECTED = 1;
export const DEMO_STYLE_STATIC = 2;
export const DEMO_STYLE_GHOST = 3;
export const DEMO_STYLE_DASHED = 4;

/* Layer flags. */
export const DEMO_FLAG_WATER = 1 << 0;
export const DEMO_FLAG_SOLID = 1 << 1;
export const DEMO_FLAG_ADDITIVE = 1 << 2;
export const DEMO_FLAG_SMOOTH = 1 << 3;
export const DEMO_FLAG_RING = 1 << 4;
export const DEMO_FLAG_MASK = 1 << 5;
export const DEMO_FLAG_SHADED = 1 << 6;

/* Pointer buttons. */
export const DEMO_BUTTON_NONE = 0;
export const DEMO_BUTTON_PRIMARY = 1;
export const DEMO_BUTTON_SECONDARY = 2;

/* Byte sizes, checked by _Static_assert in demo.h for wasm32. */
export const FRAME_BYTES = 480;
export const LAYER_BYTES = 52;
export const FRAME_LAYERS_OFFSET = 64;

/* The same offsets as 32-bit word indices, which is how the views read them.
 * Frame: */
const F_CHANGED = 0;       // byte 0
const F_LAYER_COUNT = 1;   // byte 4
const F_METRIC_COUNT = 2;  // byte 8
const F_SIM_TIME = 3;      // byte 12
const F_VIEW = 4;          // bytes 16..31
const F_METRICS = 8;       // bytes 32..63
const F_LAYERS = FRAME_LAYERS_OFFSET >> 2; // 16
const LAYER_WORDS = LAYER_BYTES >> 2;      // 13
/* Layer: */
const L_KIND = 0;    // byte 0
const L_COUNT = 1;   // byte 4
const L_WIDTH = 2;   // byte 8
const L_HEIGHT = 3;  // byte 12
const L_PALETTE = 4; // byte 16
const L_FLAGS = 5;   // byte 20
const L_DATA = 6;    // byte 24
const L_X0 = 7;      // byte 28
const L_Y0 = 8;      // byte 32
const L_X1 = 9;      // byte 36
const L_Y1 = 10;     // byte 40
const L_VMIN = 11;   // byte 44
const L_VMAX = 12;   // byte 48

/**
 * One layer as the page sees it. `offset` is the index of the layer's first
 * float in the shared Float32Array view, so the renderer can upload straight
 * from wasm memory without copying (bufferSubData with srcOffset).
 * @typedef {object} LayerView
 * @property {number} kind     DEMO_POINTS ...; 0 = unused
 * @property {number} count    items; for a field, width * height
 * @property {number} width    field only
 * @property {number} height   field only
 * @property {number} palette  DEMO_PAL_*
 * @property {number} flags    DEMO_FLAG_*
 * @property {number} offset   float index of the data in `f32`
 * @property {number} floats   number of floats in the data
 * @property {number} x0
 * @property {number} y0
 * @property {number} x1
 * @property {number} y1
 * @property {number} vmin
 * @property {number} vmax
 */

/**
 * @typedef {object} FrameView
 * @property {boolean} changed
 * @property {number} layerCount
 * @property {number} metricCount
 * @property {number} simTime
 * @property {Float32Array} view     x0, y0, x1, y1 (a reused 4-float array)
 * @property {Float32Array} metrics  DEMO_MAX_METRICS floats (reused)
 * @property {LayerView[]} layers    DEMO_MAX_LAYERS objects (reused)
 * @property {Float32Array} f32      the whole wasm memory as floats
 */

/** Floats per item for each kind; fields are one float per cell. */
function floatsPerItem(kind) {
    switch (kind) {
    case DEMO_POINTS: return DEMO_POINT_FLOATS;
    case DEMO_LINES: return DEMO_LINE_FLOATS;
    case DEMO_TRIANGLES: return DEMO_TRI_FLOATS;
    case DEMO_FIELD: return 1;
    default: return 0;
    }
}

/**
 * Reads DemoFrame structs out of one module's memory.
 *
 * Memory never grows (MEM-1), so the typed-array views are made once here and
 * stay valid for the life of the module. read() fills preallocated objects and
 * allocates nothing, so the frame loop makes no garbage.
 */
export class FrameReader {
    /**
     * @param {ArrayBuffer} buffer  the module's memory (module.HEAPU8.buffer)
     */
    constructor(buffer) {
        this.f32 = new Float32Array(buffer);
        this.i32 = new Int32Array(buffer);
        /** @type {FrameView} */
        this.frame = {
            changed: true,
            layerCount: 0,
            metricCount: 0,
            simTime: 0,
            view: new Float32Array(4),
            metrics: new Float32Array(DEMO_MAX_METRICS),
            layers: [],
            f32: this.f32,
        };
        for (let i = 0; i < DEMO_MAX_LAYERS; i++) {
            this.frame.layers.push({
                kind: 0, count: 0, width: 0, height: 0, palette: 0, flags: 0,
                offset: 0, floats: 0, x0: 0, y0: 0, x1: 0, y1: 0, vmin: 0, vmax: 1,
            });
        }
    }

    /**
     * Decode the frame at byte address `ptr` (the value demo_frame returned).
     * The data the layers point at stays valid only until the next call into
     * the demo, so draw before calling anything else.
     * @param {number} ptr
     * @returns {FrameView}
     */
    read(ptr) {
        const i32 = this.i32, f32 = this.f32, fr = this.frame;
        const b = (ptr >>> 0) >>> 2;
        fr.changed = i32[b + F_CHANGED] !== 0;
        fr.layerCount = clampInt(i32[b + F_LAYER_COUNT], 0, DEMO_MAX_LAYERS);
        fr.metricCount = clampInt(i32[b + F_METRIC_COUNT], 0, DEMO_MAX_METRICS);
        fr.simTime = f32[b + F_SIM_TIME];
        for (let k = 0; k < 4; k++) fr.view[k] = f32[b + F_VIEW + k];
        for (let k = 0; k < DEMO_MAX_METRICS; k++) fr.metrics[k] = f32[b + F_METRICS + k];

        const limit = f32.length;
        for (let i = 0; i < DEMO_MAX_LAYERS; i++) {
            const L = fr.layers[i];
            const l = b + F_LAYERS + i * LAYER_WORDS;
            if (i >= fr.layerCount) { L.kind = 0; L.count = 0; L.floats = 0; continue; }
            L.kind = i32[l + L_KIND];
            L.count = Math.max(0, i32[l + L_COUNT]);
            L.width = Math.max(0, i32[l + L_WIDTH]);
            L.height = Math.max(0, i32[l + L_HEIGHT]);
            L.palette = i32[l + L_PALETTE];
            L.flags = i32[l + L_FLAGS];
            // A wasm32 pointer is unsigned; >>> 0 keeps addresses above 2 GB right.
            L.offset = (i32[l + L_DATA] >>> 0) >>> 2;
            L.x0 = f32[l + L_X0];
            L.y0 = f32[l + L_Y0];
            L.x1 = f32[l + L_X1];
            L.y1 = f32[l + L_Y1];
            L.vmin = f32[l + L_VMIN];
            L.vmax = f32[l + L_VMAX];
            if (L.kind === DEMO_FIELD) L.count = L.width * L.height;
            L.floats = L.count * floatsPerItem(L.kind);
            // A bad pointer or count must not make the renderer read past the
            // end of memory: treat such a layer as empty.
            if (L.floats === 0 || L.offset === 0 || L.offset + L.floats > limit) {
                L.count = 0;
                L.floats = 0;
            }
        }
        return fr;
    }
}

function clampInt(v, lo, hi) {
    return v < lo ? lo : v > hi ? hi : v;
}
