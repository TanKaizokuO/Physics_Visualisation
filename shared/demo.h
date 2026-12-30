/* demo.h: the contract between one demo and whatever shows it (the web page or
 * the native viewer). See docs/SPEC.md section 5.
 *
 * Every demo is one program (native) or one WebAssembly file (web) that
 * defines exactly these nine functions and nothing else that the page calls.
 *
 * Coordinates are world units (metres, or grid cells for grid demos), with y
 * pointing up. Radii and line widths are world units too (the page draws at
 * least one device pixel); angles are radians, counter-clockwise from +x.
 * The page maps the frame's `view` rectangle onto the canvas, keeping the
 * aspect ratio.
 *
 * Changing anything in this file means bumping DEMO_ABI and updating every
 * demo, the native viewer (native/viewer.c) and the page (web/js/abi.js) in
 * the same change.
 */
#ifndef DEMO_H
#define DEMO_H

#include <stddef.h>
#include <stdint.h>

#define DEMO_ABI 2

#define DEMO_MAX_LAYERS  8
#define DEMO_MAX_METRICS 16
#define DEMO_MAX_CHARTS  4    /* charts in one frame                         */
#define DEMO_MAX_SERIES  2    /* series in one chart: measured, reference    */
#define DEMO_MAX_CHART_POINTS 4096 /* points in one series                   */

/* ---- Layer kinds -------------------------------------------------------- */

enum {
    DEMO_POINTS    = 1, /* per item: x, y, radius, angle, value, style      */
    DEMO_LINES     = 2, /* per item: x0, y0, x1, y1, width, value, style    */
    DEMO_FIELD     = 3, /* width*height floats, row-major, row 0 at the bottom */
    DEMO_TRIANGLES = 4  /* per item: 3 corners of (x, y, value, style)      */
};

#define DEMO_POINT_FLOATS 6
#define DEMO_LINE_FLOATS  7
#define DEMO_TRI_FLOATS   12

/* ---- Palettes: how `value` (0..1) becomes a colour -----------------------
 * The page and the native viewer both implement these. Fields map their raw
 * numbers to 0..1 with the layer's vmin and vmax first. */
enum {
    DEMO_PAL_SPEED    = 0, /* deep blue -> cyan -> white (water, speed)      */
    DEMO_PAL_HEAT     = 1, /* black -> red -> orange -> yellow -> white      */
    DEMO_PAL_DIVERGE  = 2, /* blue <- dark at 0.5 -> orange (signed values)  */
    DEMO_PAL_SPECTRUM = 3, /* value 0..1 = wavelength 380..780 nm            */
    DEMO_PAL_MATERIAL = 4, /* round(value * 15) picks one of 16 fixed colours */
    DEMO_PAL_STRESS   = 5, /* green -> yellow -> red                         */
    DEMO_PAL_MONO     = 6  /* white; value is brightness                     */
};

/* ---- Styles: the `style` float, read as an integer ---------------------- */
enum {
    DEMO_STYLE_NORMAL   = 0,
    DEMO_STYLE_SELECTED = 1, /* bright outline: dragged or picked item       */
    DEMO_STYLE_STATIC   = 2, /* drawn dimmer: pinned, fixed or sleeping      */
    DEMO_STYLE_GHOST    = 3, /* 40% opacity: previews, tool cursors          */
    DEMO_STYLE_DASHED   = 4  /* lines only: dashed (springs, guides)         */
};

/* ---- Layer flags --------------------------------------------------------- */
enum {
    DEMO_FLAG_WATER    = 1 << 0, /* points: fluid; the page may draw a smooth surface   */
    DEMO_FLAG_SOLID    = 1 << 1, /* points: solid particles for the water shader's walls */
    DEMO_FLAG_ADDITIVE = 1 << 2, /* additive blending: glows, trails, light rays        */
    DEMO_FLAG_SMOOTH   = 1 << 3, /* field: interpolate between cells in the shader      */
    DEMO_FLAG_RING     = 1 << 4, /* points: draw a disc with a radius line at `angle`   */
    DEMO_FLAG_MASK     = 1 << 5, /* field: draw only cells above 0.5, in palette colour 1.0 */
    DEMO_FLAG_SHADED   = 1 << 6  /* field: shade by slope as well as height (ripples)   */
};

