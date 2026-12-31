/**
 * @file GLSL ES 3.00 sources for every pass.
 *
 * Constants are spliced in from abi.js, so the shaders cannot drift from
 * shared/demo.h. Every shader outputs premultiplied colour (rgb * a, a); the
 * renderer only switches the blend function between normal and additive.
 */
import {
    DEMO_PAL_SPEED, DEMO_PAL_HEAT, DEMO_PAL_DIVERGE, DEMO_PAL_SPECTRUM,
    DEMO_PAL_MATERIAL, DEMO_PAL_STRESS, DEMO_PAL_MONO,
    DEMO_STYLE_SELECTED, DEMO_STYLE_STATIC, DEMO_STYLE_GHOST, DEMO_STYLE_DASHED,
    DEMO_FLAG_RING, DEMO_FLAG_SMOOTH, DEMO_FLAG_MASK, DEMO_FLAG_SHADED,
} from '../abi.js';

const HEADER = `#version 300 es
precision highp float;
precision highp int;
`;

/* Styles shared by points, lines and triangles. */
const STYLE = `
const int STYLE_SELECTED = ${DEMO_STYLE_SELECTED};
const int STYLE_STATIC = ${DEMO_STYLE_STATIC};
const int STYLE_GHOST = ${DEMO_STYLE_GHOST};
const int STYLE_DASHED = ${DEMO_STYLE_DASHED};

// Dims static items and fades ghosts; returns the alpha multiplier.
float applyStyle(int style, inout vec3 col) {
    if (style == STYLE_STATIC) col *= 0.55;
    if (style == STYLE_GHOST) return 0.4;
    return 1.0;
}
`;

/*
 * Palettes: value 0..1 -> colour. One small function each, picked by id.
 *
 * Speed uses the native viewer's ramp stops (engines/fluid/src/render.c), so
 * water dots look the same on both. Spectrum is the CIE 1931 colour matching
 * functions in the multi-lobe Gaussian fit of Wyman, Sloan and Shirley (2013),
 * converted to linear sRGB, with negative (out of gamut) parts clipped. The
 * channel weights (0.618, 0.943, 1.0) undo the bias that clipping adds when
 * the visible range is summed in equal steps, so additive rays of many
 * wavelengths add up to a neutral white; 1/1.86 brings the brightest single
 * wavelength to 1.
 */
