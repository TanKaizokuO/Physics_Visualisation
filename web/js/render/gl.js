/**
 * @file Small WebGL2 helpers: programs with their uniform locations, and the
 * shared unit quad.
 */

/**
 * @typedef {object} Program
 * @property {WebGLProgram} program
 * @property {Record<string, WebGLUniformLocation>} u  uniform locations by name
 */

/**
 * Compile and link a program. Attribute locations come from layout() in the
 * shaders, so every VAO can be set up without asking the program.
 * @param {WebGL2RenderingContext} gl
 * @param {string} vsSource
 * @param {string} fsSource
 * @param {string} label  names the program in error messages
 * @returns {Program}
 * @throws {Error} with the driver's log if compiling or linking fails
 */
export function createProgram(gl, vsSource, fsSource, label) {
    const vs = compile(gl, gl.VERTEX_SHADER, vsSource, label);
    const fs = compile(gl, gl.FRAGMENT_SHADER, fsSource, label);
    const program = gl.createProgram();
    gl.attachShader(program, vs);
    gl.attachShader(program, fs);
    gl.linkProgram(program);
    // The shaders are no longer needed once linked; deleting them now means
    // they go away with the program.
    gl.deleteShader(vs);
    gl.deleteShader(fs);
    if (!gl.getProgramParameter(program, gl.LINK_STATUS) && !gl.isContextLost()) {
        const log = gl.getProgramInfoLog(program);
        gl.deleteProgram(program);
        throw new Error(`${label}: link failed: ${log}`);
    }
    /** @type {Record<string, WebGLUniformLocation>} */
    const u = {};
    const n = gl.getProgramParameter(program, gl.ACTIVE_UNIFORMS) || 0;
    for (let i = 0; i < n; i++) {
        const info = gl.getActiveUniform(program, i);
        if (!info) continue;
        const name = info.name.replace(/\[0\]$/, '');
        u[name] = gl.getUniformLocation(program, info.name);
    }
    return { program, u };
}

function compile(gl, type, source, label) {
    const shader = gl.createShader(type);
    gl.shaderSource(shader, source);
    gl.compileShader(shader);
    if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS) && !gl.isContextLost()) {
        const log = gl.getShaderInfoLog(shader);
        gl.deleteShader(shader);
        const kind = type === gl.VERTEX_SHADER ? 'vertex' : 'fragment';
        throw new Error(`${label}: ${kind} shader failed: ${log}`);
    }
    return shader;
}

/**
 * A buffer holding the four corners of the unit quad, (-1, -1) to (1, 1), in
 * triangle-strip order. Every instanced pass draws it.
 * @param {WebGL2RenderingContext} gl
 * @returns {WebGLBuffer}
 */
export function createQuadBuffer(gl) {
    const buffer = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);
    return buffer;
}

/**
 * Bind the quad corners to attribute 0 of the bound VAO.
 * @param {WebGL2RenderingContext} gl
 * @param {WebGLBuffer} quad
 */
export function bindQuad(gl, quad) {
    gl.bindBuffer(gl.ARRAY_BUFFER, quad);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 8, 0);
    gl.vertexAttribDivisor(0, 0);
}

/**
 * Describe one float attribute read from the bound ARRAY_BUFFER.
 * @param {WebGL2RenderingContext} gl
 * @param {number} location
 * @param {number} size     floats in the attribute
 * @param {number} stride   bytes per item
 * @param {number} offset   bytes from the start of the item
 * @param {number} divisor  1 for per-instance data, 0 for per-vertex
 */
export function floatAttrib(gl, location, size, stride, offset, divisor) {
    gl.enableVertexAttribArray(location);
    gl.vertexAttribPointer(location, size, gl.FLOAT, false, stride, offset);
    gl.vertexAttribDivisor(location, divisor);
}
