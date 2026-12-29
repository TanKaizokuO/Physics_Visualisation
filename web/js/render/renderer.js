/**
 * @file A WebGL2 renderer that draws any demo frame (shared/demo.h).
 *
 * Every layer is uploaded once per frame straight from wasm memory and drawn
 * with one call (IF-4): points and lines as instanced quads, triangles from a
 * plain vertex buffer, fields as an R32F texture. Buffers and textures live in
 * one slot per layer index and only grow, so steady state allocates nothing.
 *
 * Everything on the GPU is rebuilt after the browser drops and restores the
 * context (DRW-6).
 */
import {
    DEMO_POINTS, DEMO_LINES, DEMO_FIELD, DEMO_TRIANGLES,
    DEMO_POINT_FLOATS, DEMO_LINE_FLOATS,
    DEMO_FLAG_WATER, DEMO_FLAG_SOLID, DEMO_FLAG_ADDITIVE, DEMO_PAL_SPECTRUM,
} from '../abi.js';
import { createProgram, createQuadBuffer, bindQuad, floatAttrib } from './gl.js';
import {
    POINTS_VS, POINTS_FS, LINES_VS, LINES_FS, TRIS_VS, TRIS_FS, FIELD_VS, FIELD_FS,
} from './shaders.js';
import { WaterPass, DOT_PER_BLOB } from './water.js';
import { fitView, isValidView } from '../viewport.js';

/* Letterbox bars and the world area: two close darks, so the world's edges
 * read like the edge of an instrument screen. Linear 0..1 RGB. */
const BAR_RGB = [0.027, 0.035, 0.047];
const WORLD_RGB = [0.051, 0.067, 0.086];

const POINT_STRIDE = DEMO_POINT_FLOATS * 4; // 24 bytes
const LINE_STRIDE = DEMO_LINE_FLOATS * 4;   // 28 bytes
const TRI_VERTEX_STRIDE = 16;               // x, y, value, style

/* Colour scale for additive lines in the spectrum palette. Optics traces 32
 * white-light rays, one per wavelength, on top of each other: at 0.35 each a
 * few overlaps already reach white, yet one ray alone stays clearly visible and
 * a bundle does not turn into a flat white smear. Other additive lines (the
 * pendulum's fading trail) and all normal lines use 1. */
const SPECTRUM_RAY_GAIN = 0.35;

/**
 * GPU objects for one layer index. A slot keeps its buffer between frames and
 * demos of the same session, growing it when a layer needs more room.
 * @typedef {object} Slot
 * @property {WebGLBuffer} buffer
 * @property {number} capacity  bytes allocated in `buffer`
 * @property {WebGLVertexArrayObject|null} vaoPoints
 * @property {WebGLVertexArrayObject|null} vaoLines
 * @property {WebGLVertexArrayObject|null} vaoTris
 * @property {WebGLTexture|null} texture
 * @property {number} texW
 * @property {number} texH
 */

export class Renderer {
    /**
     * @param {HTMLCanvasElement} canvas
     * @param {{onLost?: () => void, onRestored?: () => void}} [hooks]
     * @throws {Error} if WebGL2 is missing or a core shader fails to build
     */
    constructor(canvas, hooks = {}) {
        this.canvas = canvas;
        this.hooks = hooks;
        const gl = canvas.getContext('webgl2', {
            alpha: false,            // opaque: cheaper to composite
            antialias: true,         // smooths triangle edges; discs and lines do their own
            depth: false,
            stencil: false,
            premultipliedAlpha: true,
            preserveDrawingBuffer: false,
        });
        if (!gl) throw new Error('WebGL 2 is not available');
        /** @type {WebGL2RenderingContext} */
        this.gl = gl;
        this.lost = false;
        /** Draw water as dots even when smooth water works (the "Look" param). */
        this.forceDots = false;
        /** View used when a frame's own view is not valid (the demo's world). */
        this.defaultView = new Float32Array([0, 0, 1, 1]);
        this.view = new Float32Array(4);
        this.fit = { x: 0, y: 0, w: 0, h: 0, scale: 1 };
        // Bound once so the per-frame water call creates no closure.
        this.pointsVao = (i) => this.vaoFor(this.slots[i], DEMO_POINTS);

        this.onLost = (e) => {
            // preventDefault tells the browser we will rebuild, so it may restore.
            e.preventDefault();
            this.lost = true;
            this.dropAll();
            if (this.hooks.onLost) this.hooks.onLost();
        };
        this.onRestored = () => {
            this.lost = false;
            try {
                this.build();
            } catch (err) {
                console.error(err);
                this.lost = true; // stay dark rather than throw every frame
                return;
            }
            if (this.hooks.onRestored) this.hooks.onRestored();
        };
        canvas.addEventListener('webglcontextlost', this.onLost);
        canvas.addEventListener('webglcontextrestored', this.onRestored);
        this.build();
    }

