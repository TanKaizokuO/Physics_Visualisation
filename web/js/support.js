/**
 * @file Feature checks for the fallback (WEB-9). WebGL2 is checked by making
 * the real renderer, so only WebAssembly and its SIMD extension are here.
 */

/*
 * The smallest module that uses SIMD: one function returning a v128, with the
 * body i32.const 0, i8x16.splat, i8x16.popcnt. WebAssembly.validate returns
 * false on engines without SIMD, without compiling or running anything.
 */
const SIMD_PROBE = new Uint8Array([
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, // magic, version 1
    0x01, 0x05, 0x01, 0x60, 0x00, 0x01, 0x7b,       // type: () -> v128
    0x03, 0x02, 0x01, 0x00,                         // one function of type 0
    0x0a, 0x0a, 0x01, 0x08, 0x00,                   // code: one body, 8 bytes, no locals
    0x41, 0x00,                                     // i32.const 0
    0xfd, 0x0f,                                     // i8x16.splat
    0xfd, 0x62,                                     // i8x16.popcnt
    0x0b,                                           // end
]);

/** @returns {boolean} */
export function hasWasm() {
    return typeof WebAssembly === 'object' && typeof WebAssembly.validate === 'function';
}

/** @returns {boolean} */
export function hasWasmSimd() {
    if (!hasWasm()) return false;
    try {
        return WebAssembly.validate(SIMD_PROBE);
    } catch {
        return false;
    }
}

/**
 * What is missing, in words a visitor understands, or null if nothing is.
 * @param {boolean} webgl2  whether a WebGL2 context could be made
 * @returns {string|null}
 */
export function missingFeatures(webgl2) {
    const missing = [];
    if (!webgl2) missing.push('WebGL 2');
    if (!hasWasm()) missing.push('WebAssembly');
    else if (!hasWasmSimd()) missing.push('WebAssembly SIMD');
    if (missing.length === 0) return null;
    return missing.join(' and ');
}