const PALETTE = `
const int PAL_SPEED = ${DEMO_PAL_SPEED};
const int PAL_HEAT = ${DEMO_PAL_HEAT};
const int PAL_DIVERGE = ${DEMO_PAL_DIVERGE};
const int PAL_SPECTRUM = ${DEMO_PAL_SPECTRUM};
const int PAL_MATERIAL = ${DEMO_PAL_MATERIAL};
const int PAL_STRESS = ${DEMO_PAL_STRESS};
const int PAL_MONO = ${DEMO_PAL_MONO};

const vec3 MATERIAL[16] = vec3[16](
    vec3(0.541, 0.608, 0.690),  // steel
    vec3(0.910, 0.690, 0.290),  // amber
    vec3(0.361, 0.812, 0.902),  // cyan
    vec3(0.898, 0.451, 0.373),  // coral
    vec3(0.561, 0.820, 0.416),  // green
    vec3(0.640, 0.870, 0.930),  // glass: pale cyan (optics draws glass with it, GHOST for 40%)
    vec3(0.949, 0.820, 0.420),  // yellow
    vec3(0.373, 0.553, 0.898),  // blue
    vec3(0.898, 0.561, 0.722),  // pink
    vec3(0.435, 0.847, 0.698),  // mint
    vec3(0.851, 0.573, 0.357),  // copper
    vec3(0.659, 0.722, 0.784),  // silver
    vec3(0.780, 0.361, 0.361),  // brick
    vec3(0.310, 0.639, 0.647),  // teal
    vec3(0.847, 0.816, 0.722),  // sand
    vec3(0.424, 0.435, 0.478)   // slate
);

vec3 ramp4(vec3 a, vec3 b, vec3 c, vec3 d, float t) {
    t = clamp(t, 0.0, 1.0) * 3.0;
    if (t < 1.0) return mix(a, b, t);
    if (t < 2.0) return mix(b, c, t - 1.0);
    return mix(c, d, t - 2.0);
}

vec3 palSpeed(float t) {
    return ramp4(vec3(28.0, 86.0, 168.0) / 255.0, vec3(40.0, 144.0, 214.0) / 255.0,
                 vec3(120.0, 205.0, 236.0) / 255.0, vec3(245.0, 252.0, 255.0) / 255.0, t);
}

vec3 palHeat(float t) {
    t = clamp(t, 0.0, 1.0);
    vec3 c0 = vec3(0.0), c1 = vec3(0.70, 0.06, 0.03), c2 = vec3(1.0, 0.45, 0.02),
         c3 = vec3(1.0, 0.86, 0.25), c4 = vec3(1.0);
    if (t < 0.30) return mix(c0, c1, t / 0.30);
    if (t < 0.55) return mix(c1, c2, (t - 0.30) / 0.25);
    if (t < 0.80) return mix(c2, c3, (t - 0.55) / 0.25);
    return mix(c3, c4, (t - 0.80) / 0.20);
}

vec3 palDiverge(float t) {
    t = clamp(t, 0.0, 1.0);
    vec3 lo = vec3(0.25, 0.60, 1.00), mid = vec3(0.045, 0.055, 0.075), hi = vec3(1.00, 0.60, 0.20);
    // A square root keeps small signed values visible near the dark middle.
    if (t < 0.5) return mix(mid, lo, sqrt((0.5 - t) * 2.0));
    return mix(mid, hi, sqrt((t - 0.5) * 2.0));
}

float lobe(float x, float mu, float s1, float s2) {
    float d = (x - mu) / (x < mu ? s1 : s2);
    return exp(-0.5 * d * d);
}

vec3 palSpectrum(float t) {
    float l = 380.0 + 400.0 * clamp(t, 0.0, 1.0);
    float X = 1.056 * lobe(l, 599.8, 37.9, 31.0) + 0.362 * lobe(l, 442.0, 16.0, 26.7)
            - 0.065 * lobe(l, 501.1, 20.4, 26.2);
    float Y = 0.821 * lobe(l, 568.8, 46.9, 40.5) + 0.286 * lobe(l, 530.9, 16.3, 31.1);
    float Z = 1.217 * lobe(l, 437.0, 11.8, 36.0) + 0.681 * lobe(l, 459.0, 26.0, 13.8);
    vec3 rgb = vec3( 3.2406 * X - 1.5372 * Y - 0.4986 * Z,
                    -0.9689 * X + 1.8758 * Y + 0.0415 * Z,
                     0.0557 * X - 0.2040 * Y + 1.0570 * Z);
    rgb = max(rgb, 0.0) * vec3(0.618, 0.943, 1.0) * (1.0 / 1.86);
    // Linear light to display (approximate sRGB transfer curve).
    return pow(clamp(rgb, 0.0, 1.0), vec3(1.0 / 2.2));
}

vec3 palStress(float t) {
    t = clamp(t, 0.0, 1.0);
    vec3 g = vec3(0.30, 0.80, 0.38), y = vec3(0.98, 0.84, 0.26), r = vec3(0.93, 0.26, 0.21);
    return t < 0.5 ? mix(g, y, t * 2.0) : mix(y, r, (t - 0.5) * 2.0);
}

vec3 palette(int pal, float t) {
    if (pal == PAL_SPEED) return palSpeed(t);
    if (pal == PAL_HEAT) return palHeat(t);
    if (pal == PAL_DIVERGE) return palDiverge(t);
    if (pal == PAL_SPECTRUM) return palSpectrum(t);
    if (pal == PAL_MATERIAL) return MATERIAL[int(clamp(floor(t * 15.0 + 0.5), 0.0, 15.0))];
    if (pal == PAL_STRESS) return palStress(t);
    if (pal == PAL_MONO) return vec3(clamp(t, 0.0, 1.0));
    return vec3(1.0, 0.0, 1.0); // unknown palette: loud magenta, easy to spot
}

`;

/* World -> clip space for a view rectangle (x0, y0, x1, y1), y up. */
const TO_CLIP = `
vec4 toClip(vec2 w, vec4 view) {
    return vec4(2.0 * (w - view.xy) / (view.zw - view.xy) - 1.0, 0.0, 1.0);
}
`;

