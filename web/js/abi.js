/**
 * @file The page's half of the C interface in shared/demo.h.
 *
 * KEEP IN STEP WITH shared/demo.h. Every constant and byte offset below
 * mirrors that header. Changing either file means bumping DEMO_ABI and
 * updating every demo, native/viewer.c and this file in the same change.
 *
 * Layouts (wasm32, little endian, 4-byte fields):
 *   DemoFrame, 692 bytes:  changed 0, layer_count 4, metric_count 8,
 *                          sim_time 12, view[4] 16..31, metrics[16] 32..95,
 *                          layers[8] 96..511, 52 bytes each,
 *                          chart_count 512, charts[4] 516..691, 44 bytes each.
 *   DemoLayer, 52 bytes:   kind 0, count 4, width 8, height 12, palette 16,
 *                          flags 20, data 24 (pointer), x0 28, y0 32, x1 36,
 *                          y1 40, vmin 44, vmax 48.
 *   DemoChart, 44 bytes:   kind 0, info 4, series_count 8, x0 12, y0 16,
 *                          x1 20, y1 24, series[2] from 28, 8 bytes each.
 *   DemoSeries, 8 bytes:   count 0 (points), data 4 (pointer to x, y, x, y ...).
 */

/** Interface version this page understands. demo_abi() must return it. */
export const DEMO_ABI = 2;

export const DEMO_MAX_LAYERS = 8;
export const DEMO_MAX_METRICS = 16;
export const DEMO_MAX_CHARTS = 4;
export const DEMO_MAX_SERIES = 2;
export const DEMO_MAX_CHART_POINTS = 4096;

/* Chart kinds. */
export const DEMO_CHART_LINE = 1; // points joined in order; series 1 drawn dashed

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
export const FRAME_BYTES = 692;
export const LAYER_BYTES = 52;
export const FRAME_LAYERS_OFFSET = 96;
export const FRAME_CHART_COUNT_OFFSET = 512;
export const FRAME_CHARTS_OFFSET = 516;
export const CHART_BYTES = 44;
export const SERIES_BYTES = 8;

/* The same offsets as 32-bit word indices, which is how the views read them
 * (exported for web/js/worker.js, which copies frames out of wasm memory).
 * Frame: */
export const FRAME_WORDS = FRAME_BYTES >> 2; // 173
const F_CHANGED = 0;       // byte 0
const F_LAYER_COUNT = 1;   // byte 4
const F_METRIC_COUNT = 2;  // byte 8
const F_SIM_TIME = 3;      // byte 12
const F_VIEW = 4;          // bytes 16..31
const F_METRICS = 8;       // bytes 32..95
const F_LAYERS = FRAME_LAYERS_OFFSET >> 2; // 24
const LAYER_WORDS = LAYER_BYTES >> 2;      // 13
const F_CHART_COUNT = FRAME_CHART_COUNT_OFFSET >> 2; // 128
const F_CHARTS = FRAME_CHARTS_OFFSET >> 2;           // 129
const CHART_WORDS = CHART_BYTES >> 2;                // 11
const SERIES_WORDS = SERIES_BYTES >> 2;              // 2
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
/* Chart: */
const C_KIND = 0;         // byte 0
const C_INFO = 1;         // byte 4
const C_SERIES_COUNT = 2; // byte 8
const C_X0 = 3;           // byte 12
const C_Y0 = 4;           // byte 16
const C_X1 = 5;           // byte 20
const C_Y1 = 6;           // byte 24
const C_SERIES = 7;       // bytes 28..43
/* Series: */
const S_COUNT = 0;        // byte 0
const S_DATA = 1;         // byte 4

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
 * One series of a chart. Point i is (f32[offset + 2*i], f32[offset + 2*i + 1]).
 * @typedef {object} SeriesView
 * @property {number} count   points; 0 if empty or the pointer is bad
 * @property {number} offset  float index of the first x in `f32`
 */