/* One layer. Wasm32 layout is fixed at 52 bytes; web/js/abi.js reads these
 * offsets: kind 0, count 4, width 8, height 12, palette 16, flags 20, data 24,
 * x0 28, y0 32, x1 36, y1 40, vmin 44, vmax 48. */
typedef struct DemoLayer {
    int32_t      kind;    /* DEMO_POINTS ...; 0 = unused                      */
    int32_t      count;   /* items; for a field, width * height               */
    int32_t      width;   /* field only                                       */
    int32_t      height;  /* field only                                       */
    int32_t      palette; /* DEMO_PAL_*                                       */
    int32_t      flags;   /* DEMO_FLAG_*                                      */
    const float *data;    /* packed floats, only live items (IF-3)            */
    float        x0, y0;  /* field: world rectangle the grid covers           */
    float        x1, y1;
    float        vmin;    /* field: raw value drawn as palette 0              */
    float        vmax;    /* field: raw value drawn as palette 1              */
} DemoLayer;

/* ---- Charts (since version 2) -----------------------------------------------
 * Small live graphs the page draws beside the canvas: up to DEMO_MAX_CHARTS per
 * frame, each with up to DEMO_MAX_SERIES series of (x, y) points. The title,
 * axis labels and series names are not in the frame: `info` is an index into
 * the "charts" list of demo_info (format at the end of this file), so a frame
 * carries only numbers. The demo keeps the points in static buffers (MEM-2)
 * and points at the live ones only (IF-3); they stay valid until the next call
 * into the demo, like layer data. Every point must be finite. Chart data must
 * not depend on wall-clock time: the interface test checks that the same seed
 * and scene give the same first frame, charts included. */

enum {
    DEMO_CHART_LINE = 1 /* points joined in order; series 1 drawn dashed      */
};

/* One series: `count` points packed as x, y, x, y ... Wasm32 layout is fixed
 * at 8 bytes: count 0, data 4. */
typedef struct DemoSeries {
    int32_t      count; /* points, 0..DEMO_MAX_CHART_POINTS                   */
    const float *data;  /* 2 * count floats; NULL when count is 0             */
} DemoSeries;

/* One chart. Wasm32 layout is fixed at 44 bytes: kind 0, info 4,
 * series_count 8, x0 12, y0 16, x1 20, y1 24, series[0] 28 (count 28, data 32),
 * series[1] 36 (count 36, data 40). */
typedef struct DemoChart {
    int32_t    kind;         /* DEMO_CHART_LINE; 0 = unused                   */
    int32_t    info;         /* index into demo_info "charts"                 */
    int32_t    series_count; /* 0..DEMO_MAX_SERIES, at most the number of
                                names in that chart's "series"                */
    float      x0, y0;       /* axis ranges: x from x0 to x1, y from y0 to y1; */
    float      x1, y1;       /* x1 <= x0 (or y1 <= y0) fits that axis to the data */
    DemoSeries series[DEMO_MAX_SERIES]; /* series[0] measured, [1] reference */
} DemoChart;

/* One frame. Wasm32 layout: changed 0, layer_count 4, metric_count 8,
 * sim_time 12, view[4] 16..31, metrics[16] 32..95, layers[8] 96..511 (52 bytes
 * each), chart_count 512, charts[4] 516..691 (44 bytes each), so 692 bytes in
 * all. */
typedef struct DemoFrame {
    int32_t   changed;      /* 0: same picture as the last frame; skip drawing */
    int32_t   layer_count;
    int32_t   metric_count; /* matches the "metrics" list in demo_info        */
    float     sim_time;     /* seconds simulated since demo_init              */
    float     view[4];      /* x0, y0, x1, y1 of the world area to show       */
    float     metrics[DEMO_MAX_METRICS];
    DemoLayer layers[DEMO_MAX_LAYERS];
    int32_t   chart_count;  /* 0..DEMO_MAX_CHARTS                             */
    DemoChart charts[DEMO_MAX_CHARTS];
} DemoFrame;