/* ---- Points: instanced quads, a disc with a soft edge -------------------- */

export const POINTS_VS = HEADER + TO_CLIP + `
layout(location = 0) in vec2 a_corner;  // -1..1
layout(location = 1) in vec4 a_p0;      // x, y, radius, angle
layout(location = 2) in vec2 a_p1;      // value, style
uniform vec4 u_view;
uniform float u_pxw;                    // world units per device pixel
uniform float u_rscale;                 // radius multiplier (see renderer.js)
out vec2 v_local;                       // position in units of the radius
out float v_edge;                       // one device pixel in radius units
out float v_value;
out float v_angle;
flat out int v_style;
void main() {
    // Never thinner than a pixel and a half across, so tiny items stay visible.
    float r = max(a_p0.z * u_rscale, 0.75 * u_pxw);
    float pad = r + 3.0 * u_pxw;        // room for the soft edge and the outline
    v_local = a_corner * (pad / r);
    v_edge = u_pxw / r;
    v_value = a_p1.x;
    v_angle = a_p0.w;
    v_style = int(a_p1.y + 0.5);
    gl_Position = toClip(a_p0.xy + a_corner * pad, u_view);
}
`;

export const POINTS_FS = HEADER + STYLE + PALETTE + `
const int FLAG_RING = ${DEMO_FLAG_RING};
in vec2 v_local;
in float v_edge;
in float v_value;
in float v_angle;
flat in int v_style;
uniform int u_palette;
uniform int u_flags;
out vec4 o_color;
void main() {
    float d = length(v_local);
    float e = v_edge;
    // Coverage falls from 1 to 0 across one device pixel centred on the rim.
    float cover = clamp((1.0 - d) / e + 0.5, 0.0, 1.0);
    // Ghost copies stack, the last on top: keep a spectrum away from its ends,
    // which are near black on the stage.
    float t = v_style == STYLE_GHOST && u_palette == PAL_SPECTRUM ? 0.15 + 0.5 * v_value : v_value;
    vec3 col = palette(u_palette, t);
    if ((u_flags & FLAG_RING) != 0) {
        vec2 dir = vec2(cos(v_angle), sin(v_angle));
        float t = clamp(dot(v_local, dir), 0.0, 1.0);
        float dl = length(v_local - dir * t);
        float hw = max(0.75 * e, 0.07);
        float stroke = clamp((hw - dl) / e + 0.5, 0.0, 1.0);
        float lum = dot(col, vec3(0.2126, 0.7152, 0.0722));
        vec3 ink = lum > 0.45 ? col * 0.32 : mix(col, vec3(1.0), 0.7);
        col = mix(col, ink, stroke);
    }
    float a = cover * applyStyle(v_style, col);
    if (v_style == STYLE_SELECTED) {
        // A two-pixel outline just outside the disc.
        float ring = clamp((d - 1.0) / e + 0.5, 0.0, 1.0) * clamp((1.0 + 2.0 * e - d) / e + 0.5, 0.0, 1.0);
        col = mix(col, vec3(1.0), ring);
        a = max(a, ring);
    }
    if (a <= 0.0) discard;
    o_color = vec4(col * a, a);
}
`;

/* ---- Lines: instanced quads with round caps ------------------------------ */

export const LINES_VS = HEADER + TO_CLIP + `
layout(location = 0) in vec2 a_corner;  // x: -1 start, 1 end; y: -1..1 across
layout(location = 1) in vec4 a_seg;     // x0, y0, x1, y1
layout(location = 2) in vec3 a_attr;    // width, value, style
uniform vec4 u_view;
uniform float u_pxw;
out vec2 v_px;                          // (along, across) from the start, device px
out float v_lenpx;
out float v_halfpx;
out float v_value;
flat out int v_style;
void main() {
    vec2 p0 = a_seg.xy;
    vec2 d = a_seg.zw - p0;
    float len = length(d);
    vec2 dir = len > 0.0 ? d / len : vec2(1.0, 0.0);
    vec2 nrm = vec2(-dir.y, dir.x);
    float halfw = 0.5 * max(a_attr.x, u_pxw); // at least one device pixel wide
    float pad = halfw + u_pxw;                // plus a pixel for anti-aliasing
    float along = mix(-pad, len + pad, a_corner.x * 0.5 + 0.5);
    float across = a_corner.y * pad;
    v_px = vec2(along, across) / u_pxw;
    v_lenpx = len / u_pxw;
    v_halfpx = halfw / u_pxw;
    v_value = a_attr.y;
    v_style = int(a_attr.z + 0.5);
    gl_Position = toClip(p0 + dir * along + nrm * across, u_view);
}
`;