    /** Create every GPU object. Runs at start and after a context restore. @private */
    build() {
        const gl = this.gl;
        /** @type {Slot[]} */
        this.slots = [];
        this.quad = createQuadBuffer(gl);
        this.points = createProgram(gl, POINTS_VS, POINTS_FS, 'points');
        this.lines = createProgram(gl, LINES_VS, LINES_FS, 'lines');
        this.tris = createProgram(gl, TRIS_VS, TRIS_FS, 'triangles');
        this.field = createProgram(gl, FIELD_VS, FIELD_FS, 'field');
        this.fieldVao = gl.createVertexArray();
        gl.bindVertexArray(this.fieldVao);
        bindQuad(gl, this.quad);
        gl.bindVertexArray(null);
        this.maxTexture = gl.getParameter(gl.MAX_TEXTURE_SIZE);
        // Smooth water is optional: a failure here only means dots (DRW-4).
        this.water = new WaterPass(gl, this.quad);
    }

    /** Forget every GPU object without deleting (the context is gone). @private */
    dropAll() {
        this.slots = [];
        this.quad = null;
        this.points = this.lines = this.tris = this.field = null;
        this.fieldVao = null;
        this.water = null;
    }

    /** True if smooth water can be drawn on this device. */
    get waterSupported() {
        return !!(this.water && this.water.ok);
    }

    /**
     * Resize the drawing buffer. Resizing clears it, so draw again afterwards.
     * @param {number} width   device pixels
     * @param {number} height
     * @returns {boolean} true if the size changed
     */
    setSize(width, height) {
        if (this.canvas.width === width && this.canvas.height === height) return false;
        this.canvas.width = width;
        this.canvas.height = height;
        return true;
    }

    /**
     * @param {{x0: number, y0: number, x1: number, y1: number}} world
     */
    setDefaultView(world) {
        this.defaultView[0] = world.x0;
        this.defaultView[1] = world.y0;
        this.defaultView[2] = world.x1;
        this.defaultView[3] = world.y1;
    }

    /**
     * Free every buffer and texture that belongs to the current demo (WEB-4).
     * Programs are shared by all demos and stay.
     */
    releaseDemoResources() {
        const gl = this.gl;
        if (!this.lost) {
            for (const s of this.slots) {
                if (!s) continue;
                gl.deleteBuffer(s.buffer);
                if (s.vaoPoints) gl.deleteVertexArray(s.vaoPoints);
                if (s.vaoLines) gl.deleteVertexArray(s.vaoLines);
                if (s.vaoTris) gl.deleteVertexArray(s.vaoTris);
                if (s.texture) gl.deleteTexture(s.texture);
            }
            if (this.water) this.water.shrink();
        }
        this.slots = [];
    }

    /** Clear to the background, for the moments with no demo loaded. */
    clear() {
        if (this.lost) return;
        const gl = this.gl;
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        gl.disable(gl.SCISSOR_TEST);
        gl.viewport(0, 0, this.canvas.width, this.canvas.height);
        gl.clearColor(BAR_RGB[0], BAR_RGB[1], BAR_RGB[2], 1);
        gl.clear(gl.COLOR_BUFFER_BIT);
    }