#if defined(__EMSCRIPTEN__) || defined(__wasm32__)
_Static_assert(sizeof(DemoLayer) == 52, "DemoLayer layout is part of the ABI");
_Static_assert(offsetof(DemoLayer, data) == 24, "DemoLayer layout");
_Static_assert(offsetof(DemoLayer, vmax) == 48, "DemoLayer layout");
_Static_assert(sizeof(DemoSeries) == 8, "DemoSeries layout is part of the ABI");
_Static_assert(offsetof(DemoSeries, data) == 4, "DemoSeries layout");
_Static_assert(sizeof(DemoChart) == 44, "DemoChart layout is part of the ABI");
_Static_assert(offsetof(DemoChart, x0) == 12, "DemoChart layout");
_Static_assert(offsetof(DemoChart, y1) == 24, "DemoChart layout");
_Static_assert(offsetof(DemoChart, series) == 28, "DemoChart layout");
_Static_assert(offsetof(DemoFrame, metrics) == 32, "DemoFrame layout");
_Static_assert(offsetof(DemoFrame, layers) == 96, "DemoFrame layout");
_Static_assert(offsetof(DemoFrame, chart_count) == 512, "DemoFrame layout");
_Static_assert(offsetof(DemoFrame, charts) == 516, "DemoFrame layout");
_Static_assert(sizeof(DemoFrame) == 692, "DemoFrame layout is part of the ABI");
#endif

/* ---- Hash metrics (a convention, not part of the layout) ---------------------
 * A float holds every whole number up to 2^24 exactly, so an integer such as a
 * state hash travels in metrics as 16-bit pieces: consecutive metrics whose
 * "unit" in demo_info is "hash", least significant piece first, each a whole
 * number 0..65535. A 32-bit hash h is two metrics, (float)(h & 0xFFFF) then
 * (float)(h >> 16); a 64-bit hash is four. The page joins them and does not
 * show them as numbers; the interface test checks the range. Meant for the
 * circles demo's pe_hash, so the page can compare it with the tests' results. */

/* ---- Pointer buttons ----------------------------------------------------- */
enum {
    DEMO_BUTTON_NONE      = 0, /* released, or hovering                      */
    DEMO_BUTTON_PRIMARY   = 1, /* left mouse, a finger, the pen tip          */
    DEMO_BUTTON_SECONDARY = 2  /* right mouse                                 */
};

/* ---- The nine functions -------------------------------------------------- */

/* Interface version; returns DEMO_ABI. */
int demo_abi(void);

/* Fixed JSON describing the demo (format below). Works before demo_init.
 * The pointer stays valid for the life of the program. */
const char *demo_info(void);

/* Load `scene` from scratch. Also the reset. Same seed and scene give the
 * same start. Parameters keep their values across calls, except those a scene
 * sets on purpose. Returns 1 on success, 0 on failure (unknown scene). */
int demo_init(uint32_t seed, int scene);

/* Run whole fixed steps for `seconds` of simulated time (capped at 1/30 s),
 * keeping the leftover for next time. Stop early once `budget_ms` of wall time
 * is used; the time not simulated is dropped, so the demo slows down instead
 * of falling behind. budget_ms <= 0 means no limit (tests). Returns the
 * simulated seconds. A demo in slow motion returns the real time it covered
 * (simulated seconds divided by its slow-motion factor), so the page's speed
 * reads 1.0 while it keeps up. Scene-changing tools (pour, draw) run once per
 * call. */
float demo_advance(float seconds, float budget_ms);

/* One pointer event: id (0 = mouse or first finger), position in world units,
 * buttons as above. Call it for every event so a quick tap is never lost. */
void demo_pointer(int id, float x, float y, int buttons);