/**
 * One chart. Title, axis labels and series names are in the demo's info:
 * info.charts[chart.info] (format in shared/demo.h).
 * @typedef {object} ChartView
 * @property {number} kind         DEMO_CHART_LINE; 0 = unused
 * @property {number} info         index into the info's "charts"
 * @property {number} seriesCount  0..DEMO_MAX_SERIES
 * @property {number} x0  axis ranges; x1 <= x0 (or y1 <= y0) means fit the data
 * @property {number} y0
 * @property {number} x1
 * @property {number} y1
 * @property {SeriesView[]} series  DEMO_MAX_SERIES objects (reused)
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
 * @property {number} chartCount
 * @property {ChartView[]} charts    DEMO_MAX_CHARTS objects (reused)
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
            chartCount: 0,
            charts: [],
            f32: this.f32,
        };
        for (let i = 0; i < DEMO_MAX_LAYERS; i++) {
            this.frame.layers.push({
                kind: 0, count: 0, width: 0, height: 0, palette: 0, flags: 0,
                offset: 0, floats: 0, x0: 0, y0: 0, x1: 0, y1: 0, vmin: 0, vmax: 1,
            });
        }
        for (let i = 0; i < DEMO_MAX_CHARTS; i++) {
            const series = [];
            for (let k = 0; k < DEMO_MAX_SERIES; k++) series.push({ count: 0, offset: 0 });
            this.frame.charts.push({ kind: 0, info: 0, seriesCount: 0, x0: 0, y0: 0, x1: 0, y1: 0, series });
        }
    }

    /**
     * Read from another buffer from now on: a frame the worker copied out of
     * its module's memory, in web/js/worker.js, laid out like wasm memory with
     * the DemoFrame at byte 0. Pass ready-made views to allocate nothing.
     * @param {ArrayBufferLike} buffer
     * @param {Float32Array} [f32]  a view of all of `buffer`
     * @param {Int32Array} [i32]    a view of all of `buffer`
     */
    setBuffer(buffer, f32, i32) {
        if (this.f32.buffer === buffer) return;
        this.f32 = f32 || new Float32Array(buffer);
        this.i32 = i32 || new Int32Array(buffer);
        this.frame.f32 = this.f32;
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

        fr.chartCount = clampInt(i32[b + F_CHART_COUNT], 0, DEMO_MAX_CHARTS);
        for (let i = 0; i < DEMO_MAX_CHARTS; i++) {
            const C = fr.charts[i];
            const c = b + F_CHARTS + i * CHART_WORDS;
            if (i >= fr.chartCount) { C.kind = 0; C.seriesCount = 0; continue; }
            C.kind = i32[c + C_KIND];
            C.info = i32[c + C_INFO];
            C.seriesCount = clampInt(i32[c + C_SERIES_COUNT], 0, DEMO_MAX_SERIES);
            C.x0 = f32[c + C_X0];
            C.y0 = f32[c + C_Y0];
            C.x1 = f32[c + C_X1];
            C.y1 = f32[c + C_Y1];
            for (let k = 0; k < DEMO_MAX_SERIES; k++) {
                const S = C.series[k];
                const s = c + C_SERIES + k * SERIES_WORDS;
                if (k >= C.seriesCount) { S.count = 0; S.offset = 0; continue; }
                S.count = clampInt(i32[s + S_COUNT], 0, DEMO_MAX_CHART_POINTS);
                S.offset = (i32[s + S_DATA] >>> 0) >>> 2;
                // As with layers: a bad pointer or count makes the series empty.
                if (S.count === 0 || S.offset === 0 || S.offset + 2 * S.count > limit) {
                    S.count = 0;
                    S.offset = 0;
                }
            }
        }
        return fr;
    }
}

/**
 * Floats copyFrame() writes for a decoded frame: the DemoFrame itself plus
 * the data of every live layer and chart series.
 * @param {FrameView} fr
 * @returns {number}
 */
export function frameCopyFloats(fr) {
    let n = FRAME_WORDS;
    for (let i = 0; i < fr.layerCount; i++) n += fr.layers[i].floats;
    for (let i = 0; i < fr.chartCount; i++) {
        const C = fr.charts[i];
        for (let k = 0; k < C.seriesCount; k++) n += 2 * C.series[k].count;
    }
    return n;
}

/**
 * Copy one frame out of a module's memory into a buffer of its own, laid out
 * the same way: the DemoFrame at byte 0, then the live layer and series data,
 * with each data pointer rewritten to the byte address of its copy. A
 * FrameReader on that buffer then reads it at address 0 (setBuffer, read(0)).
 * The worker, web/js/worker.js, sends frames to the page this way.
 * @param {FrameReader} reader  reader of the module's memory
 * @param {number} ptr          what demo_frame returned
 * @param {FrameView} fr        reader.read(ptr), already validated
 * @param {Float32Array} dstF32 views of the target buffer, at least
 * @param {Int32Array} dstI32   frameCopyFloats(fr) long
 * @returns {number} floats written
 */
export function copyFrame(reader, ptr, fr, dstF32, dstI32) {
    const b = (ptr >>> 0) >>> 2;
    const src = reader.f32;
    dstI32.set(reader.i32.subarray(b, b + FRAME_WORDS), 0);
    let pos = FRAME_WORDS;
    for (let i = 0; i < DEMO_MAX_LAYERS; i++) {
        const w = F_LAYERS + i * LAYER_WORDS + L_DATA;
        const L = fr.layers[i];
        if (i >= fr.layerCount || L.floats === 0) {
            dstI32[w] = 0; // read as an empty layer
            continue;
        }
        dstF32.set(src.subarray(L.offset, L.offset + L.floats), pos);
        dstI32[w] = pos << 2;
        pos += L.floats;
    }
    for (let i = 0; i < fr.chartCount; i++) {
        const C = fr.charts[i];
        for (let k = 0; k < DEMO_MAX_SERIES; k++) {
            const w = F_CHARTS + i * CHART_WORDS + C_SERIES + k * SERIES_WORDS + S_DATA;
            const S = C.series[k];
            if (k >= C.seriesCount || S.count === 0) {
                dstI32[w] = 0; // read as an empty series
                continue;
            }
            const n = 2 * S.count;
            dstF32.set(src.subarray(S.offset, S.offset + n), pos);
            dstI32[w] = pos << 2;
            pos += n;
        }
    }
    return pos;
}

function clampInt(v, lo, hi) {
    return v < lo ? lo : v > hi ? hi : v;
}