    /**
     * Draw one frame. Call it right after demo_frame(): the layer data is
     * valid only until the next call into the demo.
     * @param {import('../abi.js').FrameView} frame
     * @returns {boolean} false if nothing could be drawn (context lost)
     */
    draw(frame) {
        if (this.lost) return false;
        const gl = this.gl;
        const view = this.view;
        view.set(isValidView(frame.view) ? frame.view : this.defaultView);

        // The world area in device pixels, rounded so edges are crisp.
        const fit = fitView(view, this.canvas.width, this.canvas.height, this.fit);
        const vpX = Math.round(fit.x);
        const vpW = Math.max(1, Math.round(fit.w));
        const vpH = Math.max(1, Math.round(fit.h));
        // GL counts rows from the bottom; fit.y counts from the top.
        const vpY = Math.max(0, this.canvas.height - Math.round(fit.y) - vpH);

        // 1. Upload every layer once.
        let firstWater = -1;
        for (let i = 0; i < frame.layerCount; i++) {
            const L = frame.layers[i];
            if (L.count === 0) continue;
            if (!this.upload(i, L, frame.f32)) { L.count = 0; continue; }
            if (firstWater < 0 && L.kind === DEMO_POINTS && (L.flags & DEMO_FLAG_WATER)) firstWater = i;
        }

        // 2. Smooth water needs its blobs summed before the main pass.
        const smooth = firstWater >= 0 && !this.forceDots && this.water !== null &&
            this.water.ensureSize(vpW, vpH);
        if (smooth) this.water.splat(frame, this.pointsVao, view);

        // 3. Main pass: bars, world background, then the layers in order.
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        gl.disable(gl.SCISSOR_TEST);
        gl.viewport(0, 0, this.canvas.width, this.canvas.height);
        gl.clearColor(BAR_RGB[0], BAR_RGB[1], BAR_RGB[2], 1);
        gl.clear(gl.COLOR_BUFFER_BIT);
        gl.enable(gl.SCISSOR_TEST);
        gl.scissor(vpX, vpY, vpW, vpH);
        gl.clearColor(WORLD_RGB[0], WORLD_RGB[1], WORLD_RGB[2], 1);
        gl.clear(gl.COLOR_BUFFER_BIT);
        gl.viewport(vpX, vpY, vpW, vpH);
        gl.enable(gl.BLEND);

        const pxw = (view[2] - view[0]) / vpW; // world units per device pixel
        // With the Water look the demo packs each particle at its blob radius.
        // If smooth water cannot be drawn here, show those as dots of the
        // native dot size instead (DRW-4).
        const blobScale = firstWater >= 0 && !smooth && !this.forceDots ? DOT_PER_BLOB : 1;
        for (let i = 0; i < frame.layerCount; i++) {
            const L = frame.layers[i];
            if (L.count === 0) continue;
            if (L.kind === DEMO_POINTS && (L.flags & (DEMO_FLAG_WATER | DEMO_FLAG_SOLID))) {
                if (!(L.flags & DEMO_FLAG_WATER)) continue; // solids only feed the surface shader
                if (smooth) {
                    if (i === firstWater) {
                        gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
                        this.water.composite(view);
                    }
                    continue;
                }
                this.drawLayer(i, L, view, pxw, blobScale);
                continue;
            }
            this.drawLayer(i, L, view, pxw, 1);
        }

        gl.disable(gl.SCISSOR_TEST);
        gl.bindVertexArray(null);
        return true;
    }