export const LINES_FS = HEADER + STYLE + PALETTE + `
in vec2 v_px;
in float v_lenpx;
in float v_halfpx;
in float v_value;
flat in int v_style;
uniform int u_palette;
uniform float u_gain;                   // 1, or less for additive rays (see renderer.js)
uniform float u_round;                  // 1: round caps; 0: flat caps (additive layers)
out vec4 o_color;
void main() {
    float cover;
    if (u_round > 0.5) {
        // Distance to the segment gives round caps and an even soft edge.
        float t = clamp(v_px.x, 0.0, v_lenpx);
        float dist = length(vec2(v_px.x - t, v_px.y));
        cover = clamp(v_halfpx + 0.5 - dist, 0.0, 1.0);
    } else {
        // Flat ends with a one-pixel ramp: where an additive polyline's
        // segments meet, the two half-covered ends add up to exactly one, so
        // trails show no bright beads at their joints.
        cover = clamp(v_halfpx + 0.5 - abs(v_px.y), 0.0, 1.0)
              * clamp(v_px.x + 0.5, 0.0, 1.0) * clamp(v_lenpx - v_px.x + 0.5, 0.0, 1.0);
    }
    if (v_style == STYLE_DASHED) {
        float period = max(9.0, 6.0 * v_halfpx);
        if (fract(v_px.x / period) > 0.58) cover = 0.0;
    }
    // Ghost copies stack, the last on top: keep a spectrum away from its ends,
    // which are near black on the stage.
    float t = v_style == STYLE_GHOST && u_palette == PAL_SPECTRUM ? 0.15 + 0.5 * v_value : v_value;
    vec3 col = palette(u_palette, t);
    float a = cover * applyStyle(v_style, col);
    if (v_style == STYLE_SELECTED) col = mix(col, vec3(1.0), 0.55);
    if (a <= 0.0) discard;
    o_color = vec4(col * (a * u_gain), a);
}
`;

/* ---- Triangles: a plain vertex buffer ------------------------------------ */

export const TRIS_VS = HEADER + TO_CLIP + `
layout(location = 0) in vec4 a_vert;    // x, y, value, style
uniform vec4 u_view;
out float v_value;
flat out int v_style;
void main() {
    v_value = a_vert.z;
    v_style = int(a_vert.w + 0.5);
    gl_Position = toClip(a_vert.xy, u_view);
}
`;

export const TRIS_FS = HEADER + STYLE + PALETTE + `
in float v_value;
flat in int v_style;
uniform int u_palette;
out vec4 o_color;
void main() {
    vec3 col = palette(u_palette, v_value);
    float a = applyStyle(v_style, col);
    if (v_style == STYLE_SELECTED) col = mix(col, vec3(1.0), 0.35);
    o_color = vec4(col * a, a);
}
`;

/* ---- Fields: an R32F grid ------------------------------------------------- *
 * Float textures need OES_texture_float_linear for hardware filtering, which
 * many phones lack, so smoothing is done here by hand with texelFetch. */

export const FIELD_VS = HEADER + TO_CLIP + `
layout(location = 0) in vec2 a_corner;  // -1..1
uniform vec4 u_view;
uniform vec4 u_rect;                    // world rectangle the grid covers
out vec2 v_uv;                          // 0..1 over the grid, row 0 at the bottom
void main() {
    v_uv = a_corner * 0.5 + 0.5;
    gl_Position = toClip(mix(u_rect.xy, u_rect.zw, v_uv), u_view);
}
`;

