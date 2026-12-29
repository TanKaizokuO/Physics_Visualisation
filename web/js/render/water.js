/**
 * @file Smooth water: the native viewer's method (engines/fluid/src/render.c)
 * in WebGL2.
 *
 *  1. Every particle in a points layer flagged WATER or SOLID is drawn as a
 *     soft blob, summed with additive blending, into a half-resolution RGBA16F
 *     texture: red = water, green = water x speed, blue = solids.
 *  2. A full-screen shader turns that texture into a surface with depth
 *     colour, a bright rim and foam (SURFACE_FS).
 *  3. The demo's own wall-dot layer (no flag) is drawn on top, unblurred.
 *     SOLID layers are never drawn directly: they only feed this shader.
 *
 * Mirroring particles across the tank sides (DRW-3) is the C adapter's job;
 * this pass draws whatever the layers hold.
 *
 * If float render targets are missing or the framebuffer fails its check,
 * `ok` turns false and the renderer shows dots instead (DRW-4).
 */
import { DEMO_POINTS, DEMO_FLAG_WATER, DEMO_FLAG_SOLID } from '../abi.js';
import { createProgram, bindQuad } from './gl.js';
import { BLOB_VS, BLOB_FS, SURFACE_VS, SURFACE_FS } from './shaders.js';

/**
 * Blob radius as a multiple of a point's radius. With its "Water" look the
 * water demo (demos/water/demo.c) already packs every WATER and SOLID point at
 * the native blob radius, 2 x the particle spacing, so this is 1.
 */
export const BLOB_PER_RADIUS = 1;

/**
 * Native dot radius over blob radius (0.62 / 2 particle spacings): how the
 * renderer shrinks blob-sized water points when it must show dots instead.
 */
export const DOT_PER_BLOB = 0.62 / 2;

/** The native surface shader was tuned at 160 pixels per metre (1280 px for 8 m). */
const NATIVE_PX_PER_M = 160;

/** Field texture is this many times smaller than the drawn area, as natively. */
const FIELD_DIV = 2;

export class WaterPass {
    /**
     * @param {WebGL2RenderingContext} gl
     * @param {WebGLBuffer} quad  the shared unit quad
     */
    constructor(gl, quad) {
        this.gl = gl;
        /** False once anything fails; the renderer then draws dots. */
        this.ok = false;
        /** Why `ok` is false, for the console. */
        this.reason = '';
        this.w = 0;
        this.h = 0;
        this.tex = null;
        this.fbo = null;
        this.vao = null;
        this.blob = null;
        this.surface = null;
        try {
            this.init(quad);
        } catch (err) {
            this.fail(err instanceof Error ? err.message : String(err));
        }
    }

    /** @private */
    init(quad) {
        const gl = this.gl;
        // Either extension makes RGBA16F colour-renderable (and blendable).
        const ext = gl.getExtension('EXT_color_buffer_float') ||
            gl.getExtension('EXT_color_buffer_half_float');
        if (!ext) {
            this.fail('no float render targets (EXT_color_buffer_float or _half_float)');
            return;
        }
        this.blob = createProgram(gl, BLOB_VS, BLOB_FS, 'water blobs');
        this.surface = createProgram(gl, SURFACE_VS, SURFACE_FS, 'water surface');
        this.vao = gl.createVertexArray();
        gl.bindVertexArray(this.vao);
        bindQuad(gl, quad);
        gl.bindVertexArray(null);
        this.tex = gl.createTexture();
        this.fbo = gl.createFramebuffer();
        // Prove the format renders before relying on it.
        this.ok = this.allocate(4, 4);
    }

    /** @private */
    fail(reason) {
        this.ok = false;
        this.reason = reason;
        console.warn(`Smooth water unavailable, showing dots: ${reason}`);
    }