    /**
     * Copy one layer's data from wasm memory to its slot.
     * @private
     * @returns {boolean} false if the layer cannot be drawn
     */
    upload(i, L, f32) {
        const gl = this.gl;
        const s = this.slot(i);
        if (L.kind === DEMO_FIELD) {
            if (L.width < 1 || L.height < 1 || L.width > this.maxTexture || L.height > this.maxTexture) return false;
            if (!s.texture) {
                s.texture = gl.createTexture();
                gl.bindTexture(gl.TEXTURE_2D, s.texture);
                // R32F is not filterable everywhere; the shader filters by hand.
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
            }
            gl.activeTexture(gl.TEXTURE0);
            gl.bindTexture(gl.TEXTURE_2D, s.texture);
            if (s.texW !== L.width || s.texH !== L.height) {
                gl.texImage2D(gl.TEXTURE_2D, 0, gl.R32F, L.width, L.height, 0, gl.RED, gl.FLOAT, null);
                s.texW = L.width;
                s.texH = L.height;
            }
            // Row 0 of the data is the bottom row, which is also GL's row 0.
            gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, L.width, L.height, gl.RED, gl.FLOAT, f32, L.offset);
            return true;
        }
        if (L.kind !== DEMO_POINTS && L.kind !== DEMO_LINES && L.kind !== DEMO_TRIANGLES) return false;
        const bytes = L.floats * 4;
        gl.bindBuffer(gl.ARRAY_BUFFER, s.buffer);
        if (bytes > s.capacity) {
            // Grow geometrically so a slowly filling tank reallocates rarely.
            s.capacity = Math.max(bytes, s.capacity * 2, 16384);
            gl.bufferData(gl.ARRAY_BUFFER, s.capacity, gl.DYNAMIC_DRAW);
        }
        gl.bufferSubData(gl.ARRAY_BUFFER, 0, f32, L.offset, L.floats);
        return true;
    }

    /** @private @returns {Slot} */
    slot(i) {
        let s = this.slots[i];
        if (!s) {
            s = {
                buffer: this.gl.createBuffer(), capacity: 0,
                vaoPoints: null, vaoLines: null, vaoTris: null,
                texture: null, texW: 0, texH: 0,
            };
            this.slots[i] = s;
        }
        return s;
    }

    /**
     * The VAO that reads slot `s` as the given kind, made on first use.
     * @private
     */
    vaoFor(s, kind) {
        const gl = this.gl;
        if (kind === DEMO_POINTS && s.vaoPoints) return s.vaoPoints;
        if (kind === DEMO_LINES && s.vaoLines) return s.vaoLines;
        if (kind === DEMO_TRIANGLES && s.vaoTris) return s.vaoTris;
        const vao = gl.createVertexArray();
        gl.bindVertexArray(vao);
        if (kind === DEMO_TRIANGLES) {
            gl.bindBuffer(gl.ARRAY_BUFFER, s.buffer);
            floatAttrib(gl, 0, 4, TRI_VERTEX_STRIDE, 0, 0);
            s.vaoTris = vao;
        } else {
            bindQuad(gl, this.quad);
            gl.bindBuffer(gl.ARRAY_BUFFER, s.buffer);
            if (kind === DEMO_POINTS) {
                floatAttrib(gl, 1, 4, POINT_STRIDE, 0, 1);  // x, y, radius, angle
                floatAttrib(gl, 2, 2, POINT_STRIDE, 16, 1); // value, style
                s.vaoPoints = vao;
            } else {
                floatAttrib(gl, 1, 4, LINE_STRIDE, 0, 1);   // x0, y0, x1, y1
                floatAttrib(gl, 2, 3, LINE_STRIDE, 16, 1);  // width, value, style
                s.vaoLines = vao;
            }
        }
        gl.bindVertexArray(null);
        return vao;
    }

    /**
     * @private
     * @param {number} rscale  multiplies point radii (1 except for blob-sized water)
     */
    drawLayer(i, L, view, pxw, rscale) {
        const gl = this.gl;
        const s = this.slots[i];
        if (L.flags & DEMO_FLAG_ADDITIVE) gl.blendFunc(gl.ONE, gl.ONE);
        else gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);

        switch (L.kind) {
        case DEMO_POINTS: {
            const p = this.points;
            gl.useProgram(p.program);
            gl.uniform4f(p.u.u_view, view[0], view[1], view[2], view[3]);
            gl.uniform1f(p.u.u_pxw, pxw);
            gl.uniform1f(p.u.u_rscale, rscale);
            gl.uniform1i(p.u.u_palette, L.palette);
            gl.uniform1i(p.u.u_flags, L.flags);
            gl.bindVertexArray(this.vaoFor(s, DEMO_POINTS));
            gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, L.count);
            break;
        }
        case DEMO_LINES: {
            const p = this.lines;
            gl.useProgram(p.program);
            gl.uniform4f(p.u.u_view, view[0], view[1], view[2], view[3]);
            gl.uniform1f(p.u.u_pxw, pxw);
            gl.uniform1i(p.u.u_palette, L.palette);
            const additive = (L.flags & DEMO_FLAG_ADDITIVE) !== 0;
            gl.uniform1f(p.u.u_gain, additive && L.palette === DEMO_PAL_SPECTRUM ? SPECTRUM_RAY_GAIN : 1);
            gl.uniform1f(p.u.u_round, additive ? 0 : 1);
            gl.bindVertexArray(this.vaoFor(s, DEMO_LINES));
            gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, L.count);
            break;
        }
        case DEMO_TRIANGLES: {
            const p = this.tris;
            gl.useProgram(p.program);
            gl.uniform4f(p.u.u_view, view[0], view[1], view[2], view[3]);
            gl.uniform1i(p.u.u_palette, L.palette);
            gl.bindVertexArray(this.vaoFor(s, DEMO_TRIANGLES));
            gl.drawArrays(gl.TRIANGLES, 0, L.count * 3);
            break;
        }
        case DEMO_FIELD: {
            const p = this.field;
            gl.useProgram(p.program);
            gl.uniform4f(p.u.u_view, view[0], view[1], view[2], view[3]);
            gl.uniform4f(p.u.u_rect, L.x0, L.y0, L.x1, L.y1);
            gl.uniform2i(p.u.u_size, L.width, L.height);
            gl.uniform2f(p.u.u_range, L.vmin, L.vmax);
            gl.uniform1i(p.u.u_palette, L.palette);
            gl.uniform1i(p.u.u_flags, L.flags);
            gl.activeTexture(gl.TEXTURE0);
            gl.bindTexture(gl.TEXTURE_2D, s.texture);
            gl.uniform1i(p.u.u_field, 0);
            gl.bindVertexArray(this.fieldVao);
            gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
            break;
        }
        default:
            break;
        }
    }

    /** Delete everything and stop listening. The canvas keeps its context. */
    destroy() {
        this.releaseDemoResources();
        const gl = this.gl;
        if (!this.lost) {
            if (this.water) this.water.destroy();
            for (const p of [this.points, this.lines, this.tris, this.field]) {
                if (p) gl.deleteProgram(p.program);
            }
            if (this.fieldVao) gl.deleteVertexArray(this.fieldVao);
            if (this.quad) gl.deleteBuffer(this.quad);
        }
        this.dropAll();
        this.canvas.removeEventListener('webglcontextlost', this.onLost);
        this.canvas.removeEventListener('webglcontextrestored', this.onRestored);
    }
}