export const FIELD_FS = HEADER + PALETTE + `
const int FLAG_SMOOTH = ${DEMO_FLAG_SMOOTH};
const int FLAG_MASK = ${DEMO_FLAG_MASK};
const int FLAG_SHADED = ${DEMO_FLAG_SHADED};
in vec2 v_uv;
uniform highp sampler2D u_field;
uniform ivec2 u_size;
uniform vec2 u_range;                   // vmin, vmax
uniform int u_palette;
uniform int u_flags;
out vec4 o_color;

float cell(ivec2 c) {
    return texelFetch(u_field, clamp(c, ivec2(0), u_size - 1), 0).r;
}

// g is in cell units: cell i covers [i, i + 1), so its centre is i + 0.5.
float sampleAt(vec2 g) {
    if ((u_flags & FLAG_SMOOTH) != 0) {
        vec2 p = g - 0.5;
        vec2 f = fract(p);
        ivec2 i = ivec2(floor(p));
        float a = cell(i), b = cell(i + ivec2(1, 0));
        float c = cell(i + ivec2(0, 1)), d = cell(i + ivec2(1, 1));
        return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
    }
    return cell(ivec2(floor(g)));
}

void main() {
    vec2 g = v_uv * vec2(u_size);
    float raw = sampleAt(g);
    float span = u_range.y - u_range.x;
    if ((u_flags & FLAG_MASK) != 0) {
        // Only cells above 0.5, in the palette's top colour. With smoothing on
        // the threshold falls between cells, so the edge is anti-aliased.
        float w = max(fwidth(raw), 1e-4);
        float a = clamp((raw - 0.5) / w + 0.5, 0.0, 1.0);
        if (a <= 0.0) discard;
        o_color = vec4(palette(u_palette, 1.0) * a, a);
        return;
    }
    float t = abs(span) > 1e-30 ? clamp((raw - u_range.x) / span, 0.0, 1.0) : 0.5;
    vec3 col = palette(u_palette, t);
    if ((u_flags & FLAG_SHADED) != 0) {
        // Slope from the neighbouring cells, in palette units per cell, lit from
        // the upper left. A flat surface gets exactly its palette colour.
        float k = 2.5 / max(abs(span), 1e-30);
        float hx = (sampleAt(g + vec2(1.0, 0.0)) - sampleAt(g - vec2(1.0, 0.0))) * k;
        float hy = (sampleAt(g + vec2(0.0, 1.0)) - sampleAt(g - vec2(0.0, 1.0))) * k;
        vec3 n = normalize(vec3(-hx, -hy, 1.0));
        vec3 L = normalize(vec3(-0.45, 0.55, 0.70));
        float lit = dot(n, L) - L.z;
        col = col * (1.0 + 1.6 * lit) + vec3(0.30) * max(lit, 0.0);
    }
    o_color = vec4(clamp(col, 0.0, 1.0), 1.0);
}
`;

/* ---- Water: soft blobs summed into a half-resolution float texture ------- *
 * A port of engines/fluid/src/render.c. Red holds water, green water times
 * speed, blue solids. Values are summed with additive blending, which is why
 * the target is 16-bit float: 8 bits would clip the overlapping blobs. */

export const BLOB_VS = HEADER + TO_CLIP + `
layout(location = 0) in vec2 a_corner;
layout(location = 1) in vec4 a_p0;      // x, y, radius, angle
layout(location = 2) in vec2 a_p1;      // value (speed / 6 m/s), style
uniform vec4 u_view;
uniform float u_blob;                   // blob radius / point radius
uniform float u_minr;                   // smallest blob, world units
out vec2 v_q;
out float v_speed;
void main() {
    float r = max(a_p0.z * u_blob, u_minr);
    v_q = a_corner;
    v_speed = clamp(a_p1.x, 0.0, 1.0);
    gl_Position = toClip(a_p0.xy + a_corner * r, u_view);
}
`;

export const BLOB_FS = HEADER + `
in vec2 v_q;
in float v_speed;
uniform vec3 u_mask;                    // water (1, 1, 0); solids (0, 0, 1)
out vec4 o_color;
void main() {
    // The native blob texture: (1 - r^2)^3, so a lone particle peaks at 1.
    float k = max(1.0 - dot(v_q, v_q), 0.0);
    k = k * k * k;
    o_color = vec4(k * u_mask.x, k * v_speed * u_mask.y, k * u_mask.z, 0.0);
}
`;