    /** @private */
    allocate(w, h) {
        const gl = this.gl;
        gl.bindTexture(gl.TEXTURE_2D, this.tex);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA16F, w, h, 0, gl.RGBA, gl.HALF_FLOAT, null);
        // Half-float textures filter linearly in core WebGL2; the surface
        // shader relies on that for its smooth edge.
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
        gl.bindTexture(gl.TEXTURE_2D, null);
        gl.bindFramebuffer(gl.FRAMEBUFFER, this.fbo);
        gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, this.tex, 0);
        const status = gl.checkFramebufferStatus(gl.FRAMEBUFFER);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        if (status !== gl.FRAMEBUFFER_COMPLETE) {
            this.fail(`framebuffer incomplete (0x${status.toString(16)})`);
            return false;
        }
        this.w = w;
        this.h = h;
        return true;
    }

    /**
     * Size the field for a drawn area of vpW x vpH device pixels.
     * Reallocates only when the size changes (on resize, not per frame).
     * @returns {boolean} whether smooth water can be drawn
     */
    ensureSize(vpW, vpH) {
        if (!this.ok) return false;
        const w = Math.max(1, Math.ceil(vpW / FIELD_DIV));
        const h = Math.max(1, Math.ceil(vpH / FIELD_DIV));
        if (w === this.w && h === this.h) return true;
        this.ok = this.allocate(w, h);
        return this.ok;
    }

    /** Give back the field's memory while no water demo is shown. */
    shrink() {
        if (this.ok && (this.w > 4 || this.h > 4)) this.ok = this.allocate(4, 4);
    }

    /**
     * Step 1: sum the blobs of every WATER and SOLID points layer into the
     * field. Each layer's data must already be in its slot buffer.
     * @param {import('../abi.js').FrameView} frame
     * @param {(i: number) => WebGLVertexArrayObject} pointsVao  VAO for slot i
     * @param {ArrayLike<number>} view  world rectangle shown
     */
    splat(frame, pointsVao, view) {
        const gl = this.gl;
        const p = this.blob;
        // Nothing may sample the field while it is the render target.
        gl.activeTexture(gl.TEXTURE0);
        gl.bindTexture(gl.TEXTURE_2D, null);
        gl.bindFramebuffer(gl.FRAMEBUFFER, this.fbo);
        gl.viewport(0, 0, this.w, this.h);
        gl.disable(gl.SCISSOR_TEST);
        gl.clearColor(0, 0, 0, 0);
        gl.clear(gl.COLOR_BUFFER_BIT);
        gl.enable(gl.BLEND);
        gl.blendFunc(gl.ONE, gl.ONE);
        gl.useProgram(p.program);
        gl.uniform4f(p.u.u_view, view[0], view[1], view[2], view[3]);
        gl.uniform1f(p.u.u_blob, BLOB_PER_RADIUS);
        // A blob under about one and a half field texels would alias.
        gl.uniform1f(p.u.u_minr, 1.5 * (view[2] - view[0]) / this.w);
        for (let i = 0; i < frame.layerCount; i++) {
            const L = frame.layers[i];
            if (L.kind !== DEMO_POINTS || L.count === 0) continue;
            if (L.flags & DEMO_FLAG_WATER) gl.uniform3f(p.u.u_mask, 1, 1, 0);
            else if (L.flags & DEMO_FLAG_SOLID) gl.uniform3f(p.u.u_mask, 0, 0, 1);
            else continue;
            gl.bindVertexArray(pointsVao(i));
            gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, L.count);
        }
        gl.bindVertexArray(null);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    }

    /**
     * Step 2: draw the surface over the current viewport, which must be the
     * letterboxed world area, with premultiplied alpha blending set.
     * @param {ArrayLike<number>} view
     */
    composite(view) {
        const gl = this.gl;
        const p = this.surface;
        gl.useProgram(p.program);
        gl.activeTexture(gl.TEXTURE0);
        gl.bindTexture(gl.TEXTURE_2D, this.tex);
        gl.uniform1i(p.u.u_field, 0);
        const vw = view[2] - view[0], vh = view[3] - view[1];
        gl.uniform2f(p.u.u_npx, 1 / (NATIVE_PX_PER_M * vw), 1 / (NATIVE_PX_PER_M * vh));
        gl.bindVertexArray(this.vao);
        gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
        gl.bindVertexArray(null);
    }

    /** Delete every GPU object (not needed after a context loss). */
    destroy() {
        const gl = this.gl;
        if (!gl.isContextLost()) {
            if (this.tex) gl.deleteTexture(this.tex);
            if (this.fbo) gl.deleteFramebuffer(this.fbo);
            if (this.vao) gl.deleteVertexArray(this.vao);
            if (this.blob) gl.deleteProgram(this.blob.program);
            if (this.surface) gl.deleteProgram(this.surface.program);
        }
        this.tex = this.fbo = this.vao = this.blob = this.surface = null;
        this.ok = false;
    }
}