/* Set a parameter. Clamped to its range; unknown ids and values that are not
 * finite are ignored. Works before demo_init: values are kept, and a
 * parameter marked "restart" is applied by the next demo_init. */
void demo_set_param(int id, float value);

/* Current value, so sliders can follow changes a scene makes. NaN if unknown. */
float demo_get_param(int id);

/* A one-off action from the "actions" list (explode, clear ...). */
void demo_action(int id);

/* Fill and return the frame for this moment. Points of demos with steps of
 * 1/60 s or longer are blended between the last two states (TIME-4). The data
 * stays valid until the next call into the demo. */
const DemoFrame *demo_frame(void);

/* ---- demo_info JSON -----------------------------------------------------
 * {
 *   "abi": 2,
 *   "id": "water",                      file and link name: #water
 *   "name": "Water",
 *   "summary": "One plain sentence.",
 *   "hint": "Drag to push the water",   shown over the canvas at first
 *   "about": "About 100 words: what it is, the method, the known limits.",
 *   "world": {"x0":0, "y0":0, "x1":8, "y1":4.48},   default view; the frame's
 *                                       view can change it per scene
 *   "scenes": [{"id":0, "name":"Dam break"}, ...],
 *   "params": [
 *     {"id":0, "name":"Tool", "kind":"choice", "options":["Push","Pour"],
 *      "default":0},
 *     {"id":1, "name":"Brush size", "kind":"range", "unit":"m",
 *      "min":0.12, "max":1.0, "step":0.01, "default":0.3,
 *      "restart":false, "touch":0.4},  "touch": optional default for touch screens
 *     {"id":2, "name":"Slow motion", "kind":"toggle", "default":0},
 *     {"id":3, "name":"Show kernels", "kind":"toggle", "default":0,
 *      "overlay":true}                 "overlay": optional; a toggle the page
 *                                       lists under "Inside view" instead of
 *                                       with the other controls
 *   ],
 *   "tool_param": 0,                    id of the parameter that holds the tool,
 *                                       or -1 if the demo has no tools
 *   "tools": [{"id":0, "name":"Push", "hint":"Drag through the water"}, ...],
 *                                       tool id = value of tool_param
 *   "actions": [{"id":0, "name":"Clear"}, ...],
 *   "metrics": [{"name":"Particles", "unit":""}, {"name":"Physics", "unit":"ms"}],
 *
 * Optional, since version 2 (leave a key out when the demo has none):
 *   "charts": [{"title":"Dam front", "x":"Time (s)", "y":"Front (m)",
 *               "series":["Measured", "Martin & Moyce"]}, ...],
 *                                       DemoChart.info indexes this list (up to
 *                                       16 entries; a frame shows up to 4, so
 *                                       scenes can show different charts);
 *                                       "series" names 1 or 2 series, in the
 *                                       order of DemoChart.series
 *   "equations": [{"text":"E = ½mv² + mgh", "metrics":[0, 2]}, ...],
 *                                       plain Unicode text (no TeX), up to 8;
 *                                       "metrics" lists indexes into "metrics"
 *                                       whose live values the page shows with it
 *   "autoplay": {"loop_s":6, "keys":[{"t":0, "x":1.0, "y":2.0, "b":0},
 *                                    {"t":0.5, "x":1.0, "y":2.0, "b":1}, ...]}
 *                                       pointer keyframes the page plays in the
 *                                       first scene while the visitor is idle:
 *                                       t seconds from the loop start (0..loop_s,
 *                                       never decreasing), x and y in world units,
 *                                       b the buttons (0, 1 or 2) held from that
 *                                       key to the next (none before the first
 *                                       key); x and y are interpolated linearly
 *                                       between keys; the page releases the
 *                                       pointer at loop_s and starts again;
 *                                       up to 64 keys; pointer id 0
 * }
 * Every "kind" is one of range, choice (value = option index) and toggle (0/1).
 * Keys may appear in any order; the page ignores keys it does not know.
 */

#endif /* DEMO_H */