export const SURFACE_VS = HEADER + `
layout(location = 0) in vec2 a_corner;
out vec2 v_uv;
void main() {
    v_uv = a_corner * 0.5 + 0.5;
    gl_Position = vec4(a_corner, 0.0, 1.0);
}
`;

/* The native shader measured its offsets in pixels of a 1280 x 720 window
 * showing an 8 m tank: 160 pixels per metre. Here u_npx is one such "native
 * pixel" (1/160 m) in texture coordinates, so the look stays the same at any
 * canvas size (DRW-2). */
export const SURFACE_FS = HEADER + `
in vec2 v_uv;
// highp: the default for samplers is lowp, which may clip the summed blobs.
uniform highp sampler2D u_field;
uniform vec2 u_npx;
out vec4 o_color;
const float T = 0.55;                   // surface level; a lone particle peaks at 1

// Walls count as filled here, so water touching them gets no surface rim.
float cover(vec2 uv) {
    vec4 s = texture(u_field, uv);
    return smoothstep(0.2, 1.8, s.r + 2.0 * s.b);
}

float wet(vec2 uv) {
    return smoothstep(0.2, 1.8, texture(u_field, uv).r);
}

void main() {
    vec2 uv = v_uv;
    // The outermost pixels repeat their neighbours, closing the thin gap that
    // opens where surface particles stand off the glass.
    vec4 s = texture(u_field, clamp(uv, 5.0 * u_npx, 1.0 - 5.0 * u_npx));
    // Next to a solid the level is easier to reach, so water sits against it.
    // The min() keeps a dark gap from opening between water and solid objects.
    float f = s.r + min(4.0 * s.r, s.b);
    float aa = 0.75 * fwidth(f) + 0.01;
    float alpha = smoothstep(T - aa, T + aa, f);
    if (alpha <= 0.0) discard;
    // depth: how much water surrounds this pixel. up: how much lies above it.
    float depth = 0.0, up = 0.0;
    // Three rings, each turned a little, so the shading has no visible steps.
    for (int i = 0; i < 24; i++) {
        float ring = float(i % 3);
        float a = 0.785398 * (float(i / 3) + ring / 3.0);
        float c = cover(uv + (8.0 + 11.0 * ring) * vec2(cos(a), sin(a)) * u_npx);
        depth += c;
        up += max(sin(a), 0.0) * c;
    }
    depth /= 24.0;
    up /= 7.6;
    // below: how far under the surface (0 at it, 1 about 1.7 m down), from
    // water found straight above at six distances. Deep water absorbs more
    // light, so the body darkens towards the floor instead of reading as one
    // flat colour. Each pixel shifts its six distances by its own fraction of
    // a step (interleaved gradient noise), which turns the six steps into a
    // smooth gradient with a fine grain; the samples alternate 24 px left and
    // right, so the shadow under an overhang or a rising column fades out
    // sideways instead of ending at a hard vertical edge. Water only: the
    // side walls run straight up and would darken their edges.
    float j = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float below = 0.0;
    for (int i = 0; i < 6; i++) {
        float side = float(i & 1) * 48.0 - 24.0;
        below += wet(uv + vec2(side, (float(i) + j) * 45.0) * u_npx);
    }
    below /= 6.0;
    float total = s.r + 2.0 * s.b;
    vec3 col = mix(vec3(0.20, 0.62, 0.86), vec3(0.05, 0.27, 0.55), smoothstep(0.35, 0.98, depth));
    col *= mix(1.06, 0.70, below);
    col = mix(col, vec3(0.30, 0.72, 0.90), 0.35 * (1.0 - smoothstep(0.1, 0.9, up)));
    float rim = 1.0 - smoothstep(T, T + 0.85, total);
    col = mix(col, vec3(0.66, 0.90, 1.00), 0.85 * rim);
    float speed = s.g / max(s.r, 0.001);
    float foam = smoothstep(0.42, 0.90, speed) * (1.0 - 0.9 * smoothstep(0.55, 0.95, depth));
    col = mix(col, vec3(0.94, 0.98, 1.00), 0.9 * foam);
    o_color = vec4(col * alpha, alpha);
}
`;
